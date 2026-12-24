#pragma once

#include "NaniteTypes.h"
#include "Hazel/Asset/Mesh.h"

namespace GameEngine {
namespace Nanite {

class NaniteBuilder
{
public:
	static bool BuildNanite(const Mesh& InputMesh,
		NaniteMeshData& Output,
		NaniteBuildReport* Report = nullptr);

	static bool ClusterTriangles(const Mesh& InputMesh,
		NaniteMeshData& Output,
		NaniteBuildReport* Report = nullptr);
};

} // namespace Nanite
} // namespace GameEngine
