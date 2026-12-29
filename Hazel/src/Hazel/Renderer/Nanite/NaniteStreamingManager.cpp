#include "hzpch.h"
#include "NaniteStreamingManager.h"
#include "Hazel/Asset/Nanite/NaniteRuntime.h"
#include "Hazel/Renderer/RDG/RDGBuilder.h"
#include <cstring>
#include <stdexcept>

namespace GameEngine::Nanite
{
	namespace
	{
		// TODO: Replace full residency with a streaming pool and update the page directory on install/eviction.
		constexpr uint32_t PagePoolBytes = 128u * 1024 * 1024;
		constexpr uint32_t HierarchyBytes = 8u * 1024 * 1024;
		constexpr uint32_t UploadBlock = 16; // DWORDs per scatter element.
		using FWords = std::vector<uint32_t>;

		// GPU layout shared with common/nanite.glsl. All addresses are in DWORDs.
		struct FGPUNode
		{
			glm::vec3 Center;
			float MinLODError;
			glm::vec3 HalfExtent;
			float ParentLODError;
			std::array<uint32_t, 4> Children;
			uint32_t NumChildren, MipLevel, GroupIndex, PageIndex;
			uint32_t PageClusterOffset, NumClusters, Padding[2];
		};

		struct FGPUCluster
		{
			uint32_t ClusterIndex, NumVertices, NumTriangles, GeneratingGroupIndex;
			glm::vec3 Center;
			float LODError;
			glm::vec3 HalfExtent;
			float EdgeLength;
			glm::vec3 LODCenter;
			uint32_t Positions;
			glm::vec3 LODHalfExtent;
			uint32_t Indexes;
			uint32_t Normals, Tangents, TexCoords, Colors, BoneIndices, BoneWeights, ExternalEdges, Padding;
		};
		static_assert(sizeof(FGPUNode) == 20 * 4 && sizeof(FGPUCluster) == 28 * 4);
		static_assert(sizeof(glm::vec2) == 8 && sizeof(glm::vec4) == 16 && sizeof(glm::ivec4) == 16);

		uint32_t AlignWords(uint32_t Size)
		{
			return (Size + UploadBlock - 1) / UploadBlock * UploadBlock;
		}

		// Each resource starts with [root, node count, page count, directory address],
		// followed by BVH nodes and one directory entry per local page.
		void PackHierarchy(FWords& Nodes, const NaniteRuntime& R, size_t Directory)
		{
			const size_t NodeStart = Nodes.size();
			Nodes.insert(Nodes.end(), { R.HierarchyRootIndex, uint32_t(R.HierarchyNodes.size()),
				uint32_t(R.PageStreamingStates.size()), 0u });
			Nodes.resize(NodeStart + AlignWords(uint32_t(Directory + R.PageStreamingStates.size())));
			for (size_t i = 0; i < R.HierarchyNodes.size(); ++i)
			{
				const auto& N = R.HierarchyNodes[i];
				const FGPUNode Node{
					N.Bounds.GetCenter(), N.MinLODError, N.Bounds.GetHalfExtent(), N.ParentLODError,
					N.Children, N.NumChildren, N.MipLevel, N.GroupIndex, N.PageIndex, N.PageClusterOffset, N.NumClusters, {}
				};
				std::memcpy(Nodes.data() + NodeStart + 4 + i * sizeof(Node) / 4, &Node, sizeof(Node));
			}
		}

		// A page holds a cluster count, fixed-size headers, then page-relative attribute streams.
		void PackPage(FWords& Words, const FPageData& Page)
		{
			const size_t Base = Words.size();
			Words.push_back(static_cast<uint32_t>(Page.size()));
			Words.resize(Words.size() + Page.size() * sizeof(FGPUCluster) / 4);
			const auto Append = [&](const auto& Values) -> uint32_t
			{
				if (Values.empty())
					return UINT32_MAX;
				const size_t Start = Words.size();
				const size_t Bytes = Values.size() * sizeof(Values[0]);
				Words.resize(Start + (Bytes + 3) / 4);
				std::memcpy(Words.data() + Start, Values.data(), Bytes);
				return static_cast<uint32_t>(Start - Base);
			};
			for (size_t i = 0; i < Page.size(); ++i)
			{
				const auto& C = Page[i];
				const FGPUCluster Header{
					C.ClusterIndex, uint32_t(C.Positions.size()), uint32_t(C.Indexes.size() / 3), C.GeneratingGroupIndex,
					C.Bounds.GetCenter(), C.LODError, C.Bounds.GetHalfExtent(), C.EdgeLength,
					C.LODBounds.GetCenter(), Append(C.Positions), C.LODBounds.GetHalfExtent(), Append(C.Indexes),
					Append(C.Normals), Append(C.Tangents), Append(C.TexCoords), Append(C.Colors),
					Append(C.BoneIndices), Append(C.BoneWeights), Append(C.ExternalEdges), 0
				};
				std::memcpy(Words.data() + Base + 1 + i * sizeof(Header) / 4, &Header, sizeof(Header));
			}
		}
	}

	bool FStreamingManager::Add(const std::shared_ptr<NaniteRuntime>& Resources)
	{
		if (!Resources || !Resources->GetArchiveID())
			return false;

		auto& R = *Resources;
		const auto Apply = [&](const FRegistration& Entry)
		{
			R.HierarchyOffset = Entry.HierarchyOffset;
			R.RootPageIndex = Entry.RootPageIndex;
			R.RuntimeResourceID = Entry.RuntimeResourceID;
		};
		if (auto It = Registrations.find(R.GetArchiveID()); It != Registrations.end())
		{
			Apply(It->second);
			return true;
		}

		auto& Nodes = Hierarchy.PendingWords;
		auto& Pages = ClusterPageData.PendingWords;
		const size_t NodeStart = Nodes.size(), PageStart = Pages.size();
		try
		{
			const auto PageCount = R.PageStreamingStates.size();
			const auto NodeCount = R.HierarchyNodes.size();
			if (!R.NumRootPages || R.RootPages.size() != R.NumRootPages || R.NumRootPages > PageCount ||
				R.HierarchyRootIndex >= NodeCount)
				throw std::invalid_argument("Invalid Nanite hierarchy or root pages");

			// Check all three address ranges before committing any allocation.
			const uint32_t AvailablePageWords = PagePoolBytes / 4 - ClusterPageData.Allocator.GetMaxSize();
			const size_t Directory = 4 + NodeCount * sizeof(FGPUNode) / 4;
			if (Directory + PageCount > HierarchyBytes / 4 - Hierarchy.Allocator.GetMaxSize() || PageCount > UINT32_MAX - NumPages)
				throw std::overflow_error("Nanite hierarchy pool is full");

			PackHierarchy(Nodes, R, Directory);
			auto* Header = Nodes.data() + NodeStart;
			auto* PageOffsets = Header + Directory;

			// The virtual range covers both root and streamable pages.
			R.ForEachPageData([&](uint32_t Index, const FPageData& Page)
			{
				PageOffsets[Index] = uint32_t(Pages.size() - PageStart);
				PackPage(Pages, Page);
				if (Pages.size() - PageStart > AvailablePageWords)
					throw std::overflow_error("Nanite page pool is full");
			});
			Pages.resize(PageStart + AlignWords(uint32_t(Pages.size() - PageStart)));

			const uint32_t ResourceID = uint32_t(Registrations.size());
			auto& Entry = Registrations[R.GetArchiveID()];
			Entry = { Hierarchy.Allocator.Allocate(uint32_t(Nodes.size() - NodeStart)), NumPages, ResourceID };
			const uint32_t PageBase = ClusterPageData.Allocator.Allocate(uint32_t(Pages.size() - PageStart));
			Header[3] = Entry.HierarchyOffset + uint32_t(Directory);
			for (size_t i = 0; i < PageCount; ++i)
				PageOffsets[i] += PageBase;
			NumPages += uint32_t(PageCount);
			Apply(Entry);
			return true;
		}
		catch (const std::exception& Error)
		{
			Nodes.resize(NodeStart);
			Pages.resize(PageStart);
			if (!PageStart)
				FWords{}.swap(Pages);
			LOG_WARN("[Nanite] Cannot register [{}]: {}", R.AssetPath.string(), Error.what());
			return false;
		}
	}

	void FStreamingManager::FHeapBuffer::Upload(RDGBuilder& GraphBuilder, const char* Name, uint32_t CapacityBytes)
	{
		if (!DataBuffer.buffer)
		{
			RHIBufferInfo Info{};
			Info.size = CapacityBytes;
			Info.memoryUsage = MEMORY_USAGE_GPU_ONLY;
			Info.type = RESOURCE_TYPE_RW_BUFFER;
			DataBuffer = RDGBufferPool::Get()->Allocate(Info);
		}

		auto Handle = GraphBuilder.CreateBuffer(Name).Import(DataBuffer.buffer, DataBuffer.state).Finish();
		if (PendingWords.empty())
			return;

		const uint32_t Count = uint32_t(PendingWords.size());
		// Append-only residency keeps all additions since the last frame contiguous.
		const uint32_t Start = Allocator.GetMaxSize() - Count;
		UploadBuffer.Init(Count / UploadBlock, UploadBlock * 4);
		UploadBuffer.Add(Start / UploadBlock, PendingWords.data(), Count / UploadBlock);
		UploadBuffer.ResourceUploadTo(GraphBuilder, Handle);
		DataBuffer.state = RESOURCE_STATE_UNORDERED_ACCESS;
		FWords{}.swap(PendingWords);
	}

	void FStreamingManager::BeginAsyncUpdate(RDGBuilder& GraphBuilder)
	{
		if (Registrations.empty())
			return;
		Hierarchy.Upload(GraphBuilder, "Nanite.Hierarchy", HierarchyBytes);
		ClusterPageData.Upload(GraphBuilder, "Nanite.ClusterPageData", PagePoolBytes);
	}

	void FStreamingManager::BindForRead(RDGBuilder& GraphBuilder, RDGComputePassBuilder& Pass, uint32_t Set)
	{
		if (!HasResources())
			throw std::logic_error("No Nanite resources available for this pass");
		Pass.ReadStorage(Set, 0, 0, GraphBuilder.GetBuffer("Nanite.Hierarchy"))
			.ReadStorage(Set, 1, 0, GraphBuilder.GetBuffer("Nanite.ClusterPageData"));
		Hierarchy.DataBuffer.state = ClusterPageData.DataBuffer.state = RESOURCE_STATE_SHADER_RESOURCE;
	}
}
