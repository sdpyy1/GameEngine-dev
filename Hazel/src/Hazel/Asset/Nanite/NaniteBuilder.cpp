#include "hzpch.h"
#include "NaniteBuilder.h"
#include "ClusterDAG.h"

namespace GameEngine {
namespace Nanite {

bool NaniteBuilder::BuildNanite(const Mesh& InputMesh, FClusterDAG* OutDAG)
{
	FClusterDAG ClusterDAG;
	if (!ClusterDAG.AddMesh(InputMesh))
		return false;

	ClusterDAG.ReduceMesh(0);
	if (OutDAG)
		*OutDAG = std::move(ClusterDAG);
	return true;
}

} // namespace Nanite
} // namespace GameEngine
