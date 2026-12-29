#include "hzpch.h"
#include "NaniteRuntime.h"
#include "Hazel/Asset/Mesh.h"

#include <limits>
#include <map>
#include <random>
#include <sstream>
#include <stdexcept>

namespace GameEngine::Nanite
{
namespace
{
constexpr uint32_t ArchiveMagic = 0x4E414E48; // HNAN
constexpr uint32_t ArchiveVersion = 1;

void Require(bool Valid, const char* Message)
{
	if (!Valid)
		throw std::runtime_error(Message);
}

// The engine's generic field macros catch exceptions. A partial archive must fail as a unit.
template<class Archive>
void SerializeBounds(Archive& Ar, AxisAlignedBox& Bounds)
{
	auto Center = Bounds.GetCenter();
	auto HalfExtent = Bounds.GetHalfExtent();
	Ar(Center, HalfExtent);
	if constexpr (Archive::is_loading::value)
		Bounds.Update(Center, HalfExtent);
}

// Read the count before allocating. Each page is an independent cereal archive.
template<class Archive, class T>
void ArraySize(Archive& Ar, std::vector<T>& Values, uint64_t Limit)
{
	uint64_t Count = Values.size();
	Ar(Count);
	Require(Count <= Limit && Count <= UINT32_MAX, "Invalid array length");
	if constexpr (Archive::is_loading::value)
		Values.resize(static_cast<size_t>(Count));
}

template<class Archive, class T>
void StreamArray(Archive& Ar, std::vector<T>& Values, uint64_t Limit)
{
	ArraySize(Ar, Values, Limit);
	for (auto& Value : Values)
		Ar(Value);
}

template<class Archive>
void SerializePageTable(Archive& Ar, std::vector<FPageStreamingState>& Pages, uint64_t FileSize)
{
	ArraySize(Ar, Pages, FileSize / 24);
	for (auto& Page : Pages)
		Ar(Page.BulkOffset, Page.BulkSize, Page.NumClusters, Page.DependenciesStart, Page.DependenciesNum);
}

template<class Archive>
void SerializeMetadata(Archive& Ar, NaniteRuntime& Resource, uint64_t FileSize)
{
	Ar(Resource.NumRootPages, Resource.NumClusters, Resource.HierarchyRootIndex);
	StreamArray(Ar, Resource.HierarchyRootIndices, FileSize / sizeof(uint32_t));
	ArraySize(Ar, Resource.HierarchyNodes, FileSize / 64);
	for (auto& Node : Resource.HierarchyNodes)
	{
		SerializeBounds(Ar, Node.Bounds);
		Ar(Node.Children, Node.NumChildren, Node.MipLevel, Node.GroupIndex,
			Node.PageIndex, Node.PageClusterOffset, Node.NumClusters, Node.MinLODError, Node.ParentLODError);
	}
	ArraySize(Ar, Resource.PageRangeLookup, FileSize / 9);
	for (auto& Range : Resource.PageRangeLookup)
		Ar(Range.StartIndex, Range.NumPages, Range.HasStreamingPages);
	StreamArray(Ar, Resource.PageDependencies, FileSize / sizeof(uint32_t));
}

template<class Archive>
void SerializePage(Archive& Ar, uint64_t ArchiveID, uint32_t PageIndex, FPageData& Page, uint32_t NumClusters)
{
	uint64_t StoredID = ArchiveID;
	uint32_t StoredIndex = PageIndex;
	Ar(StoredID, StoredIndex);
	Require(StoredID == ArchiveID && StoredIndex == PageIndex, "Page belongs to a different build or slot");
	ArraySize(Ar, Page, NumClusters);
	Require(Page.size() == NumClusters, "Invalid cluster count");
	for (auto& Cluster : Page)
	{
		Ar(Cluster.ClusterIndex);
		SerializeBounds(Ar, Cluster.Bounds);
		SerializeBounds(Ar, Cluster.LODBounds);
		Ar(Cluster.LODError, Cluster.EdgeLength, Cluster.GeneratingGroupIndex);
		constexpr uint32_t MaxIndices = FPageClusterData::MaxTriangles * 3;
		StreamArray(Ar, Cluster.Positions, MaxIndices);
		const auto VertexCount = Cluster.Positions.size();
		auto Attribute = [&](auto& Values)
		{
			StreamArray(Ar, Values, VertexCount);
			Require(Values.empty() || Values.size() == VertexCount, "Incomplete vertex attribute");
		};
		Attribute(Cluster.Normals);
		Attribute(Cluster.Tangents);
		Attribute(Cluster.TexCoords);
		Attribute(Cluster.Colors);
		Attribute(Cluster.BoneIndices);
		Attribute(Cluster.BoneWeights);
		StreamArray(Ar, Cluster.Indexes, MaxIndices);
		StreamArray(Ar, Cluster.ExternalEdges, Cluster.Indexes.size());
		Require(!Cluster.Indexes.empty() && Cluster.Indexes.size() % 3 == 0 &&
			Cluster.ExternalEdges.size() == Cluster.Indexes.size() &&
			std::all_of(Cluster.Indexes.begin(), Cluster.Indexes.end(),
				[VertexCount](uint32_t Index) { return Index < VertexCount; }), "Invalid cluster geometry");
	}
}

void ValidateMetadata(const NaniteRuntime& Resource, uint64_t Offset, uint64_t FileSize)
{
	const auto& Pages = Resource.PageStreamingStates;
	const auto& Nodes = Resource.HierarchyNodes;
	Require(Resource.NumRootPages > 0 && Resource.NumRootPages <= Pages.size(), "Invalid root pages");
	Require(Resource.HierarchyRootIndex < Nodes.size(), "Invalid hierarchy root");
	for (uint32_t Root : Resource.HierarchyRootIndices)
		Require(Root < Nodes.size(), "Invalid mip root");

	uint64_t Count = 0;
	for (uint32_t Index = 0; Index < Pages.size(); ++Index)
	{
		const auto& Page = Pages[Index];
		Require(Page.BulkOffset == Offset && Page.BulkSize > 0 && Offset <= FileSize &&
			Page.BulkSize <= FileSize - Offset, "Invalid page byte range");
		Require(Page.NumClusters > 0 && Page.NumClusters <= FPageStreamingState::MaxClusters, "Invalid page cluster count");
		Require(uint64_t(Page.DependenciesStart) + Page.DependenciesNum <= Resource.PageDependencies.size(),
			"Invalid dependency range");
		for (uint32_t i = 0; i < Page.DependenciesNum; ++i)
			Require(Resource.PageDependencies[Page.DependenciesStart + i] < Index, "Invalid parent page");
		Count += Page.NumClusters;
		Offset += Page.BulkSize;
	}
	Require(Count == Resource.NumClusters && Offset == FileSize, "Invalid archive size or cluster count");
	for (const auto& Range : Resource.PageRangeLookup)
		Require(!Range.IsEmpty() && uint64_t(Range.StartIndex) + Range.NumPages <= Pages.size(), "Invalid group range");

	for (const auto& Node : Nodes)
	{
		Require(Node.NumChildren <= Node.Children.size(), "Invalid hierarchy fanout");
		for (uint32_t i = 0; i < Node.NumChildren; ++i)
			Require(Node.Children[i] < Nodes.size(), "Invalid hierarchy child");
		if (!Node.IsLeaf())
			continue;
		Require(Node.GroupIndex < Resource.PageRangeLookup.size() && Node.PageIndex < Pages.size(),
			"Invalid leaf address");
		const auto& Range = Resource.PageRangeLookup[Node.GroupIndex];
		Require(Node.PageIndex >= Range.StartIndex && Node.PageIndex - Range.StartIndex < Range.NumPages &&
			Node.NumClusters > 0 && uint64_t(Node.PageClusterOffset) + Node.NumClusters <= Pages[Node.PageIndex].NumClusters,
			"Invalid group part");
	}
}

FPageData ReadPage(std::ifstream& Input, uint64_t ArchiveID, uint32_t PageIndex, const FPageStreamingState& State)
{
	Input.seekg(State.BulkOffset);
	std::string Bytes(State.BulkSize, '\0');
	Input.read(Bytes.data(), State.BulkSize);
	Require(Input.good(), "Could not read page");
	std::istringstream Stream(Bytes, std::ios::binary);
	cereal::BinaryInputArchive Archive(Stream);
	FPageData Page;
	SerializePage(Archive, ArchiveID, PageIndex, Page, State.NumClusters);
	Require(Stream.tellg() == std::streampos(State.BulkSize), "Unexpected page size");
	return Page;
}

void AppendPreviewCluster(FLODPreview& Preview, const FPageClusterData& Cluster)
{
	auto& Geometry = *Preview.Geometry;
	const uint32_t BaseVertex = static_cast<uint32_t>(Geometry.position.size());
	if (BaseVertex == 0)
		Geometry.aabb = Cluster.Bounds;
	else
		Geometry.aabb.Merge(Cluster.Bounds);

	auto Append = [](auto& Destination, const auto& Source) {
		Destination.insert(Destination.end(), Source.begin(), Source.end());
	};
	Append(Geometry.position, Cluster.Positions);
	Append(Geometry.normal, Cluster.Normals);
	Append(Geometry.tangent, Cluster.Tangents);
	Append(Geometry.texCoord, Cluster.TexCoords);
	Append(Geometry.color, Cluster.Colors);
	Append(Geometry.boneIndex, Cluster.BoneIndices);
	Append(Geometry.boneWeight, Cluster.BoneWeights);
	for (uint32_t Index : Cluster.Indexes)
		Geometry.index.push_back(BaseVertex + Index);
	Preview.TriangleClusters.insert(Preview.TriangleClusters.end(), Cluster.Indexes.size() / 3, Cluster.ClusterIndex);
}
}

bool NaniteRuntime::Save(const std::filesystem::path& Path, const std::function<FPageData(uint32_t)>& BuildPage)
{
	std::filesystem::path Temporary;
	try
	{
		if (!Path.parent_path().empty())
			std::filesystem::create_directories(Path.parent_path());
		std::random_device Random;
		ArchiveID = std::uniform_int_distribution<uint64_t>(1, UINT64_MAX)(Random);
		Temporary = Path;
		Temporary += "." + std::to_string(ArchiveID) + ".tmp";
		std::ofstream Output;
		Output.exceptions(std::ios::badbit | std::ios::failbit);
		Output.open(Temporary, std::ios::binary | std::ios::trunc);
		cereal::BinaryOutputArchive Archive(Output);
		Archive(ArchiveMagic, ArchiveVersion, ArchiveID);
		SerializeMetadata(Archive, *this, UINT64_MAX);
		const auto TableOffset = Output.tellp();
		SerializePageTable(Archive, PageStreamingStates, UINT64_MAX);
		const uint64_t DataOffset = Output.tellp();

		for (uint32_t Index = 0; Index < PageStreamingStates.size(); ++Index)
		{
			auto& State = PageStreamingStates[Index];
			State.BulkOffset = Output.tellp();
			FPageData Page = BuildPage(Index);
			cereal::BinaryOutputArchive PageArchive(Output);
			SerializePage(PageArchive, ArchiveID, Index, Page, State.NumClusters);
			const uint64_t Size = uint64_t(Output.tellp()) - State.BulkOffset;
			Require(Size <= UINT32_MAX, "Page too large");
			State.BulkSize = static_cast<uint32_t>(Size);
		}

		ValidateMetadata(*this, DataOffset, Output.tellp());
		Output.seekp(TableOffset);
		SerializePageTable(Archive, PageStreamingStates, UINT64_MAX);
		Output.close();
		std::filesystem::rename(Temporary, Path);
		return true;
	}
	catch (const std::exception& Error)
	{
		std::error_code Ignored;
		if (!Temporary.empty())
			std::filesystem::remove(Temporary, Ignored);
		LOG_WARN("[Nanite] Could not save [{}]: {}", Path.string(), Error.what());
		return false;
	}
}

bool NaniteRuntime::Load(const std::filesystem::path& Path)
{
	try
	{
		NaniteRuntime Loaded;
		Loaded.AssetPath = std::filesystem::absolute(Path);
		std::ifstream Input(Loaded.AssetPath, std::ios::binary | std::ios::ate);
		Require(Input.is_open() && Input.tellg() > 0, "Cannot open archive");
		const uint64_t FileSize = Input.tellg();
		Input.seekg(0);
		cereal::BinaryInputArchive Archive(Input);
		uint32_t Magic, Version;
		Archive(Magic, Version, Loaded.ArchiveID);
		Require(Magic == ArchiveMagic && Version == ArchiveVersion && Loaded.ArchiveID != 0, "Unknown Nanite archive");
		SerializeMetadata(Archive, Loaded, FileSize);
		SerializePageTable(Archive, Loaded.PageStreamingStates, FileSize);
		ValidateMetadata(Loaded, Input.tellg(), FileSize);
		Loaded.RootPages.reserve(Loaded.NumRootPages);
		for (uint32_t Index = 0; Index < Loaded.NumRootPages; ++Index)
			Loaded.RootPages.push_back(ReadPage(Input, Loaded.ArchiveID, Index, Loaded.PageStreamingStates[Index]));
		*this = std::move(Loaded);
		return true;
	}
	catch (const std::exception& Error)
	{
		LOG_WARN("[Nanite] Could not load [{}]: {}", Path.string(), Error.what());
		return false;
	}
}

bool NaniteRuntime::LoadPage(uint32_t PageIndex, FPageData& OutPage) const
{
	if (PageIndex >= PageStreamingStates.size())
		return false;
	try
	{
		if (PageIndex < RootPages.size())
			OutPage = RootPages[PageIndex];
		else
		{
			std::ifstream Input(AssetPath, std::ios::binary);
			Require(Input.is_open(), "Cannot open archive");
			OutPage = ReadPage(Input, ArchiveID, PageIndex, PageStreamingStates[PageIndex]);
		}
		return true;
	}
	catch (const std::exception& Error)
	{
		LOG_WARN("[Nanite] Could not read page {} of [{}]: {}", PageIndex, AssetPath.string(), Error.what());
		return false;
	}
}

void NaniteRuntime::ForEachPageData(const std::function<void(uint32_t, const FPageData&)>& Visit) const
{
	// Reuse decoded roots and open the archive only once for the remaining pages.
	for (uint32_t Index = 0; Index < RootPages.size(); ++Index)
		Visit(Index, RootPages[Index]);
	if (NumRootPages == PageStreamingStates.size())
		return;

	std::ifstream Input(AssetPath, std::ios::binary);
	Require(Input.is_open(), "Cannot open Nanite archive");
	for (uint32_t Index = NumRootPages; Index < PageStreamingStates.size(); ++Index)
		Visit(Index, ReadPage(Input, ArchiveID, Index, PageStreamingStates[Index]));
}

FLODPreview NaniteRuntime::BuildMeshForLOD(uint32_t LODLevel) const
{
	if (LODLevel >= HierarchyRootIndices.size())
		return {};

	// Leaf mips start at 1. Groups without parents survive every coarser cut.
	const uint32_t TargetMip = LODLevel + 1;
	std::map<uint32_t, std::vector<const FHierarchyNode*>> PartsByPage;
	for (const auto& Node : HierarchyNodes)
	{
		if (!Node.IsLeaf())
			continue;
		const bool Terminal = Node.ParentLODError == std::numeric_limits<float>::infinity();
		if (Node.MipLevel == TargetMip || (Node.MipLevel < TargetMip && Terminal))
			PartsByPage[Node.PageIndex].push_back(&Node);
	}

	FLODPreview Preview;
	Preview.Geometry = std::make_shared<Mesh>();
	auto& Geometry = *Preview.Geometry;
	for (const auto& [PageIndex, Parts] : PartsByPage)
	{
		FPageData StreamedPage;
		const bool Resident = PageIndex < RootPages.size();
		if (!Resident && !LoadPage(PageIndex, StreamedPage))
			return {};
		const auto& Page = Resident ? RootPages[PageIndex] : StreamedPage;

		// A page can contain parts from several LODs.
		for (const auto* Part : Parts)
		{
			for (uint32_t i = 0; i < Part->NumClusters; ++i)
			{
				const auto& Cluster = Page[Part->PageClusterOffset + i];
				if (Cluster.ClusterIndex >= NumClusters || Geometry.position.size() + Cluster.Positions.size() > UINT32_MAX)
					return {};
				AppendPreviewCluster(Preview, Cluster);
			}
		}
	}

	const auto Complete = [&](const auto& Attribute) {
		return Attribute.empty() || Attribute.size() == Geometry.position.size();
	};
	if (Geometry.index.empty() || !Complete(Geometry.normal) || !Complete(Geometry.tangent) ||
		!Complete(Geometry.texCoord) || !Complete(Geometry.color) || !Complete(Geometry.boneIndex) || !Complete(Geometry.boneWeight))
		return {};

	Geometry.box = BoundingBox(Geometry.aabb);
	Geometry.sphere = BoundingSphere(Geometry.aabb);
	return Preview;
}
}
