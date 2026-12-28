#include "hzpch.h"
#include "NaniteBuilder.h"
#include "ClusterDAG.h"

namespace GameEngine {
namespace Nanite {

bool NaniteBuilder::BuildNanite(const Mesh& InputMesh, const std::filesystem::path& PageFilePath)
{
	FClusterDAG ClusterDAG;

	// 原始Mesh分簇
	if (!ClusterDAG.AddMesh(InputMesh))
		return false;

	// 分Group、减面、分簇， 构建完整DAG
	ClusterDAG.ReduceMesh();

	// Page分配
	if (!ClusterDAG.AssignClustersToPages())
		return false;

	// 构建运行时层级
	ClusterDAG.BuildHierarchies();

	// Page组装，写入磁盘
	return ClusterDAG.Encode(PageFilePath);
}

} // namespace Nanite
} // namespace GameEngine
