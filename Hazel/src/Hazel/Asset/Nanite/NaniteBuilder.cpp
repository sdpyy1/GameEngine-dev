#include "hzpch.h"
#include "NaniteBuilder.h"
#include "GraphPartitioner.h"
#include "Hazel/Utils/TriangleUtils.h"

#include <algorithm>
#include <memory>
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

} // namespace

bool NaniteBuilder::BuildNanite(const Mesh& InputMesh)
{
	return ClusterTriangles(InputMesh);
}

bool NaniteBuilder::ClusterTriangles(const Mesh& InputMesh)
{
	const uint32_t TriangleCount = InputMesh.TriangleNum();
	const FAdjacency Adjacency = BuildTriangleAdjacency(InputMesh);
	FDisjointSet DisjointSet = BuildTriangleComponents(Adjacency, TriangleCount);

	constexpr int32_t MaxClusterSize = 128;
	FGraphPartitioner Partitioner(TriangleCount, MaxClusterSize - 4, MaxClusterSize);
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
	
	// Mesh分区
	Partitioner.PartitionStrict(*Graph);
	
	
	
	
	return true;
}

} // namespace Nanite
} // namespace GameEngine
