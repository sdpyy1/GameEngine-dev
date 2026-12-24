#include "hzpch.h"
#include "NaniteBuilder.h"
#include "Hazel/Utils/TriangleUtils.h"

#include <algorithm>
#include <unordered_set>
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

std::vector<uint32_t> BuildTriangleComponents(
	const FAdjacency& Adjacency,
	uint32_t TriangleCount,
	uint32_t& OutComponentCount)
{
	FDisjointSet DisjointSet(TriangleCount);
	for (uint32_t EdgeIndex = 0; EdgeIndex < Adjacency.Direct.size(); ++EdgeIndex)
	{
		Adjacency.ForAll(
			EdgeIndex,
			[&DisjointSet](uint32_t EdgeIndex0, uint32_t EdgeIndex1)
			{
				if (EdgeIndex0 > EdgeIndex1)
					DisjointSet.UnionSequential(EdgeIndex0 / 3, EdgeIndex1 / 3);
			});
	}

	std::vector<uint32_t> ComponentIds(TriangleCount);
	std::unordered_set<uint32_t> ComponentRoots;
	ComponentRoots.reserve(TriangleCount);
	for (uint32_t TriangleIndex = 0; TriangleIndex < TriangleCount; ++TriangleIndex)
	{
		const uint32_t Root = DisjointSet.Find(TriangleIndex);
		ComponentIds[TriangleIndex] = Root;
		ComponentRoots.insert(Root);
	}

	OutComponentCount = static_cast<uint32_t>(ComponentRoots.size());
	return ComponentIds;
}

} // namespace

bool NaniteBuilder::BuildNanite(const Mesh& InputMesh,
	NaniteMeshData& Output,
	NaniteBuildReport* Report)
{
	return ClusterTriangles(InputMesh, Output, Report);
}

bool NaniteBuilder::ClusterTriangles(const Mesh& InputMesh,
	NaniteMeshData& Output,
	NaniteBuildReport* Report)
{
	Output.Reset();

	const uint32_t IndexCount = static_cast<uint32_t>(InputMesh.index.size());
	const uint32_t TriangleCount = IndexCount / 3;
	const uint32_t VertexCount = static_cast<uint32_t>(InputMesh.position.size());

	if (Report)
	{
		*Report = {};
		Report->InputVertexCount = VertexCount;
		Report->InputTriangleCount = TriangleCount;
	}

	const FAdjacency Adjacency = BuildTriangleAdjacency(InputMesh);

	Output.TriangleEdgeAdjacency.resize(IndexCount);
	for (uint32_t EdgeIndex = 0; EdgeIndex < IndexCount; ++EdgeIndex)
	{
		Adjacency.ForAll(
			EdgeIndex,
			[&Output, EdgeIndex](uint32_t, uint32_t OtherEdgeIndex)
			{
				Output.TriangleEdgeAdjacency[EdgeIndex].push_back(OtherEdgeIndex);
			});

		std::sort(Output.TriangleEdgeAdjacency[EdgeIndex].begin(), Output.TriangleEdgeAdjacency[EdgeIndex].end());
		Output.TriangleEdgeAdjacency[EdgeIndex].erase(
			std::unique(Output.TriangleEdgeAdjacency[EdgeIndex].begin(), Output.TriangleEdgeAdjacency[EdgeIndex].end()),
			Output.TriangleEdgeAdjacency[EdgeIndex].end());
	}

	uint32_t ConnectedComponentCount = 0;
	Output.TriangleComponentIds = BuildTriangleComponents(
		Adjacency,
		TriangleCount,
		ConnectedComponentCount);

	if (Report)
	{
		Report->bSuccess = true;
		Report->ConnectedComponentCount = ConnectedComponentCount;
	}

	LOG_INFO("[Nanite] Triangle adjacency built: {} triangles, {} connected components.",
		TriangleCount,
		ConnectedComponentCount);
	return true;
}

} // namespace Nanite
} // namespace GameEngine
