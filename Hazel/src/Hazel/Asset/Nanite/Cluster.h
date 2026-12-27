#pragma once

#include "Hazel/Math/collision.h"

#include <cstdint>
#include <vector>

namespace GameEngine {

class Mesh;

namespace Nanite {

struct FAdjacency;

class FCluster
{
public:
	inline static const uint32_t ClusterSize = 128;

	FCluster(const Mesh& InputMesh, uint32_t Begin, uint32_t End,
		const std::vector<uint32_t>& SortedIndexes, const std::vector<uint32_t>& SortedTo,
		const FAdjacency& Adjacency);

	std::vector<glm::vec3> Positions;
	std::vector<glm::vec3> Normals;
	std::vector<glm::vec4> Tangents;
	std::vector<glm::vec2> TexCoords;
	std::vector<glm::vec3> Colors;
	std::vector<glm::ivec4> BoneIndices;
	std::vector<glm::vec4> BoneWeights;
	std::vector<uint32_t> Indexes;
	// One count per directed edge, in the same order as Indexes.
	std::vector<uint8_t> ExternalEdges;
	uint32_t NumExternalEdges = 0;
	AxisAlignedBox Bounds;
	float EdgeLength = 0.0f;
	float SurfaceArea = 0.0f;
	AxisAlignedBox LODBounds;
	float LODError = 0.0f;
	bool FlatShaded = false;
	uint32_t MipLevel = 0;
	uint32_t GroupIndex = ~0u;
	uint32_t GeneratingGroupIndex = ~0u;
	uint32_t PageIndex = ~0u;
};

} // namespace Nanite
} // namespace GameEngine
