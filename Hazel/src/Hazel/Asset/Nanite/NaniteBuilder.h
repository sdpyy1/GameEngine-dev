#pragma once

#include "Hazel/Asset/Mesh.h"

#include <filesystem>

namespace GameEngine {
namespace Nanite {

class NaniteBuilder
{
public:
	static bool BuildNanite(const Mesh& InputMesh, const std::filesystem::path& PageFilePath);
};

} // namespace Nanite
} // namespace GameEngine
