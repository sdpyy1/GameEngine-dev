#pragma once

#include "Hazel/Math/collision.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

namespace GameEngine { class Mesh; }

namespace GameEngine::Nanite
{
struct FPageRangeKey
{
	uint32_t StartIndex = ~0u;
	uint32_t NumPages = 0;
	bool HasStreamingPages = false;

	bool IsEmpty() const { return NumPages == 0; }
};

struct FPageStreamingState
{
	static constexpr uint32_t MaxClusters = 128;

	uint64_t BulkOffset = 0;
	uint32_t BulkSize = 0;
	uint32_t NumClusters = 0;
	uint32_t DependenciesStart = 0;
	uint32_t DependenciesNum = 0;
};

struct FHierarchyNode
{
	AxisAlignedBox Bounds;
	std::array<uint32_t, 4> Children{};
	uint32_t NumChildren = 0;
	uint32_t MipLevel = ~0u;

	// A leaf addresses a contiguous part of a group within one page.
	uint32_t GroupIndex = ~0u;
	uint32_t PageIndex = ~0u;
	uint32_t PageClusterOffset = 0;
	uint32_t NumClusters = 0;
	float MinLODError = 0.0f;
	float ParentLODError = 0.0f;

	bool IsLeaf() const { return NumChildren == 0; }
};

struct FPageClusterData
{
	static constexpr uint32_t MaxTriangles = 128;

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
	AxisAlignedBox Bounds;
	AxisAlignedBox LODBounds;
	float LODError = 0.0f;
	float EdgeLength = 0.0f;
	uint32_t GeneratingGroupIndex = ~0u;
};

using FPageData = std::vector<FPageClusterData>;

struct FLODPreview
{
	std::shared_ptr<Mesh> Geometry;
	std::vector<uint32_t> TriangleClusters;
};

class NaniteRuntime
{
public:
	bool Load(const std::filesystem::path& Path);
	bool LoadPage(uint32_t PageIndex, FPageData& OutPage) const;
	// Page references are valid only during Visit. Read failures propagate to the caller.
	void ForEachPageData(const std::function<void(uint32_t, const FPageData&)>& Visit) const;
	uint64_t GetArchiveID() const { return ArchiveID; }
	FLODPreview BuildMeshForLOD(uint32_t LODLevel) const;

	std::vector<FHierarchyNode> HierarchyNodes;
	std::vector<uint32_t> HierarchyRootIndices;
	uint32_t HierarchyRootIndex = ~0u;
	std::vector<FPageRangeKey> PageRangeLookup; // Indexed by GroupIndex.
	std::vector<FPageStreamingState> PageStreamingStates;
	std::vector<uint32_t> PageDependencies;
	uint32_t NumClusters = 0;
	uint32_t NumRootPages = 0;
	std::vector<FPageData> RootPages;

	// Assigned at load or registration time. Never written to the archive.
	std::filesystem::path AssetPath;
	uint32_t RuntimeResourceID = ~0u;
	uint32_t HierarchyOffset = ~0u;
	uint32_t RootPageIndex = ~0u;

private:
	friend class FClusterDAG;
	bool Save(const std::filesystem::path& Path, const std::function<FPageData(uint32_t)>& BuildPage);
	uint64_t ArchiveID = 0;
};
}
