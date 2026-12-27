#pragma once

#include "Cluster.h"

#include <vector>

namespace GameEngine {

class Mesh;

namespace Nanite {

using FClusterRef = uint32_t;

struct FPageRangeKey
{
	uint32_t StartIndex = ~0u;
	uint32_t NumPages = 0;
	bool HasStreamingPages = false;

	bool IsEmpty() const { return NumPages == 0; }
};

struct FClusterGroupPart
{
	std::vector<FClusterRef> Clusters;
	AxisAlignedBox Bounds;
	float MinLODError = 0.0f;
	uint32_t PageIndex = ~0u;
	uint32_t GroupIndex = ~0u;
	uint32_t PageClusterOffset = ~0u;
};

struct FPage
{
	static constexpr uint32_t RootPageSizeBytes = 32u * 1024u;
	static constexpr uint32_t StreamingPageSizeBytes = 128u * 1024u;
	static constexpr uint32_t MaxClusters = 128;

	uint32_t PartsStartIndex = 0;
	uint32_t PartsNum = 0;
	uint32_t NumClusters = 0;
	uint32_t EstimatedGPUBytes = 0;
};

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
	FPageRangeKey PageRangeKey;
};

class FClusterDAG
{
public:
	// Mesh分簇
	bool AddMesh(const Mesh& InputMesh);

	// ClusterLOD生成
	void ReduceMesh(uint32_t MeshIndex);
	// 为分页阶段按空间顺序排列每个 Group 内的 Cluster。
	void SortGroupClusters();
	// 返回分页阶段使用的 Group 排列，不改变 Groups 的存储顺序。
	std::vector<uint32_t> CalculateClusterGroupPermutation() const;
	// 根据 Group 顺序生成 Page 和 GroupPart 的分页布局。
	bool AssignClustersToPages(uint32_t MaxRootPages = 1);
	bool BuildMeshForLOD(uint32_t MeshIndex, uint32_t LODLevel, Mesh& OutMesh,
		std::vector<FClusterRef>* TriangleClusters = nullptr) const;

	
	std::vector<FCluster> Clusters;
	std::vector<FClusterGroup> Groups;

	// 一个DAG是支持多个Mesh输入的，用MeshInput表示每个Mesh占了哪些Cluster
	std::vector<std::vector<FClusterRef>> MeshInput;
	std::vector<std::vector<std::vector<FClusterRef>>> LODLevels;
	
	// 流式分页管理
	std::vector<FPage> Pages;
	std::vector<FClusterGroupPart> GroupParts;
	std::vector<FPageRangeKey> PageRangeLookup;
	
	// 表面积
	float SurfaceArea = 0.0f;

private:
	void GroupTriangleClusters(const std::vector<FClusterRef>& LevelClusters);
	bool ReduceGroup(uint32_t GroupIndex, std::vector<FClusterRef>& OutParents);
};

} // namespace Nanite
} // namespace GameEngine
