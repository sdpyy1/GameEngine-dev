#include "hzpch.h"
#include "Cluster.h"
#include "Hazel/Asset/Mesh.h"
#include "Hazel/Utils/TriangleUtils.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace GameEngine {
namespace Nanite {

FCluster::FCluster(const Mesh& InputMesh, uint32_t Begin, uint32_t End,
	const std::vector<uint32_t>& SortedIndexes, const std::vector<uint32_t>& SortedTo,
	const FAdjacency& Adjacency)
{
	const uint32_t NumTriangles = End - Begin;
	Indexes.reserve(NumTriangles * 3);
	ExternalEdges.reserve(NumTriangles * 3);

	std::unordered_map<uint32_t, uint32_t> OldToNewIndex;
	OldToNewIndex.reserve(NumTriangles);
	std::vector<uint32_t> SourceVertices;
	SourceVertices.reserve(NumTriangles);

	float MaxEdgeLengthSquared = 0.0f;
	for (uint32_t NodeIndex = Begin; NodeIndex < End; ++NodeIndex)
	{
		const uint32_t FirstEdge = SortedIndexes[NodeIndex] * 3;
		for (uint32_t Corner = 0; Corner < 3; ++Corner)
		{
			const uint32_t EdgeIndex = FirstEdge + Corner;
			const uint32_t OldIndex = InputMesh.index[EdgeIndex];
			const auto [Vertex, Inserted] = OldToNewIndex.try_emplace(OldIndex,
				static_cast<uint32_t>(SourceVertices.size()));
			if (Inserted)
				SourceVertices.push_back(OldIndex);
			Indexes.push_back(Vertex->second);

			uint32_t ExternalCount = 0;
			Adjacency.ForAll(EdgeIndex, [&](uint32_t, uint32_t AdjacentEdgeIndex)
			{
				const uint32_t AdjacentNode = SortedTo[AdjacentEdgeIndex / 3];
				if (AdjacentNode < Begin || AdjacentNode >= End)
					++ExternalCount;
			});
			ExternalEdges.push_back(static_cast<uint8_t>(
				std::min<uint32_t>(ExternalCount, std::numeric_limits<uint8_t>::max())));
			NumExternalEdges += ExternalCount != 0;
		}

		const glm::vec3& A = InputMesh.position[InputMesh.index[FirstEdge]];
		const glm::vec3& B = InputMesh.position[InputMesh.index[FirstEdge + 1]];
		const glm::vec3& C = InputMesh.position[InputMesh.index[FirstEdge + 2]];
		const glm::vec3 AB = B - A;
		const glm::vec3 AC = C - A;
		const glm::vec3 BC = C - B;
		SurfaceArea += 0.5f * glm::length(glm::cross(AB, AC));
		MaxEdgeLengthSquared = std::max({ MaxEdgeLengthSquared,
			glm::dot(AB, AB), glm::dot(AC, AC), glm::dot(BC, BC) });
	}

	auto CopyAttribute = [&SourceVertices](auto& Dest, const auto& Source)
	{
		if (Source.empty())
			return;

		Dest.reserve(SourceVertices.size());
		for (uint32_t OldIndex : SourceVertices)
			Dest.push_back(Source[OldIndex]);
	};
	CopyAttribute(Positions, InputMesh.position);
	CopyAttribute(Normals, InputMesh.normal);
	CopyAttribute(Tangents, InputMesh.tangent);
	CopyAttribute(TexCoords, InputMesh.texCoord);
	CopyAttribute(Colors, InputMesh.color);
	CopyAttribute(BoneIndices, InputMesh.boneIndex);
	CopyAttribute(BoneWeights, InputMesh.boneWeight);

	if (!Positions.empty())
	{
		Bounds = AxisAlignedBox(Positions.front(), glm::vec3(0.0f));
		for (const glm::vec3& Position : Positions)
			Bounds.Merge(Position);
		LODBounds = Bounds;
	}
	EdgeLength = std::sqrt(MaxEdgeLengthSquared);
}

} // namespace Nanite
} // namespace GameEngine
