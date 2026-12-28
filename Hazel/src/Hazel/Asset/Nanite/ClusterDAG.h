#pragma once

#include "Cluster.h"

#include <filesystem>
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

	BeginSerailize
		SerailizeEntry(StartIndex)
		SerailizeEntry(NumPages)
		SerailizeEntry(HasStreamingPages)
	EndSerailize
};

struct FClusterGroupPart
{
	std::vector<FClusterRef> Clusters;
	AxisAlignedBox Bounds;
	float MinLODError = 0.0f;
	uint32_t PageIndex = ~0u;
	uint32_t GroupIndex = ~0u;
	uint32_t PageClusterOffset = ~0u;

	BeginSerailize
		SerailizeEntry(Clusters)
		SerailizeEntry(Bounds)
		SerailizeEntry(MinLODError)
		SerailizeEntry(PageIndex)
		SerailizeEntry(GroupIndex)
		SerailizeEntry(PageClusterOffset)
	EndSerailize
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
	bool IsRootPage = false;

	BeginSerailize
		SerailizeEntry(PartsStartIndex)
		SerailizeEntry(PartsNum)
		SerailizeEntry(NumClusters)
		SerailizeEntry(EstimatedGPUBytes)
		SerailizeEntry(IsRootPage)
	EndSerailize
};

struct FHierarchyBuildNode
{
	uint32_t GroupPartIndex = ~0u;
	uint32_t MipLevel = ~0u;
	AxisAlignedBox Bounds;
	std::vector<uint32_t> Children;

	bool IsLeaf() const { return GroupPartIndex != ~0u; }

	BeginSerailize
		SerailizeEntry(GroupPartIndex)
		SerailizeEntry(MipLevel)
		SerailizeEntry(Bounds)
		SerailizeEntry(Children)
	EndSerailize
};

struct FPageClusterData
{
	uint32_t ClusterIndex = ~0u;
	std::vector<glm::vec3> Positions;
	std::vector<glm::vec3> Normals;
	std::vector<glm::vec4> Tangents;
	std::vector<glm::vec2> TexCoords;
	std::vector<glm::vec3> Colors;
	std::vector<glm::ivec4> BoneIndices;
	std::vector<glm::vec4> BoneWeights;
	std::vector<uint32_t> Indexes;
	std::vector<uint8_t> ExternalEdges;

	BeginSerailize
		SerailizeEntry(ClusterIndex)
		SerailizeEntry(Positions)
		SerailizeEntry(Normals)
		SerailizeEntry(Tangents)
		SerailizeEntry(TexCoords)
		SerailizeEntry(Colors)
		SerailizeEntry(BoneIndices)
		SerailizeEntry(BoneWeights)
		SerailizeEntry(Indexes)
		SerailizeEntry(ExternalEdges)
	EndSerailize
};

struct FPageArchiveMetadata
{
	uint32_t Version = 1;
	std::vector<FPage> Pages;
	std::vector<FClusterGroupPart> GroupParts;
	std::vector<FHierarchyBuildNode> HierarchyNodes;
	std::vector<uint32_t> HierarchyRootIndices;
	uint32_t HierarchyRootIndex = ~0u;

	BeginSerailize
		SerailizeEntry(Version)
		SerailizeEntry(Pages)
		SerailizeEntry(GroupParts)
		SerailizeEntry(HierarchyNodes)
		SerailizeEntry(HierarchyRootIndices)
		SerailizeEntry(HierarchyRootIndex)
	EndSerailize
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

// TODO: 这个类其实只应该是负责Build过程，应该另外有一个类，专门负责runtime的Nanite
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
	// 构建运行时层级的数组树。
	void BuildHierarchies();
	// 将已经分好页的 Cluster 按简单二进制格式写入文件。
	bool WritePages(const std::filesystem::path& OutputPath, uint32_t MaxRootPages = 1) const;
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

namespace GameEngine::Nanite {

bool LoadPageArchiveMetadata(const std::filesystem::path& MetadataPath,
	FPageArchiveMetadata& OutMetadata);
bool LoadPageArchivePage(const std::filesystem::path& MetadataPath,
	const FPageArchiveMetadata& Metadata, uint32_t PageIndex,
	std::vector<FPageClusterData>& OutClusters);
bool LoadRootPages(const std::filesystem::path& MetadataPath,
	FPageArchiveMetadata& OutMetadata,
	std::vector<std::vector<FPageClusterData>>& OutRootPages);

} // namespace GameEngine::Nanite
