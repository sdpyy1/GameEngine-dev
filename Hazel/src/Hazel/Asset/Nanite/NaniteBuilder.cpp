#include "hzpch.h"
#include "NaniteBuilder.h"
#include "ClusterDAG.h"

namespace GameEngine {
namespace Nanite {

bool NaniteBuilder::BuildNanite(const Mesh& InputMesh, FClusterDAG* OutDAG)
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

	if (OutDAG)
		*OutDAG = std::move(ClusterDAG);
	return true;
}

} // namespace Nanite
} // namespace GameEngine
