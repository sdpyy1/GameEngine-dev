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
#include <memory>
#include <unordered_map>
#include <utility>

namespace GameEngine {
namespace Nanite {

namespace {

constexpr int32_t SharedEdgeCost = 4 * 65;

FAdjacency BuildTriangleAdjacency(const Mesh& InputMesh)
{
	const uint32_t IndexCount = static_cast<uint32_t>(InputMesh.index.size());
	FAdjacency Adjacency(IndexCount);
	FEdgeHash EdgeHash;

	auto GetPosition = [&InputMesh](uint32_t EdgeIndex)
	{
		return InputMesh.position[InputMesh.index[EdgeIndex]];
	};

	for (uint32_t EdgeIndex = 0; EdgeIndex < IndexCount; ++EdgeIndex)
		EdgeHash.Add(EdgeIndex, GetPosition);

	std::vector<std::pair<int32_t, int32_t>> NonManifoldMatches;
	for (uint32_t EdgeIndex = 0; EdgeIndex < IndexCount; ++EdgeIndex)
	{
		std::vector<std::pair<int32_t, int32_t>> MatchingEdges;
		EdgeHash.ForAllMatching(
			EdgeIndex,
			GetPosition,
			[&MatchingEdges](int32_t EdgeIndex0, int32_t EdgeIndex1)
			{
				MatchingEdges.emplace_back(EdgeIndex0, EdgeIndex1);
			});

		if (MatchingEdges.size() == 1)
		{
			Adjacency.Direct[EdgeIndex] = MatchingEdges.front().second;
		}
		else if (MatchingEdges.size() > 1)
		{
			Adjacency.Direct[EdgeIndex] = -2;
			NonManifoldMatches.insert(NonManifoldMatches.end(), MatchingEdges.begin(), MatchingEdges.end());
		}
	}

	std::sort(NonManifoldMatches.begin(), NonManifoldMatches.end());
	for (const auto& Edge : NonManifoldMatches)
		Adjacency.Link(static_cast<uint32_t>(Edge.first), static_cast<uint32_t>(Edge.second));

	return Adjacency;
}

FDisjointSet BuildTriangleComponents(const FAdjacency& Adjacency, uint32_t TriangleCount)
{
	FDisjointSet DisjointSet(TriangleCount);
	for (uint32_t EdgeIndex = 0; EdgeIndex < TriangleCount * 3; ++EdgeIndex)
	{
		Adjacency.ForAll(EdgeIndex, [&DisjointSet](uint32_t EdgeIndex0, uint32_t EdgeIndex1)
		{
			const uint32_t TriangleIndex0 = EdgeIndex0 / 3;
			const uint32_t TriangleIndex1 = EdgeIndex1 / 3;
			if (TriangleIndex0 > TriangleIndex1)
				DisjointSet.UnionSequential(TriangleIndex0, TriangleIndex1);
		});
	}
	return DisjointSet;
}

bool BuildTriangleClusters(const Mesh& InputMesh, std::vector<FCluster>& OutClusters)
{
	const uint32_t TriangleCount = InputMesh.TriangleNum();
	const FAdjacency Adjacency = BuildTriangleAdjacency(InputMesh);
	FDisjointSet Components = BuildTriangleComponents(Adjacency, TriangleCount);
	FGraphPartitioner Partitioner(TriangleCount, FCluster::ClusterSize - 4, FCluster::ClusterSize);
	std::vector<glm::vec3> Centers(TriangleCount);
	std::vector<float> SizeSquared(TriangleCount);
	for (uint32_t Index = 0; Index < TriangleCount; ++Index)
	{
		const uint32_t Corner = Index * 3;
		const glm::vec3& A = InputMesh.position[InputMesh.index[Corner]];
		const glm::vec3& B = InputMesh.position[InputMesh.index[Corner + 1]];
		const glm::vec3& C = InputMesh.position[InputMesh.index[Corner + 2]];
		Centers[Index] = (A + B + C) / 3.0f;
		const glm::vec3 AB = B - A;
		const glm::vec3 BC = C - B;
		const glm::vec3 CA = A - C;
		SizeSquared[Index] = std::max({ glm::dot(AB, AB), glm::dot(BC, BC), glm::dot(CA, CA) });
	}
	Partitioner.BuildLocalityLinks(Components, Centers, SizeSquared);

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

		// METIS expects one entry per neighbor. Sum the weights of multiple shared edges.
		std::sort(AdjacentTriangles.begin(), AdjacentTriangles.end());
		for (size_t First = 0; First < AdjacentTriangles.size();)
		{
			const uint32_t Neighbor = AdjacentTriangles[First];
			size_t End = First + 1;
			while (End < AdjacentTriangles.size() && AdjacentTriangles[End] == Neighbor)
				++End;
			Partitioner.AddAdjacency(*Graph, Neighbor, static_cast<int32_t>(End - First) * SharedEdgeCost);
			First = End;
		}
		Partitioner.AddLocalityLinks(*Graph, TriangleIndex);
	}
	Graph->AdjacencyOffset[TriangleCount] = static_cast<int32_t>(Graph->Adjacency.size());
	if (!Partitioner.PartitionStrict(*Graph))
		return false;

	OutClusters.reserve(Partitioner.Ranges.size());
	for (const FGraphPartitioner::FRange& Range : Partitioner.Ranges)
	{
		OutClusters.emplace_back(InputMesh, Range.Begin, Range.End,
			Partitioner.Indexes, Partitioner.SortedTo, Adjacency);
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
		size_t Hash = 0;
		for (uint32_t Index = 0; Index < Key.Count; ++Index)
			Hash = Hash * 16777619u ^ Key.Bits[Index];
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
	constexpr float TargetError = 1.0f;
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
			if (!Child.Normals.empty()) AppendMergeVertexValue(VertexKey, Child.Normals[VertexIndex]);
			if (!Child.Tangents.empty()) AppendMergeVertexValue(VertexKey, Child.Tangents[VertexIndex]);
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
			if (!Child.Normals.empty()) Merged.normal.push_back(Child.Normals[VertexIndex]);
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

struct FClusterEdgeKey
{
	std::array<uint32_t, 6> Bits{};

	bool operator==(const FClusterEdgeKey& Other) const
	{
		return Bits == Other.Bits;
	}
};

struct FClusterEdgeKeyHash
{
	size_t operator()(const FClusterEdgeKey& Key) const
	{
		size_t Hash = 0;
		for (uint32_t Value : Key.Bits)
			Hash = Hash * 16777619u ^ Value;
		return Hash;
	}
};

FClusterEdgeKey MakeClusterEdgeKey(const glm::vec3& A, const glm::vec3& B)
{
	std::array<uint32_t, 3> ABits;
	std::array<uint32_t, 3> BBits;
	std::memcpy(ABits.data(), &A, sizeof(ABits));
	std::memcpy(BBits.data(), &B, sizeof(BBits));
	for (uint32_t& Bits : ABits)
	{
		if ((Bits & 0x7fffffffu) == 0)
			Bits = 0;
	}
	for (uint32_t& Bits : BBits)
	{
		if ((Bits & 0x7fffffffu) == 0)
			Bits = 0;
	}
	if (ABits > BBits)
		std::swap(ABits, BBits);

	FClusterEdgeKey Key;
	std::copy(ABits.begin(), ABits.end(), Key.Bits.begin());
	std::copy(BBits.begin(), BBits.end(), Key.Bits.begin() + 3);
	return Key;
}

} // namespace


// UE: Resources.ClusterDAG.AddMesh
// 负责原始Mesh的分簇，汇总到FClusterDAG中
bool FClusterDAG::AddMesh(const Mesh& InputMesh)
{
	std::vector<FCluster> NewClusters;
	if (!BuildTriangleClusters(InputMesh, NewClusters))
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
	std::vector<FClusterRef> LevelClusters = MeshInput[MeshIndex];
	uint32_t LODLevel = 0;
	LODLevels[MeshIndex].push_back(LevelClusters);
	while (LevelClusters.size() > 1)
	{
		const size_t GroupOffset = Groups.size();
		GroupTriangleClusters(LevelClusters);
		std::vector<FClusterRef> NextLevel;
		for (size_t GroupIndex = GroupOffset; GroupIndex < Groups.size(); ++GroupIndex)
		{
			std::vector<FClusterRef> Parents;
			ReduceGroup(Groups[GroupIndex], static_cast<uint32_t>(GroupIndex), Parents);
			NextLevel.insert(NextLevel.end(), Parents.begin(), Parents.end());
		}

		LOG_INFO("[Nanite] Mesh {} LOD {}: {} groups, {} clusters.",
			MeshIndex, LODLevel, Groups.size() - GroupOffset, NextLevel.size());
		++LODLevel;

		if (NextLevel.empty() || NextLevel.size() >= LevelClusters.size())
			break;
		LevelClusters = std::move(NextLevel);
		LODLevels[MeshIndex].push_back(LevelClusters);
	}
	MeshInput[MeshIndex] = std::move(LevelClusters);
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
	constexpr size_t MaxGroupSize = 32;
	if (LevelClusters.size() <= MaxGroupSize)
	{
		FClusterGroup& Group = Groups.emplace_back();
		Group.Children = LevelClusters;
		return;
	}

	FGraphPartitioner Partitioner(static_cast<uint32_t>(LevelClusters.size()), 8, MaxGroupSize);

	std::unordered_map<FClusterEdgeKey, std::vector<uint32_t>, FClusterEdgeKeyHash> EdgeOwners;
	for (uint32_t LocalCluster = 0; LocalCluster < LevelClusters.size(); ++LocalCluster)
	{
		const FCluster& Cluster = Clusters[LevelClusters[LocalCluster]];
		for (uint32_t EdgeIndex = 0; EdgeIndex < Cluster.Indexes.size(); ++EdgeIndex)
		{
			if (EdgeIndex >= Cluster.ExternalEdges.size() || Cluster.ExternalEdges[EdgeIndex] == 0)
				continue;

			const uint32_t NextEdgeIndex = Cycle3(EdgeIndex);
			const glm::vec3& A = Cluster.Positions[Cluster.Indexes[EdgeIndex]];
			const glm::vec3& B = Cluster.Positions[Cluster.Indexes[NextEdgeIndex]];
			EdgeOwners[MakeClusterEdgeKey(A, B)].push_back(LocalCluster);
		}
	}

	std::unordered_map<uint64_t, int32_t> PairCosts;
	for (const auto& Pair : EdgeOwners)
	{
		std::vector<uint32_t> Owners = Pair.second;
		std::sort(Owners.begin(), Owners.end());
		Owners.erase(std::unique(Owners.begin(), Owners.end()), Owners.end());
		for (size_t First = 0; First < Owners.size(); ++First)
		{
			for (size_t Second = First + 1; Second < Owners.size(); ++Second)
			{
				const uint32_t A = Owners[First];
				const uint32_t B = Owners[Second];
				const uint64_t EdgeKey = (uint64_t(A) << 32u) | B;
				PairCosts[EdgeKey] += SharedEdgeCost;
			}
		}
	}

	std::vector<std::vector<std::pair<uint32_t, int32_t>>> ClusterAdjacency(LevelClusters.size());
	for (const auto& [EdgeKey, Cost] : PairCosts)
	{
		const uint32_t A = static_cast<uint32_t>(EdgeKey >> 32u);
		const uint32_t B = static_cast<uint32_t>(EdgeKey);
		ClusterAdjacency[A].emplace_back(B, Cost);
		ClusterAdjacency[B].emplace_back(A, Cost);
	}

	FDisjointSet Components(static_cast<uint32_t>(LevelClusters.size()));
	std::vector<glm::vec3> Centers(LevelClusters.size());
	std::vector<float> SizeSquared(LevelClusters.size());
	for (uint32_t Index = 0; Index < LevelClusters.size(); ++Index)
	{
		const auto& Cluster = Clusters[LevelClusters[Index]];
		Centers[Index] = Cluster.Bounds.GetCenter();
		const glm::vec3 Extent = Cluster.Bounds.GetHalfExtent() * 2.0f;
		SizeSquared[Index] = glm::dot(Extent, Extent);
		std::sort(ClusterAdjacency[Index].begin(), ClusterAdjacency[Index].end());
		for (const auto& Neighbor : ClusterAdjacency[Index])
		{
			if (Neighbor.first < Index)
				Components.UnionSequential(Index, Neighbor.first);
		}
	}
	Partitioner.BuildLocalityLinks(Components, Centers, SizeSquared);

	auto Graph = std::unique_ptr<FGraphPartitioner::FGraphData>(
		Partitioner.NewGraph(static_cast<uint32_t>(PairCosts.size() * 2)));
	for (uint32_t Node = 0; Node < LevelClusters.size(); ++Node)
	{
		Graph->AdjacencyOffset[Node] = static_cast<int32_t>(Graph->Adjacency.size());
		const uint32_t ClusterIndex = Partitioner.Indexes[Node];
		for (const auto& [Neighbor, Cost] : ClusterAdjacency[ClusterIndex])
			Partitioner.AddAdjacency(*Graph, Neighbor, Cost);
		Partitioner.AddLocalityLinks(*Graph, ClusterIndex);
	}
	Graph->AdjacencyOffset[LevelClusters.size()] = static_cast<int32_t>(Graph->Adjacency.size());
	if (!Partitioner.PartitionStrict(*Graph))
	{
		for (size_t Begin = 0; Begin < LevelClusters.size(); Begin += MaxGroupSize)
		{
			const size_t End = std::min(Begin + MaxGroupSize, LevelClusters.size());
			FClusterGroup& Group = Groups.emplace_back();
			for (size_t Node = Begin; Node < End; ++Node)
				Group.Children.push_back(LevelClusters[Partitioner.Indexes[Node]]);
		}
		return;
	}

	for (const FGraphPartitioner::FRange& Range : Partitioner.Ranges)
	{
		FClusterGroup& Group = Groups.emplace_back();
		for (int32_t Index = Range.Begin; Index < Range.End; ++Index)
			Group.Children.push_back(LevelClusters[Partitioner.Indexes[Index]]);
	}
}

void FClusterDAG::ReduceGroup(FClusterGroup& Group, uint32_t GroupIndex,
	std::vector<FClusterRef>& OutParents)
{
	if (Group.Children.empty())
		return;

	bool HasBounds = false;
	for (FClusterRef ChildRef : Group.Children)
	{
		const FCluster& Child = Clusters[ChildRef];
		if (!HasBounds)
		{
			Group.Bounds = Child.Bounds;
			Group.LODBounds = Child.LODBounds;
			HasBounds = true;
		}
		else
		{
			Group.Bounds.Merge(Child.Bounds);
			Group.LODBounds.Merge(Child.LODBounds);
		}
		Group.ParentLODError = std::max(Group.ParentLODError, Child.LODError);
	}

	Mesh Merged = MergeClusters(*this, Group);
	const uint32_t TargetTriangles = std::max<uint32_t>(1, Merged.TriangleNum() / 2);
	const float SimplifyError = SimplifyMesh(Merged, TargetTriangles);
	Group.ParentLODError = std::max(Group.ParentLODError, SimplifyError);

	std::vector<FCluster> ParentClusters;
	if (!BuildTriangleClusters(Merged, ParentClusters))
	{
		LOG_ERROR("[Nanite] Group {} could not partition its {} simplified triangles into parent clusters.",
			GroupIndex, Merged.TriangleNum());
		return;
	}

	const uint32_t BaseCluster = static_cast<uint32_t>(Clusters.size());
	for (FCluster& Parent : ParentClusters)
	{
		Parent.LODBounds = Group.LODBounds;
		Parent.LODError = Group.ParentLODError;
		Parent.GeneratingGroupIndex = GroupIndex;
		Parent.EdgeLength = std::abs(Parent.EdgeLength);
		OutParents.push_back(BaseCluster + static_cast<uint32_t>(OutParents.size()));
	}
	Clusters.insert(Clusters.end(), std::make_move_iterator(ParentClusters.begin()),
		std::make_move_iterator(ParentClusters.end()));
}

} // namespace Nanite
} // namespace GameEngine
