#include "hzpch.h"
#include "NaniteBuilder.h"
#include "ClusterDAG.h"

namespace GameEngine {
namespace Nanite {

bool NaniteBuilder::BuildNanite(const Mesh& InputMesh, FClusterDAG* OutDAG,
	const std::filesystem::path& PageFilePath)
{
	FClusterDAG ClusterDAG;

	// 原始Mesh分簇
	if (!ClusterDAG.AddMesh(InputMesh))
		return false;

	// 分Group、减面、分簇， 构建完整DAG
	ClusterDAG.ReduceMesh(0);

	// Page分配
	if (!ClusterDAG.AssignClustersToPages())
		return false;

	// 构建运行时层级
	ClusterDAG.BuildHierarchies();

	// Page组装，写入磁盘
	if (!PageFilePath.empty() && !ClusterDAG.WritePages(PageFilePath))
		return false;

	if (OutDAG)
		*OutDAG = std::move(ClusterDAG);
	return true;
}

} // namespace Nanite
} // namespace GameEngine
