#pragma once

#include "Hazel/Asset/Mesh.h"

namespace GameEngine {
namespace Nanite {

class FClusterDAG;

class NaniteBuilder
{
public:
	static bool BuildNanite(const Mesh& InputMesh, FClusterDAG* OutDAG = nullptr);
};

} // namespace Nanite
} // namespace GameEngine
