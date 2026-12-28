#include "hzpch.h"
#include "ClusterDAG.h"
#include "GraphPartitioner.h"
#include "Hazel/Asset/Mesh.h"
#include "Hazel/Utils/TriangleUtils.h"
#include "meshoptimizer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <limits>
#include <memory>
#include <unordered_map>
#include <utility>

namespace GameEngine {
namespace Nanite {

namespace {

// Assimp generates one normal per face for untextured OBJ triangle soups.
// Weld their positions during reduction and restore flat shading on the result.
bool HasFaceNormals(const Mesh& Input)
{
	if (Input.normal.empty() || Input.position.size() != Input.index.size() ||
		!Input.texCoord.empty() || !Input.tangent.empty() || !Input.color.empty() ||
		!Input.boneIndex.empty() || !Input.boneWeight.empty())
		return false;

	for (size_t i = 0; i < Input.index.size(); i += 3)
	{
		const auto A = Input.index[i], B = Input.index[i + 1], C = Input.index[i + 2];
		const auto& Normal = Input.normal[A];
		if (Normal != Input.normal[B] || Normal != Input.normal[C])
			return false;
		const auto Cross = glm::cross(Input.position[B] - Input.position[A], Input.position[C] - Input.position[A]);
		if (glm::dot(Cross, Normal) < 0.9999f * glm::length(Cross))
			return false;
	}
	return true;
}

void RestoreFaceNormals(Mesh& Geometry)
{
	std::vector<glm::vec3> Positions;
	Positions.reserve(Geometry.index.size());
	Geometry.normal.reserve(Geometry.index.size());
	for (uint32_t i = 0; i < Geometry.index.size(); i += 3)
	{
		const auto& A = Geometry.position[Geometry.index[i]];
		const auto& B = Geometry.position[Geometry.index[i + 1]];
		const auto& C = Geometry.position[Geometry.index[i + 2]];
		const auto Cross = glm::cross(B - A, C - A);
		const float Length = glm::length(Cross);
		Geometry.normal.insert(Geometry.normal.end(), 3, Length > 0 ? Cross / Length : glm::vec3(0.0f));
		Positions.insert(Positions.end(), { A, B, C });
		Geometry.index[i] = i;
		Geometry.index[i + 1] = i + 1;
		Geometry.index[i + 2] = i + 2;
	}
	Geometry.position = std::move(Positions);
}

struct FEdgeVertex
{
	glm::vec3 Position;
	glm::vec3 Normal;
	glm::vec2 UV;

	bool operator==(const FEdgeVertex& Other) const
	{
		return Position == Other.Position && Normal == Other.Normal && UV == Other.UV;
	}
};

// Match opposite half edges only. Hash positions first, then check both
// endpoints including normal and UV so coincident seams stay disconnected.
template<typename GetVertex, typename Match>
void MatchEdges(uint32_t Count, GetVertex Vertex, Match OnMatch)
{
	std::unordered_multimap<uint64_t, uint32_t> Edges;
	Edges.reserve(Count);
	for (uint32_t Edge = 0; Edge < Count; ++Edge)
	{
		const FEdgeVertex A = Vertex(Edge, false);
		const FEdgeVertex B = Vertex(Edge, true);
		if (A.Position == B.Position)
			continue;
		const uint64_t From = HashPosition(A.Position);
		const uint64_t To = HashPosition(B.Position);
		const auto Range = Edges.equal_range((To << 32) | From);
		for (auto It = Range.first; It != Range.second; ++It)
		{
			const uint32_t Other = It->second;
			if (A == Vertex(Other, true) && B == Vertex(Other, false))
				OnMatch(Edge, Other);
		}
		Edges.emplace((From << 32) | To, Edge);
	}
}

FAdjacency BuildTriangleAdjacency(const Mesh& Input, bool FlatShaded)
{
	const uint32_t Count = static_cast<uint32_t>(Input.index.size());
	FAdjacency Adjacency(Count);
	MatchEdges(Count, [&](uint32_t Edge, bool End) -> FEdgeVertex
	{
		const auto V = Input.index[End ? Cycle3(Edge) : Edge];
		return { Input.position[V], FlatShaded || Input.normal.empty() ? glm::vec3(0) : Input.normal[V],
			Input.texCoord.empty() ? glm::vec2(0) : Input.texCoord[V] };
	}, [&](uint32_t A, uint32_t B)
	{
		if (A / 3 != B / 3)
			Adjacency.Link(A, B);
	});
	return Adjacency;
}

void AddNeighbors(const FGraphPartitioner& Partitioner, FGraphPartitioner::FGraphData& Graph,
	std::vector<uint32_t>& Neighbors)
{
	// METIS expects one entry per neighbor. Sum the weights of multiple shared edges.
	std::sort(Neighbors.begin(), Neighbors.end());
	for (size_t First = 0; First < Neighbors.size();)
	{
		const uint32_t Neighbor = Neighbors[First];
		size_t End = First + 1;
		while (End < Neighbors.size() && Neighbors[End] == Neighbor)
			++End;
		Partitioner.AddAdjacency(Graph, Neighbor, static_cast<int32_t>(End - First));
		First = End;
	}
}

bool BuildTriangleClusters(const Mesh& InputMesh, bool FlatShaded, std::vector<FCluster>& OutClusters)
{
	const uint32_t TriangleCount = InputMesh.TriangleNum();
	const FAdjacency Adjacency = BuildTriangleAdjacency(InputMesh, FlatShaded);
	FGraphPartitioner Partitioner(TriangleCount, FCluster::ClusterSize - 4, FCluster::ClusterSize);

	auto Graph = std::unique_ptr<FGraphPartitioner::FGraphData>(Partitioner.NewGraph(TriangleCount * 3));
	std::vector<uint32_t> AdjacentTriangles;
	for (uint32_t NodeIndex = 0; NodeIndex < TriangleCount; ++NodeIndex)
	{
		Graph->AdjacencyOffset[NodeIndex] = static_cast<int32_t>(Graph->Adjacency.size());
		const uint32_t TriangleIndex = Partitioner.Indexes[NodeIndex];
		AdjacentTriangles.clear();
		for (uint32_t Corner = 0; Corner < 3; ++Corner)
		{
			Adjacency.ForAll(TriangleIndex * 3 + Corner,
				[&AdjacentTriangles, TriangleIndex](uint32_t, uint32_t AdjacentEdgeIndex)
				{
					const uint32_t Neighbor = AdjacentEdgeIndex / 3;
					if (Neighbor != TriangleIndex)
						AdjacentTriangles.push_back(Neighbor);
				});
		}

		AddNeighbors(Partitioner, *Graph, AdjacentTriangles);
	}
	Graph->AdjacencyOffset[TriangleCount] = static_cast<int32_t>(Graph->Adjacency.size());
	if (!Partitioner.PartitionStrict(*Graph))
		return false;

	OutClusters.reserve(Partitioner.Ranges.size());
	for (const FGraphPartitioner::FRange& Range : Partitioner.Ranges)
	{
		OutClusters.emplace_back(InputMesh, Range.Begin, Range.End,
			Partitioner.Indexes, Partitioner.SortedTo, Adjacency).FlatShaded = FlatShaded;
	}
	return true;
}

struct FMergeVertexKey
{
	std::array<uint32_t, 32> Bits{};
	uint32_t Count = 0;

	bool operator==(const FMergeVertexKey& Other) const
	{
		if (Count != Other.Count)
			return false;
		return std::equal(Bits.begin(), Bits.begin() + Count, Other.Bits.begin());
	}
};

struct FMergeVertexKeyHash
{
	size_t operator()(const FMergeVertexKey& Key) const
	{
		uint32_t Hash = 0;
		for (uint32_t i = 0; i < Key.Count; ++i)
			Hash = MurmurFinalize32(Hash ^ Key.Bits[i]);
		return Hash;
	}
};

template<typename TValue>
void AppendMergeVertexValue(FMergeVertexKey& Key, const TValue& Value)
{
	static_assert(sizeof(TValue) % sizeof(uint32_t) == 0);
	const uint32_t WordCount = static_cast<uint32_t>(sizeof(TValue) / sizeof(uint32_t));
	std::array<uint32_t, sizeof(TValue) / sizeof(uint32_t)> Words{};
	std::memcpy(Words.data(), &Value, sizeof(TValue));
	for (uint32_t Word = 0; Word < WordCount; ++Word)
	{
		if ((Words[Word] & 0x7fffffffu) == 0)
			Words[Word] = 0;
		Key.Bits[Key.Count++] = Words[Word];
	}
}

float SimplifyMesh(Mesh& InputMesh, uint32_t TargetTriangleCount)
{
	if (InputMesh.index.empty() || InputMesh.position.empty() || InputMesh.TriangleNum() <= TargetTriangleCount)
		return 0.0f;

	std::vector<uint32_t> SimplifiedIndexes(InputMesh.index.size());
	const size_t TargetIndexCount = static_cast<size_t>(TargetTriangleCount) * 3;
	const float* Positions = &InputMesh.position.front().x;
	const size_t VertexCount = InputMesh.position.size();
	float Error = 0.0f;
	// Bound the relative error as well as the count. With locked borders
	// a coarse group may otherwise collapse most of its interior.
	constexpr float TargetError = 0.02f;
	const size_t NewIndexCount = meshopt_simplify(
		SimplifiedIndexes.data(), InputMesh.index.data(), InputMesh.index.size(),
		Positions, VertexCount, sizeof(glm::vec3),
		TargetIndexCount, TargetError, meshopt_SimplifyLockBorder, &Error);
	if (NewIndexCount < 3 || NewIndexCount >= InputMesh.index.size())
		return 0.0f;

	SimplifiedIndexes.resize(NewIndexCount);
	InputMesh.index = std::move(SimplifiedIndexes);
	return Error * meshopt_simplifyScale(Positions, VertexCount, sizeof(glm::vec3));
}

Mesh MergeClusters(const FClusterDAG& DAG, const FClusterGroup& Group)
{
	Mesh Merged;
	std::unordered_map<FMergeVertexKey, uint32_t, FMergeVertexKeyHash> VertexToIndex;

	for (FClusterRef ChildRef : Group.Children)
	{
		const FCluster& Child = DAG.Clusters[ChildRef];
		std::vector<uint32_t> VertexRemap(Child.Positions.size());
		for (uint32_t VertexIndex = 0; VertexIndex < Child.Positions.size(); ++VertexIndex)
		{
			FMergeVertexKey VertexKey;
			AppendMergeVertexValue(VertexKey, Child.Positions[VertexIndex]);
			if (!Child.FlatShaded && !Child.Normals.empty()) AppendMergeVertexValue(VertexKey, Child.Normals[VertexIndex]);
			if (!Child.Tangents.empty()) AppendMergeVertexValue(VertexKey, Child.Tangents[VertexIndex].w);
			if (!Child.TexCoords.empty()) AppendMergeVertexValue(VertexKey, Child.TexCoords[VertexIndex]);
			if (!Child.Colors.empty()) AppendMergeVertexValue(VertexKey, Child.Colors[VertexIndex]);
			if (!Child.BoneIndices.empty()) AppendMergeVertexValue(VertexKey, Child.BoneIndices[VertexIndex]);
			if (!Child.BoneWeights.empty()) AppendMergeVertexValue(VertexKey, Child.BoneWeights[VertexIndex]);

			auto [Vertex, Inserted] = VertexToIndex.try_emplace(VertexKey,
				static_cast<uint32_t>(Merged.position.size()));
			VertexRemap[VertexIndex] = Vertex->second;
			if (!Inserted)
				continue;

			Merged.position.push_back(Child.Positions[VertexIndex]);
			if (!Child.FlatShaded && !Child.Normals.empty()) Merged.normal.push_back(Child.Normals[VertexIndex]);
			if (!Child.Tangents.empty()) Merged.tangent.push_back(Child.Tangents[VertexIndex]);
			if (!Child.TexCoords.empty()) Merged.texCoord.push_back(Child.TexCoords[VertexIndex]);
			if (!Child.Colors.empty()) Merged.color.push_back(Child.Colors[VertexIndex]);
			if (!Child.BoneIndices.empty()) Merged.boneIndex.push_back(Child.BoneIndices[VertexIndex]);
			if (!Child.BoneWeights.empty()) Merged.boneWeight.push_back(Child.BoneWeights[VertexIndex]);
		}

		for (uint32_t Index : Child.Indexes)
			Merged.index.push_back(VertexRemap[Index]);
	}
	return Merged;
}

uint32_t EstimateClusterGPUBytes(const FCluster& Cluster)
{
	uint64_t Bytes = 0;
	Bytes += Cluster.Positions.size() * sizeof(glm::vec3);
	Bytes += Cluster.Normals.size() * sizeof(glm::vec3);
	Bytes += Cluster.Tangents.size() * sizeof(glm::vec4);
	Bytes += Cluster.TexCoords.size() * sizeof(glm::vec2);
	Bytes += Cluster.Colors.size() * sizeof(glm::vec3);
	Bytes += Cluster.BoneIndices.size() * sizeof(glm::ivec4);
	Bytes += Cluster.BoneWeights.size() * sizeof(glm::vec4);
	Bytes += Cluster.Indexes.size() * sizeof(uint32_t);
	Bytes += Cluster.ExternalEdges.size() * sizeof(uint8_t);
	return static_cast<uint32_t>(std::min<uint64_t>(Bytes, std::numeric_limits<uint32_t>::max()));
}

float HierarchyBoundsSurfaceArea(const AxisAlignedBox& Bounds)
{
	const glm::vec3 Extent = Bounds.GetHalfExtent() * 2.0f;
	return 2.0f * (Extent.x * Extent.y + Extent.y * Extent.z + Extent.z * Extent.x);
}

std::filesystem::path GetPageDataPath(const std::filesystem::path& MetadataPath, uint32_t PageIndex)
{
	return MetadataPath.string() + ".page" + std::to_string(PageIndex);
}

} // namespace


// UE: Resources.ClusterDAG.AddMesh
// 负责原始Mesh的分簇，汇总到FClusterDAG中
bool FClusterDAG::AddMesh(const Mesh& InputMesh)
{
	std::vector<FCluster> NewClusters;
	const size_t VertexCount = InputMesh.position.size();
	const auto Valid = [VertexCount](const auto& Stream) { return Stream.empty() || Stream.size() == VertexCount; };
	if (InputMesh.index.empty() || InputMesh.index.size() % 3 != 0 ||
		InputMesh.index.size() > std::numeric_limits<int32_t>::max() ||
		!Valid(InputMesh.normal) || !Valid(InputMesh.tangent) || !Valid(InputMesh.texCoord) ||
		!Valid(InputMesh.color) || !Valid(InputMesh.boneIndex) || !Valid(InputMesh.boneWeight) ||
		std::any_of(InputMesh.index.begin(), InputMesh.index.end(), [VertexCount](uint32_t i) { return i >= VertexCount; }))
	{
		LOG_ERROR("[Nanite] Invalid triangle indices or vertex streams ({} vertices, {} indices).", VertexCount, InputMesh.index.size());
		return false;
	}

	if (!BuildTriangleClusters(InputMesh, HasFaceNormals(InputMesh), NewClusters))
		return false;

	const uint32_t BaseCluster = static_cast<uint32_t>(Clusters.size());
	std::vector<FClusterRef> MeshClusters;
	MeshClusters.reserve(NewClusters.size());
	float MeshSurfaceArea = 0.0f;
	for (uint32_t Index = 0; Index < NewClusters.size(); ++Index)
	{
		FCluster& Cluster = NewClusters[Index];
		Cluster.EdgeLength *= -1.0f; // Leaf cluster.
		MeshSurfaceArea += Cluster.SurfaceArea;
		MeshClusters.push_back(BaseCluster + Index);
	}

	MeshInput.reserve(MeshInput.size() + 1);
	Clusters.insert(Clusters.end(), std::make_move_iterator(NewClusters.begin()),
		std::make_move_iterator(NewClusters.end()));
	MeshInput.push_back(std::move(MeshClusters));
	LODLevels.emplace_back();
	SurfaceArea += MeshSurfaceArea;
	return true;
}

void FClusterDAG::ReduceMesh(uint32_t MeshIndex)
{
	if (MeshIndex >= MeshInput.size() || !LODLevels[MeshIndex].empty())
		return;

	auto& Levels = LODLevels[MeshIndex];
	std::vector<FClusterRef> Active = MeshInput[MeshIndex];
	std::vector<FClusterRef> TerminalClusters;
	Levels.push_back(Active);
	while (!Active.empty())
	{
		const size_t GroupOffset = Groups.size();
		GroupTriangleClusters(Active);
		std::vector<FClusterRef> Parents;
		for (size_t Index = GroupOffset; Index < Groups.size(); ++Index)
		{
			if (!ReduceGroup(static_cast<uint32_t>(Index), Parents))
			{
				// A terminal group has no parents. Keep its geometry in every
				// coarser fixed-LOD preview without reducing it a second time.
				auto& Group = Groups[Index];
				Group.Terminal = true;
				Group.ParentLODError = std::numeric_limits<float>::infinity();
				TerminalClusters.insert(TerminalClusters.end(), Group.Children.begin(), Group.Children.end());
			}
		}

		LOG_INFO("[Nanite] Mesh {} LOD {}: {} active clusters, {} groups, {} parents, {} terminal clusters.",
			MeshIndex, Levels.size() - 1, Active.size(), Groups.size() - GroupOffset,
			Parents.size(), TerminalClusters.size());
		if (Parents.empty())
			break;

		// Every successful group cuts at least 10% of its triangles. The
		// cluster count alone can stay constant even when reduction succeeds.
		Active = std::move(Parents);
		auto& Preview = Levels.emplace_back(Active);
		Preview.insert(Preview.end(), TerminalClusters.begin(), TerminalClusters.end());
	}
	MeshInput[MeshIndex] = Levels.back();
}

void FClusterDAG::SortGroupClusters()
{
	const glm::vec3 SortDirection(1.0f);

	for (FClusterGroup& Group : Groups)
	{
		std::sort(Group.Children.begin(), Group.Children.end(),
			[this, SortDirection](FClusterRef A, FClusterRef B)
			{
				const FCluster& ClusterA = Clusters.at(A);
				const FCluster& ClusterB = Clusters.at(B);
				const float DotA = glm::dot(ClusterA.Bounds.GetCenter(), SortDirection);
				const float DotB = glm::dot(ClusterB.Bounds.GetCenter(), SortDirection);
				if (DotA != DotB)
					return DotA < DotB;
				return A < B;
			});
	}
}

std::vector<uint32_t> FClusterDAG::CalculateClusterGroupPermutation() const
{
	struct FClusterGroupSortEntry
	{
		uint32_t MipLevel = 0;
		uint32_t MortonXYZ = 0;
		uint32_t OldIndex = 0;
	};

	std::vector<uint32_t> Permutation(Groups.size());
	if (Groups.empty())
		return Permutation;

	glm::vec3 MinCenter(std::numeric_limits<float>::max());
	glm::vec3 MaxCenter(std::numeric_limits<float>::lowest());
	for (const FClusterGroup& Group : Groups)
	{
		const glm::vec3 Center = Group.LODBounds.GetCenter();
		MinCenter = glm::min(MinCenter, Center);
		MaxCenter = glm::max(MaxCenter, Center);
	}

	const glm::vec3 Extent = MaxCenter - MinCenter;
	const float MaxExtent = std::max({ Extent.x, Extent.y, Extent.z });
	const float Scale = MaxExtent > 0.0f ? 1023.0f / MaxExtent : 1.0f;

	auto MortonCode3 = [](uint32_t Coordinate)
	{
		uint32_t Result = 0;
		for (uint32_t Bit = 0; Bit < 10; ++Bit)
			Result |= ((Coordinate >> Bit) & 1u) << (3u * Bit);
		return Result;
	};

	std::vector<FClusterGroupSortEntry> Entries;
	Entries.reserve(Groups.size());
	for (uint32_t Index = 0; Index < Groups.size(); ++Index)
	{
		const FClusterGroup& Group = Groups[Index];
		const glm::vec3 ScaledCenter = (Group.LODBounds.GetCenter() - MinCenter) * Scale + 0.5f;
		auto Quantize = [](float Value)
		{
			return static_cast<uint32_t>(std::clamp(static_cast<int32_t>(Value), 0, 1023));
		};

		const uint32_t X = Quantize(ScaledCenter.x);
		const uint32_t Y = Quantize(ScaledCenter.y);
		const uint32_t Z = Quantize(ScaledCenter.z);
		uint32_t MortonXYZ = (MortonCode3(Z) << 2u) |
			(MortonCode3(Y) << 1u) | MortonCode3(X);
		if ((Group.MipLevel & 1u) != 0)
			MortonXYZ ^= 0xFFFFFFFFu;

		Entries.push_back({ Group.MipLevel, MortonXYZ, Index });
	}

	std::sort(Entries.begin(), Entries.end(), [](const FClusterGroupSortEntry& A,
		const FClusterGroupSortEntry& B)
	{
		if (A.MipLevel != B.MipLevel)
			return A.MipLevel > B.MipLevel;
		if (A.MortonXYZ != B.MortonXYZ)
			return A.MortonXYZ < B.MortonXYZ;
		return A.OldIndex < B.OldIndex;
	});

	for (uint32_t Index = 0; Index < Entries.size(); ++Index)
		Permutation[Index] = Entries[Index].OldIndex;
	return Permutation;
}

bool FClusterDAG::AssignClustersToPages(uint32_t MaxRootPages)
{
	if (MaxRootPages == 0)
		return false;

	SortGroupClusters();
	const std::vector<uint32_t> GroupPermutation = CalculateClusterGroupPermutation();
	Pages.clear();
	GroupParts.clear();
	PageRangeLookup.clear();
	Pages.emplace_back();
	Pages.back().IsRootPage = true;

	for (FCluster& Cluster : Clusters)
		Cluster.PageIndex = ~0u;
	for (FClusterGroup& Group : Groups)
		Group.PageRangeKey = {};

	auto TryAddClusterToPage = [](FPage& Page, const FCluster& Cluster, bool bRootPage)
	{
		const uint64_t NewBytes = static_cast<uint64_t>(Page.EstimatedGPUBytes) +
			EstimateClusterGPUBytes(Cluster);
		const uint32_t NewClusterCount = Page.NumClusters + 1;
		const uint32_t PageCapacity = bRootPage ? FPage::RootPageSizeBytes : FPage::StreamingPageSizeBytes;
		if (NewBytes > PageCapacity || NewClusterCount > FPage::MaxClusters)
			return false;

		Page.EstimatedGPUBytes = static_cast<uint32_t>(NewBytes);
		Page.NumClusters = NewClusterCount;
		return true;
	};

	for (uint32_t GroupID : GroupPermutation)
	{
		FClusterGroup& Group = Groups.at(GroupID);
		if (Group.Children.empty())
			continue;

		uint32_t GroupStartPage = ~0u;
		for (FClusterRef ClusterRef : Group.Children)
		{
			if (ClusterRef >= Clusters.size())
				return false;

			FCluster& Cluster = Clusters[ClusterRef];
			FPage* Page = &Pages.back();
			const bool bRootPage = Pages.size() - 1u < MaxRootPages;
			if (!TryAddClusterToPage(*Page, Cluster, bRootPage))
			{
				if (Page->NumClusters == 0)
				{
					LOG_ERROR("[Nanite] Cluster {} is too large for a Page.", ClusterRef);
					return false;
				}

				Pages.emplace_back();
				Page = &Pages.back();
				Page->IsRootPage = Pages.size() - 1u < MaxRootPages;
				const bool bNewRootPage = Pages.size() - 1u < MaxRootPages;
				if (!TryAddClusterToPage(*Page, Cluster, bNewRootPage))
					return false;
			}

			const uint32_t PageIndex = static_cast<uint32_t>(Pages.size() - 1u);
			if (Page->PartsNum == 0 ||
				GroupParts[Page->PartsStartIndex + Page->PartsNum - 1].GroupIndex != GroupID)
			{
				if (Page->PartsNum == 0)
					Page->PartsStartIndex = static_cast<uint32_t>(GroupParts.size());

				++Page->PartsNum;
				GroupParts.push_back({});
				GroupParts.back().GroupIndex = GroupID;
				GroupParts.back().PageIndex = PageIndex;
			}

			FClusterGroupPart& Part = GroupParts.back();
			if (Part.Clusters.empty())
			{
				Part.PageClusterOffset = Page->NumClusters - 1;
				Part.Bounds = Cluster.Bounds;
				Part.MinLODError = Cluster.LODError;
			}
			else
			{
				Part.Bounds.Merge(Cluster.Bounds);
				Part.MinLODError = std::min(Part.MinLODError, Cluster.LODError);
			}
			Part.Clusters.push_back(ClusterRef);
			Cluster.PageIndex = PageIndex;
			if (GroupStartPage == ~0u)
				GroupStartPage = PageIndex;
		}

		const uint32_t NumPages = static_cast<uint32_t>(Pages.size()) - GroupStartPage;
		Group.PageRangeKey.StartIndex = GroupStartPage;
		Group.PageRangeKey.NumPages = NumPages;
		Group.PageRangeKey.HasStreamingPages =
			GroupStartPage + NumPages > MaxRootPages;
	}

	LOG_INFO("[Nanite] Assigned {} Groups to {} Pages and {} Parts.",
		Groups.size(), Pages.size(), GroupParts.size());
	return true;
}

void FClusterDAG::BuildHierarchies()
{
	HierarchyNodes.clear();
	HierarchyRootIndices.clear();
	HierarchyRootIndex = ~0u;
	if (GroupParts.empty())
		return;

	uint32_t MaxMipLevel = 0;
	for (const FClusterGroupPart& Part : GroupParts)
	{
		if (Part.GroupIndex >= Groups.size())
			continue;
		MaxMipLevel = std::max(MaxMipLevel, Groups[Part.GroupIndex].MipLevel + 1u);
	}

	std::vector<std::vector<uint32_t>> NodesByMip(MaxMipLevel + 1u);
	for (uint32_t PartIndex = 0; PartIndex < GroupParts.size(); ++PartIndex)
	{
		const FClusterGroupPart& Part = GroupParts[PartIndex];
		if (Part.GroupIndex >= Groups.size())
			continue;

		FHierarchyBuildNode Node;
		Node.GroupPartIndex = PartIndex;
		Node.MipLevel = Groups[Part.GroupIndex].MipLevel + 1u;
		Node.Bounds = Part.Bounds;
		NodesByMip[Node.MipLevel].push_back(static_cast<uint32_t>(HierarchyNodes.size()));
		HierarchyNodes.push_back(std::move(Node));
	}

	for (std::vector<uint32_t>& MipNodes : NodesByMip)
	{
		if (!MipNodes.empty())
			HierarchyRootIndices.push_back(BuildHierarchyTopDown(std::move(MipNodes)));
	}

	if (HierarchyRootIndices.size() == 1)
	{
		HierarchyRootIndex = HierarchyRootIndices.front();
	}
	else if (!HierarchyRootIndices.empty())
	{
		HierarchyRootIndex = BuildHierarchyTopDown(HierarchyRootIndices);
	}

	LOG_INFO("[Nanite] Built hierarchy with {} nodes, {} mip roots, root {}.",
		HierarchyNodes.size(), HierarchyRootIndices.size(), HierarchyRootIndex);
}

bool FClusterDAG::WritePages(const std::filesystem::path& OutputPath, uint32_t MaxRootPages) const
{
	if (OutputPath.empty() || MaxRootPages == 0 || Pages.empty())
		return false;

	std::error_code Error;
	if (!OutputPath.parent_path().empty())
		std::filesystem::create_directories(OutputPath.parent_path(), Error);
	if (Error)
		return false;

	FPageArchiveMetadata Metadata;
	Metadata.Pages = Pages;
	Metadata.GroupParts = GroupParts;
	Metadata.HierarchyNodes = HierarchyNodes;
	Metadata.HierarchyRootIndices = HierarchyRootIndices;
	Metadata.HierarchyRootIndex = HierarchyRootIndex;
	{
		std::ofstream Output(OutputPath, std::ios::binary | std::ios::trunc);
		if (!Output.is_open())
			return false;
		cereal::BinaryOutputArchive Archive(Output);
		Archive(Metadata);
	}

	uint32_t TotalClusters = 0;
	for (uint32_t PageIndex = 0; PageIndex < Pages.size(); ++PageIndex)
	{
		const FPage& Page = Pages[PageIndex];
		if (Page.PartsStartIndex + Page.PartsNum > GroupParts.size())
			return false;

		std::vector<FPageClusterData> PageClusters;
		PageClusters.reserve(Page.NumClusters);
		for (uint32_t LocalPart = 0; LocalPart < Page.PartsNum; ++LocalPart)
		{
			const FClusterGroupPart& Part = GroupParts[Page.PartsStartIndex + LocalPart];
			if (Part.PageIndex != PageIndex)
				return false;
			for (FClusterRef ClusterRef : Part.Clusters)
			{
				if (ClusterRef >= Clusters.size())
					return false;

				const FCluster& Cluster = Clusters[ClusterRef];
				PageClusters.push_back({ ClusterRef, Cluster.Positions, Cluster.Normals,
					Cluster.Tangents, Cluster.TexCoords, Cluster.Colors, Cluster.BoneIndices,
					Cluster.BoneWeights, Cluster.Indexes, Cluster.ExternalEdges });
				++TotalClusters;
			}
		}

		if (PageClusters.size() != Page.NumClusters)
			return false;

		const std::filesystem::path PagePath = GetPageDataPath(OutputPath, PageIndex);
		std::ofstream Output(PagePath, std::ios::binary | std::ios::trunc);
		if (!Output.is_open())
			return false;
		cereal::BinaryOutputArchive Archive(Output);
		Archive(PageIndex, PageClusters);
		if (!Output.good())
			return false;
	}

	LOG_INFO("[Nanite] Wrote {} Pages and {} Clusters to [{}].",
		Pages.size(), TotalClusters, OutputPath.string());
	return true;
}

bool LoadPageArchiveMetadata(const std::filesystem::path& MetadataPath,
	FPageArchiveMetadata& OutMetadata)
{
	std::ifstream Input(MetadataPath, std::ios::binary);
	if (!Input.is_open())
		return false;

	try
	{
		cereal::BinaryInputArchive Archive(Input);
		Archive(OutMetadata);
		return OutMetadata.Version == 1 && !OutMetadata.Pages.empty();
	}
	catch (const std::exception& Exception)
	{
		LOG_ERROR("[Nanite] Failed to load Page metadata [{}]: {}.",
			MetadataPath.string(), Exception.what());
		return false;
	}
}

bool LoadPageArchivePage(const std::filesystem::path& MetadataPath,
	const FPageArchiveMetadata& Metadata, uint32_t PageIndex,
	std::vector<FPageClusterData>& OutClusters)
{
	if (PageIndex >= Metadata.Pages.size())
		return false;

	std::ifstream Input(GetPageDataPath(MetadataPath, PageIndex), std::ios::binary);
	if (!Input.is_open())
		return false;

	try
	{
		uint32_t StoredPageIndex = ~0u;
		std::vector<FPageClusterData> ClustersForPage;
		cereal::BinaryInputArchive Archive(Input);
		Archive(StoredPageIndex, ClustersForPage);
		if (StoredPageIndex != PageIndex || ClustersForPage.size() != Metadata.Pages[PageIndex].NumClusters)
			return false;
		OutClusters = std::move(ClustersForPage);
		return true;
	}
	catch (const std::exception& Exception)
	{
		LOG_ERROR("[Nanite] Failed to load Page {} from [{}]: {}.",
			PageIndex, MetadataPath.string(), Exception.what());
		return false;
	}
}

bool LoadRootPages(const std::filesystem::path& MetadataPath,
	FPageArchiveMetadata& OutMetadata,
	std::vector<std::vector<FPageClusterData>>& OutRootPages)
{
	if (!LoadPageArchiveMetadata(MetadataPath, OutMetadata))
		return false;

	OutRootPages.clear();
	for (uint32_t PageIndex = 0; PageIndex < OutMetadata.Pages.size(); ++PageIndex)
	{
		if (!OutMetadata.Pages[PageIndex].IsRootPage)
			continue;

		OutRootPages.emplace_back();
		if (!LoadPageArchivePage(MetadataPath, OutMetadata, PageIndex, OutRootPages.back()))
			return false;
	}
	return !OutRootPages.empty();
}

uint32_t FClusterDAG::BuildHierarchyTopDown(std::vector<uint32_t> NodeIndices)
{
	if (NodeIndices.size() == 1)
		return NodeIndices.front();

	const uint32_t RootIndex = static_cast<uint32_t>(HierarchyNodes.size());
	HierarchyNodes.emplace_back();

	if (NodeIndices.size() <= 4)
	{
		HierarchyNodes[RootIndex].Children = std::move(NodeIndices);
	}
	else
	{
		const uint32_t ChildCount = 4;
		const uint32_t BaseSize = static_cast<uint32_t>(NodeIndices.size()) / ChildCount;
		const uint32_t Remainder = static_cast<uint32_t>(NodeIndices.size()) % ChildCount;
		float BestCost = std::numeric_limits<float>::max();
		uint32_t BestAxis = 0;

		for (uint32_t Axis = 0; Axis < 3; ++Axis)
		{
			std::vector<uint32_t> Sorted = NodeIndices;
			std::sort(Sorted.begin(), Sorted.end(), [this, Axis](uint32_t A, uint32_t B)
			{
				const glm::vec3 CenterA = HierarchyNodes[A].Bounds.GetCenter();
				const glm::vec3 CenterB = HierarchyNodes[B].Bounds.GetCenter();
				if (CenterA[Axis] != CenterB[Axis])
					return CenterA[Axis] < CenterB[Axis];
				return A < B;
			});

			float Cost = 0.0f;
			uint32_t Offset = 0;
			for (uint32_t Child = 0; Child < ChildCount; ++Child)
			{
				const uint32_t ChildSize = BaseSize + (Child < Remainder ? 1u : 0u);
				AxisAlignedBox Bounds = HierarchyNodes[Sorted[Offset]].Bounds;
				for (uint32_t Index = 1; Index < ChildSize; ++Index)
					Bounds.Merge(HierarchyNodes[Sorted[Offset + Index]].Bounds);
				Cost += HierarchyBoundsSurfaceArea(Bounds);
				Offset += ChildSize;
			}

			if (Cost < BestCost)
			{
				BestCost = Cost;
				BestAxis = Axis;
			}
		}

		std::sort(NodeIndices.begin(), NodeIndices.end(), [this, BestAxis](uint32_t A, uint32_t B)
		{
			const glm::vec3 CenterA = HierarchyNodes[A].Bounds.GetCenter();
			const glm::vec3 CenterB = HierarchyNodes[B].Bounds.GetCenter();
			if (CenterA[BestAxis] != CenterB[BestAxis])
				return CenterA[BestAxis] < CenterB[BestAxis];
			return A < B;
		});

		uint32_t Offset = 0;
		for (uint32_t Child = 0; Child < ChildCount; ++Child)
		{
			const uint32_t ChildSize = BaseSize + (Child < Remainder ? 1u : 0u);
			std::vector<uint32_t> ChildIndices(
				NodeIndices.begin() + Offset,
				NodeIndices.begin() + Offset + ChildSize);
			const uint32_t ChildRoot = BuildHierarchyTopDown(std::move(ChildIndices));
			HierarchyNodes[RootIndex].Children.push_back(ChildRoot);
			Offset += ChildSize;
		}
	}

	if (!HierarchyNodes[RootIndex].Children.empty())
	{
		HierarchyNodes[RootIndex].Bounds =
			HierarchyNodes[HierarchyNodes[RootIndex].Children.front()].Bounds;
		for (size_t Index = 1; Index < HierarchyNodes[RootIndex].Children.size(); ++Index)
			HierarchyNodes[RootIndex].Bounds.Merge(
				HierarchyNodes[HierarchyNodes[RootIndex].Children[Index]].Bounds);
	}

	return RootIndex;
}

bool FClusterDAG::BuildMeshForLOD(uint32_t MeshIndex, uint32_t LODLevel, Mesh& OutMesh,
	std::vector<FClusterRef>* TriangleClusters) const
{
	if (MeshIndex >= LODLevels.size() || LODLevel >= LODLevels[MeshIndex].size())
		return false;

	OutMesh = Mesh{};
	if (TriangleClusters)
		TriangleClusters->clear();
	bool HasPositions = false;
	for (FClusterRef ClusterRef : LODLevels[MeshIndex][LODLevel])
	{
		const FCluster& Cluster = Clusters[ClusterRef];
		const uint32_t BaseVertex = static_cast<uint32_t>(OutMesh.position.size());
		OutMesh.position.insert(OutMesh.position.end(), Cluster.Positions.begin(), Cluster.Positions.end());
		if (!Cluster.Normals.empty())
			OutMesh.normal.insert(OutMesh.normal.end(), Cluster.Normals.begin(), Cluster.Normals.end());
		if (!Cluster.Tangents.empty())
			OutMesh.tangent.insert(OutMesh.tangent.end(), Cluster.Tangents.begin(), Cluster.Tangents.end());
		if (!Cluster.TexCoords.empty())
			OutMesh.texCoord.insert(OutMesh.texCoord.end(), Cluster.TexCoords.begin(), Cluster.TexCoords.end());
		if (!Cluster.Colors.empty())
			OutMesh.color.insert(OutMesh.color.end(), Cluster.Colors.begin(), Cluster.Colors.end());
		if (!Cluster.BoneIndices.empty())
			OutMesh.boneIndex.insert(OutMesh.boneIndex.end(), Cluster.BoneIndices.begin(), Cluster.BoneIndices.end());
		if (!Cluster.BoneWeights.empty())
			OutMesh.boneWeight.insert(OutMesh.boneWeight.end(), Cluster.BoneWeights.begin(), Cluster.BoneWeights.end());
		for (uint32_t Index : Cluster.Indexes)
			OutMesh.index.push_back(BaseVertex + Index);
		if (TriangleClusters)
			TriangleClusters->insert(TriangleClusters->end(), Cluster.Indexes.size() / 3, ClusterRef);

		if (!Cluster.Positions.empty())
		{
			if (!HasPositions)
			{
				OutMesh.aabb = Cluster.Bounds;
				HasPositions = true;
			}
			else
			{
				OutMesh.aabb.Merge(Cluster.Bounds);
			}
		}
	}

	if (!HasPositions || OutMesh.index.empty())
		return false;
	OutMesh.box = BoundingBox(OutMesh.aabb);
	OutMesh.sphere = BoundingSphere(OutMesh.aabb);
	return true;
}

void FClusterDAG::GroupTriangleClusters(const std::vector<FClusterRef>& LevelClusters)
{
	constexpr uint32_t MaxGroupSize = FClusterGroup::GroupSize;
	const uint32_t Count = static_cast<uint32_t>(LevelClusters.size());
	if (Count <= MaxGroupSize)
	{
		Groups.emplace_back().Children = LevelClusters;
		return;
	}

	struct FEdgeRef { uint32_t Owner, Edge; };
	std::vector<FEdgeRef> Edges;
	for (uint32_t Owner = 0; Owner < Count; ++Owner)
	{
		const FCluster& Cluster = Clusters[LevelClusters[Owner]];
		for (uint32_t Edge = 0; Edge < Cluster.Indexes.size(); ++Edge)
		{
			// Parents were partitioned separately per group. Their open edges
			// can have neighbors in another group's parent mesh.
			if (Cluster.ExternalEdges[Edge] || Cluster.MipLevel > 0)
				Edges.push_back({ Owner, Edge });
		}
	}

	std::vector<std::vector<uint32_t>> Neighbors(Count);
	MatchEdges(static_cast<uint32_t>(Edges.size()), [&](uint32_t Index, bool End) -> FEdgeVertex
	{
		const auto [Owner, Edge] = Edges[Index];
		const FCluster& C = Clusters[LevelClusters[Owner]];
		const auto V = C.Indexes[End ? Cycle3(Edge) : Edge];
		return { C.Positions[V], C.FlatShaded || C.Normals.empty() ? glm::vec3(0) : C.Normals[V],
			C.TexCoords.empty() ? glm::vec2(0) : C.TexCoords[V] };
	}, [&](uint32_t First, uint32_t Second)
	{
		const uint32_t A = Edges[First].Owner, B = Edges[Second].Owner;
		if (A != B)
		{
			Neighbors[A].push_back(B);
			Neighbors[B].push_back(A);
		}
	});

	FGraphPartitioner Partitioner(Count, MaxGroupSize - 4, MaxGroupSize);
	auto Graph = std::unique_ptr<FGraphPartitioner::FGraphData>(Partitioner.NewGraph(Count * 6));
	for (uint32_t Node = 0; Node < Count; ++Node)
	{
		Graph->AdjacencyOffset[Node] = static_cast<int32_t>(Graph->Adjacency.size());
		AddNeighbors(Partitioner, *Graph, Neighbors[Node]);
	}
	Graph->AdjacencyOffset[Count] = static_cast<int32_t>(Graph->Adjacency.size());
	if (!Partitioner.PartitionStrict(*Graph))
	{
		for (uint32_t Begin = 0; Begin < Count; Begin += MaxGroupSize)
			Groups.emplace_back().Children.assign(LevelClusters.begin() + Begin,
				LevelClusters.begin() + std::min(Begin + MaxGroupSize, Count));
		return;
	}

	for (const auto& Range : Partitioner.Ranges)
	{
		auto& Group = Groups.emplace_back();
		for (int32_t Index = Range.Begin; Index < Range.End; ++Index)
			Group.Children.push_back(LevelClusters[Partitioner.Indexes[Index]]);
	}
}

bool FClusterDAG::ReduceGroup(uint32_t GroupIndex, std::vector<FClusterRef>& OutParents)
{
	auto& Group = Groups[GroupIndex];
	const auto& First = Clusters[Group.Children.front()];
	Group.MipLevel = First.MipLevel;
	Group.Bounds = First.Bounds;
	Group.LODBounds = First.LODBounds;
	for (FClusterRef Ref : Group.Children)
	{
		auto& Child = Clusters[Ref];
		Child.GroupIndex = GroupIndex;
		Group.Bounds.Merge(Child.Bounds);
		Group.LODBounds.Merge(Child.LODBounds);
		Group.ParentLODError = std::max(Group.ParentLODError, Child.LODError);
	}
	if (Group.Children.size() == 1)
		return false;

	Mesh Merged = MergeClusters(*this, Group);
	const uint32_t OriginalCount = Merged.TriangleNum();
	const float Error = SimplifyMesh(Merged, std::max(1u, OriginalCount / 4));
	if (uint64_t(Merged.TriangleNum()) * 10 > uint64_t(OriginalCount) * 9)
		return false;

	if (First.FlatShaded)
		RestoreFaceNormals(Merged);
	std::vector<FCluster> ParentClusters;
	if (!BuildTriangleClusters(Merged, First.FlatShaded, ParentClusters) || ParentClusters.empty())
	{
		LOG_ERROR("[Nanite] Group {} could not partition its {} simplified triangles into parent clusters.",
			GroupIndex, Merged.TriangleNum());
		return false;
	}

	Group.ParentLODError = std::max(Group.ParentLODError, Error);
	for (FCluster& Parent : ParentClusters)
	{
		Parent.MipLevel = Group.MipLevel + 1;
		Parent.LODBounds = Group.LODBounds;
		Parent.LODError = Group.ParentLODError;
		Parent.GeneratingGroupIndex = GroupIndex;
		OutParents.push_back(static_cast<uint32_t>(Clusters.size()));
		Clusters.push_back(std::move(Parent));
	}
	return true;
}

} // namespace Nanite
} // namespace GameEngine
