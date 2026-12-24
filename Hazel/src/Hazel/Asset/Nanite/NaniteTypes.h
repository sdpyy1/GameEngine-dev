#pragma once

#include "Hazel/Utils/Serializable.h"

#include <cstdint>
#include <string>
#include <vector>

namespace GameEngine {
namespace Nanite {

struct NaniteMeshData
{
	// One adjacency list per directed edge in the input index buffer.
	std::vector<std::vector<uint32_t>> TriangleEdgeAdjacency;
	// One connected-component root per input triangle.
	std::vector<uint32_t> TriangleComponentIds;

	void Reset()
	{
		TriangleEdgeAdjacency.clear();
		TriangleComponentIds.clear();
	}

private:
	BeginSerailize
		SerailizeEntry(TriangleEdgeAdjacency)
		SerailizeEntry(TriangleComponentIds)
	EndSerailize
};

struct NaniteBuildReport
{
	bool bSuccess = false;
	std::string Error;
	uint32_t InputVertexCount = 0;
	uint32_t InputTriangleCount = 0;
	uint32_t ConnectedComponentCount = 0;

private:
	BeginSerailize
		SerailizeEntry(bSuccess)
		SerailizeEntry(Error)
		SerailizeEntry(InputVertexCount)
		SerailizeEntry(InputTriangleCount)
		SerailizeEntry(ConnectedComponentCount)
	EndSerailize
};

struct NaniteAssetData
{
	uint32_t Version = 2;
	std::vector<NaniteMeshData> Submeshes;
	NaniteBuildReport Report;

	bool IsValid() const { return !Submeshes.empty(); }

private:
	BeginSerailize
		SerailizeEntry(Version)
		SerailizeEntry(Submeshes)
		SerailizeEntry(Report)
	EndSerailize
};

} // namespace Nanite
} // namespace GameEngine
