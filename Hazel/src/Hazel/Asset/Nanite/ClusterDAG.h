#pragma once

#include "Cluster.h"

#include <vector>

namespace GameEngine {

class Mesh;

namespace Nanite {

using FClusterRef = uint32_t;

struct FClusterGroup
{
	static constexpr uint32_t GroupSize = 32;
	uint32_t MipLevel = 0;
	bool Terminal = false;

	// 构成Group的Cluster集合
	std::vector<FClusterRef> Children;
	AxisAlignedBox Bounds;
	AxisAlignedBox LODBounds;
	float ParentLODError = 0.0f;
};

class FClusterDAG
{
public:
	// Mesh分簇
	bool AddMesh(const Mesh& InputMesh);

	// ClusterLOD生成
	void ReduceMesh(uint32_t MeshIndex);
	bool BuildMeshForLOD(uint32_t MeshIndex, uint32_t LODLevel, Mesh& OutMesh,
		std::vector<FClusterRef>* TriangleClusters = nullptr) const;


	std::vector<FCluster> Clusters;
	std::vector<FClusterGroup> Groups;

	// 一个DAG是支持多个Mesh输入的，用MeshInput表示每个Mesh占了哪些Cluster
	std::vector<std::vector<FClusterRef>> MeshInput;
	std::vector<std::vector<std::vector<FClusterRef>>> LODLevels;
	float SurfaceArea = 0.0f;

private:
	void GroupTriangleClusters(const std::vector<FClusterRef>& LevelClusters);
	bool ReduceGroup(uint32_t GroupIndex, std::vector<FClusterRef>& OutParents);
};

} // namespace Nanite
} // namespace GameEngine
