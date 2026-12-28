#pragma once

#include "Cluster.h"
#include "NaniteRuntime.h"

#include <filesystem>
#include <vector>

namespace GameEngine {

class Mesh;

namespace Nanite {

using FClusterRef = uint32_t;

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
	static constexpr uint32_t MaxClusters = FPageStreamingState::MaxClusters;

	uint32_t PartsStartIndex = 0;
	uint32_t PartsNum = 0;
	uint32_t NumClusters = 0;
	uint32_t EstimatedGPUBytes = 0;
	bool IsRootPage = false;
};

struct FHierarchyBuildNode
{
	uint32_t GroupPartIndex = ~0u;
	uint32_t MipLevel = ~0u;
	AxisAlignedBox Bounds;
	std::vector<uint32_t> Children;

	bool IsLeaf() const { return GroupPartIndex != ~0u; }
	bool Encode(FHierarchyNode& Node, const std::vector<FClusterGroupPart>& Parts) const;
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
	void ReduceMesh();
	// 为分页阶段按空间顺序排列每个 Group 内的 Cluster。
	void SortGroupClusters();
	// 返回分页阶段使用的 Group 排列
	std::vector<uint32_t> CalculateClusterGroupPermutation() const;
	// 根据 Group 顺序生成 Page 和 GroupPart 的分页布局。
	bool AssignClustersToPages(uint32_t MaxRootPages = 1);
	// 构建运行时层级的数组树。
	void BuildHierarchies();
	// 将已经分好页的 Cluster 按简单二进制格式写入文件。
	bool Encode(const std::filesystem::path& OutputPath) const;

	// 构建时存储数据
	std::vector<FCluster> Clusters;
	std::vector<FClusterGroup> Groups;

	// 旧版多 Mesh 设计（已移除）
	// 一个DAG是支持多个Mesh输入的，用MeshInput表示每个Mesh占了哪些Cluster
	// 现在每个 DAG 对应一个 Mesh，按 LOD 直接索引簇列表。
	// 固定 LOD 预览已移到 NaniteRuntime，构建时无需再保存每层的簇列表。
	
	// 流式分页管理
	std::vector<FPage> Pages;
	std::vector<FClusterGroupPart> GroupParts;
	std::vector<FHierarchyBuildNode> HierarchyNodes;
	std::vector<uint32_t> HierarchyRootIndices;
	uint32_t HierarchyRootIndex = ~0u;
	
	// 表面积
	float SurfaceArea = 0.0f;

private:
	uint32_t BuildHierarchyTopDown(std::vector<uint32_t> NodeIndices);
	void GroupTriangleClusters(const std::vector<FClusterRef>& LevelClusters);
	bool ReduceGroup(uint32_t GroupIndex, std::vector<FClusterRef>& OutParents);
};

} // namespace Nanite
} // namespace GameEngine
