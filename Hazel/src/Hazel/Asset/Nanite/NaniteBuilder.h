#pragma once

#include "Hazel/Asset/Mesh.h"

#include <filesystem>

namespace GameEngine {
namespace Nanite {

class FClusterDAG;

class NaniteBuilder
{
public:
	static bool BuildNanite(const Mesh& InputMesh, FClusterDAG* OutDAG = nullptr,
		const std::filesystem::path& PageFilePath = {});
};

} // namespace Nanite
} // namespace GameEngine
