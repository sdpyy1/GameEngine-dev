#pragma once

#include "Hazel/Asset/Mesh.h"

namespace GameEngine {
namespace Nanite {

class NaniteBuilder
{
public:
	static bool BuildNanite(const Mesh& InputMesh);
};

} // namespace Nanite
} // namespace GameEngine
