#include "hzpch.h"
#include "NaniteBuilder.h"
#include "ClusterDAG.h"

namespace GameEngine {
namespace Nanite {

bool NaniteBuilder::BuildNanite(const Mesh& InputMesh)
{
	FClusterDAG ClusterDAG;
	return ClusterDAG.AddMesh(InputMesh);
}

} // namespace Nanite
} // namespace GameEngine
