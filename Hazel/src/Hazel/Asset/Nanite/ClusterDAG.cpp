#include "hzpch.h"
#include "ClusterDAG.h"
#include "GraphPartitioner.h"
#include "Hazel/Asset/Mesh.h"
#include "Hazel/Utils/TriangleUtils.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <memory>
#include <set>
#include <unordered_map>
#include <utility>

namespace GameEngine {
namespace Nanite {

namespace {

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

bool BuildLeafClusters(const Mesh& InputMesh, std::vector<FCluster>& OutClusters)
{
	const uint32_t TriangleCount = InputMesh.TriangleNum();
	const FAdjacency Adjacency = BuildTriangleAdjacency(InputMesh);
	FGraphPartitioner Partitioner(TriangleCount, FCluster::ClusterSize - 4, FCluster::ClusterSize);
	Partitioner.SortTrianglesByMorton(InputMesh.position, InputMesh.index);

	auto Graph = std::unique_ptr<FGraphPartitioner::FGraphData>(Partitioner.NewGraph(TriangleCount * 3));
	constexpr int32_t SharedEdgeCost = 4 * 65;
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
	}
	Graph->AdjacencyOffset[TriangleCount] = static_cast<int32_t>(Graph->Adjacency.size());
	if (!Partitioner.PartitionStrict(*Graph))
		return false;

	for (const FGraphPartitioner::FRange& Range : Partitioner.Ranges)
	{
		OutClusters.emplace_back(InputMesh, Range.Begin, Range.End,
			Partitioner.Indexes, Partitioner.SortedTo, Adjacency);
	}
	return true;
}

struct FQuadric
{
	std::array<double, 10> Values{};

	void AddPlane(const glm::dvec4& Plane)
	{
		const double X = Plane.x;
		const double Y = Plane.y;
		const double Z = Plane.z;
		const double W = Plane.w;
		Values[0] += X * X;
		Values[1] += X * Y;
		Values[2] += X * Z;
		Values[3] += X * W;
		Values[4] += Y * Y;
		Values[5] += Y * Z;
		Values[6] += Y * W;
		Values[7] += Z * Z;
		Values[8] += Z * W;
		Values[9] += W * W;
	}

	FQuadric& operator+=(const FQuadric& Other)
	{
		for (size_t Index = 0; Index < Values.size(); ++Index)
			Values[Index] += Other.Values[Index];
		return *this;
	}

	double Evaluate(const glm::dvec3& Point) const
	{
		const double X = Point.x;
		const double Y = Point.y;
		const double Z = Point.z;
		return Values[0] * X * X + 2.0 * Values[1] * X * Y + 2.0 * Values[2] * X * Z +
			2.0 * Values[3] * X + Values[4] * Y * Y + 2.0 * Values[5] * Y * Z +
			2.0 * Values[6] * Y + Values[7] * Z * Z + 2.0 * Values[8] * Z + Values[9];
	}
};

float SimplifyMesh(Mesh& InputMesh, uint32_t TargetTriangleCount)
{
	float MaxError = 0.0f;
	while (InputMesh.TriangleNum() > TargetTriangleCount)
	{
		std::vector<FQuadric> Quadrics(InputMesh.position.size());
		std::set<std::pair<uint32_t, uint32_t>> Edges;
		for (size_t Triangle = 0; Triangle < InputMesh.index.size(); Triangle += 3)
		{
			const uint32_t AIndex = InputMesh.index[Triangle];
			const uint32_t BIndex = InputMesh.index[Triangle + 1];
			const uint32_t CIndex = InputMesh.index[Triangle + 2];
			const glm::dvec3 A(InputMesh.position[AIndex]);
			const glm::dvec3 B(InputMesh.position[BIndex]);
			const glm::dvec3 C(InputMesh.position[CIndex]);
			const glm::dvec3 Normal = glm::cross(B - A, C - A);
			const double NormalLength = glm::length(Normal);
			if (NormalLength > 1.0e-12)
			{
				const glm::dvec3 UnitNormal = Normal / NormalLength;
				const glm::dvec4 Plane(UnitNormal, -glm::dot(UnitNormal, A));
				Quadrics[AIndex].AddPlane(Plane);
				Quadrics[BIndex].AddPlane(Plane);
				Quadrics[CIndex].AddPlane(Plane);
			}
			const uint32_t Indices[] = { AIndex, BIndex, CIndex };
			for (int Edge = 0; Edge < 3; ++Edge)
			{
				uint32_t First = Indices[Edge];
				uint32_t Second = Indices[(Edge + 1) % 3];
				if (First > Second)
					std::swap(First, Second);
				if (First != Second)
					Edges.emplace(First, Second);
			}
		}

		if (Edges.empty())
			break;

		double BestCost = std::numeric_limits<double>::max();
		uint32_t Keep = 0;
		uint32_t Remove = 0;
		glm::vec3 BestPosition(0.0f);
		for (const auto& [First, Second] : Edges)
		{
			const glm::dvec3 Midpoint = 0.5 * (glm::dvec3(InputMesh.position[First]) + glm::dvec3(InputMesh.position[Second]));
			FQuadric Combined = Quadrics[First];
			Combined += Quadrics[Second];
			const double Cost = std::max(0.0, Combined.Evaluate(Midpoint));
			if (Cost < BestCost)
			{
				BestCost = Cost;
				Keep = First;
				Remove = Second;
				BestPosition = glm::vec3(Midpoint);
			}
		}

		InputMesh.position[Keep] = BestPosition;
		auto BlendAttribute = [Keep, Remove](auto& Attribute)
		{
			if (!Attribute.empty())
				Attribute[Keep] = 0.5f * (Attribute[Keep] + Attribute[Remove]);
		};
		BlendAttribute(InputMesh.normal);
		BlendAttribute(InputMesh.tangent);
		BlendAttribute(InputMesh.texCoord);
		BlendAttribute(InputMesh.color);
		BlendAttribute(InputMesh.boneWeight);
		if (!InputMesh.normal.empty() && glm::dot(InputMesh.normal[Keep], InputMesh.normal[Keep]) > 1.0e-12f)
			InputMesh.normal[Keep] = glm::normalize(InputMesh.normal[Keep]);
		if (!InputMesh.tangent.empty() && glm::dot(glm::vec3(InputMesh.tangent[Keep]), glm::vec3(InputMesh.tangent[Keep])) > 1.0e-12f)
			InputMesh.tangent[Keep] = glm::vec4(glm::normalize(glm::vec3(InputMesh.tangent[Keep])), InputMesh.tangent[Keep].w);
		for (uint32_t& Index : InputMesh.index)
		{
			if (Index == Remove)
				Index = Keep;
		}
		std::vector<uint32_t> CompactIndexes;
		CompactIndexes.reserve(InputMesh.index.size());
		for (size_t Triangle = 0; Triangle < InputMesh.index.size(); Triangle += 3)
		{
			const uint32_t A = InputMesh.index[Triangle];
			const uint32_t B = InputMesh.index[Triangle + 1];
			const uint32_t C = InputMesh.index[Triangle + 2];
			if (A != B && B != C && C != A)
				CompactIndexes.insert(CompactIndexes.end(), { A, B, C });
		}
		InputMesh.index = std::move(CompactIndexes);
		MaxError = std::max(MaxError, static_cast<float>(std::sqrt(BestCost)));
	}
	return MaxError;
}

Mesh MergeClusters(const FClusterDAG& DAG, const FClusterGroup& Group)
{
	Mesh Merged;
	for (FClusterRef ChildRef : Group.Children)
	{
		const FCluster& Child = DAG.Clusters[ChildRef];
		const uint32_t BaseVertex = static_cast<uint32_t>(Merged.position.size());
		Merged.position.insert(Merged.position.end(), Child.Positions.begin(), Child.Positions.end());
		Merged.normal.insert(Merged.normal.end(), Child.Normals.begin(), Child.Normals.end());
		Merged.tangent.insert(Merged.tangent.end(), Child.Tangents.begin(), Child.Tangents.end());
		Merged.texCoord.insert(Merged.texCoord.end(), Child.TexCoords.begin(), Child.TexCoords.end());
		Merged.color.insert(Merged.color.end(), Child.Colors.begin(), Child.Colors.end());
		Merged.boneIndex.insert(Merged.boneIndex.end(), Child.BoneIndices.begin(), Child.BoneIndices.end());
		Merged.boneWeight.insert(Merged.boneWeight.end(), Child.BoneWeights.begin(), Child.BoneWeights.end());
		for (uint32_t Index : Child.Indexes)
			Merged.index.push_back(BaseVertex + Index);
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
	const uint32_t TriangleCount = InputMesh.TriangleNum();
	const FAdjacency Adjacency = BuildTriangleAdjacency(InputMesh);
	FDisjointSet DisjointSet = BuildTriangleComponents(Adjacency, TriangleCount);

	FGraphPartitioner Partitioner(TriangleCount, FCluster::ClusterSize - 4, FCluster::ClusterSize);
	Partitioner.SortTrianglesByMorton(InputMesh.position, InputMesh.index);   // TODO: BuildLocalityLinks(非同一联通分量，但是距离很近的三角形，也标上连线，但权重较低)

	// 三角形的图的构建
	std::unique_ptr<FGraphPartitioner::FGraphData> Graph(Partitioner.NewGraph(TriangleCount * 3));

	{
		constexpr int32_t SharedEdgeCost = 4 * 65;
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
		}
		Graph->AdjacencyOffset[TriangleCount] = static_cast<int32_t>(Graph->Adjacency.size());
	}

	// 分簇
	if (!Partitioner.PartitionStrict(*Graph))
		return false;

	// 组装簇
	const uint32_t BaseCluster = static_cast<uint32_t>(Clusters.size());
	std::vector<FCluster> NewClusters;
	std::vector<uint32_t> MeshClusters;
	NewClusters.reserve(Partitioner.Ranges.size());
	MeshClusters.reserve(Partitioner.Ranges.size());

	float MeshSurfaceArea = 0.0f;
	for (const FGraphPartitioner::FRange& Range : Partitioner.Ranges)
	{
		const uint32_t ClusterIndex = BaseCluster + static_cast<uint32_t>(NewClusters.size());
		FCluster& Cluster = NewClusters.emplace_back(InputMesh, Range.Begin, Range.End,
			Partitioner.Indexes, Partitioner.SortedTo, Adjacency);
		Cluster.EdgeLength *= -1.0f; // Leaf cluster.
		MeshSurfaceArea += Cluster.SurfaceArea;
		MeshClusters.push_back(ClusterIndex);
	}

	MeshInput.reserve(MeshInput.size() + 1);
	Clusters.insert(Clusters.end(), std::make_move_iterator(NewClusters.begin()),
		std::make_move_iterator(NewClusters.end()));
	MeshInput.push_back(std::move(MeshClusters));
	SurfaceArea += MeshSurfaceArea;
	return true;
}

void FClusterDAG::ReduceMesh(uint32_t MeshIndex)
{
	std::vector<FClusterRef> LevelClusters = MeshInput[MeshIndex];
	uint32_t LODLevel = 0;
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
			MeshIndex,
			LODLevel,
			Groups.size() - GroupOffset,
			NextLevel.size());
		++LODLevel;

		if (NextLevel.empty() || NextLevel.size() >= LevelClusters.size())
			break;
		LevelClusters = std::move(NextLevel);
	}
	MeshInput[MeshIndex] = std::move(LevelClusters);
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
	auto Graph = std::unique_ptr<FGraphPartitioner::FGraphData>(
		Partitioner.NewGraph(static_cast<uint32_t>(LevelClusters.size() * 4)));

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
				PairCosts[EdgeKey] += 260;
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

	for (uint32_t ClusterIndex = 0; ClusterIndex < ClusterAdjacency.size(); ++ClusterIndex)
	{
		Graph->AdjacencyOffset[ClusterIndex] = static_cast<int32_t>(Graph->Adjacency.size());
		for (const auto& [Neighbor, Cost] : ClusterAdjacency[ClusterIndex])
			Partitioner.AddAdjacency(*Graph, Neighbor, Cost);
	}
	Graph->AdjacencyOffset[LevelClusters.size()] = static_cast<int32_t>(Graph->Adjacency.size());
	if (!Partitioner.PartitionStrict(*Graph))
	{
		for (size_t Begin = 0; Begin < LevelClusters.size(); Begin += MaxGroupSize)
		{
			const size_t End = std::min(Begin + MaxGroupSize, LevelClusters.size());
			FClusterGroup& Group = Groups.emplace_back();
			Group.Children.assign(LevelClusters.begin() + Begin, LevelClusters.begin() + End);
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
	if (!BuildLeafClusters(Merged, ParentClusters))
		return;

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
