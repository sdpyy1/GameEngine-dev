#pragma once

#include "Cluster.h"

#include <vector>

namespace GameEngine {

class Mesh;

namespace Nanite {

class FClusterDAG
{
public:
	bool AddMesh(const Mesh& InputMesh);

	std::vector<FCluster> Clusters;
	// Each input mesh stores its cluster indexes into Clusters.
	std::vector<std::vector<uint32_t>> MeshInput;
	float SurfaceArea = 0.0f;
};

} // namespace Nanite
} // namespace GameEngine
