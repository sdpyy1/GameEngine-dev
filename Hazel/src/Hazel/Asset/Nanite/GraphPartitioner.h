#pragma once

#include <algorithm>
#include <cstdint>
#include <glm/common.hpp>
#include <glm/vec3.hpp>
#include <memory>
#include <vector>

namespace GameEngine {
namespace Nanite {

class FGraphPartitioner
{
public:
	// 压缩邻接表（CSR）
	// 当前图包含 Num 个节点，节点 i 对应 Indexes[Offset + i] 中的原始三角形编号。
	// Adjacency 存邻居的图内节点编号，AdjacencyCost 在相同位置存边权重。
	// 构建时先把 AdjacencyOffset[i] 设为当前 Adjacency.size()，再追加节点 i 的邻居和权重。
	// 全部节点写完后，令 AdjacencyOffset[Num] 等于最终的 Adjacency.size()。
	// 读取节点 i 的邻居时，遍历区间 [AdjacencyOffset[i], AdjacencyOffset[i + 1])。
	struct FGraphData
	{
		int32_t Offset = 0;
		int32_t Num = 0;

		std::vector<int32_t> Adjacency;
		std::vector<int32_t> AdjacencyCost;
		std::vector<int32_t> AdjacencyOffset;
	};

	struct FRange
	{
		int32_t Begin;
		int32_t End;
	};

	FGraphPartitioner(uint32_t NumTriangles, int32_t MinPartitionSize, int32_t MaxPartitionSize)
		: Indexes(NumTriangles), SortedTo(NumTriangles),
		  MinPartitionSize(MinPartitionSize), MaxPartitionSize(MaxPartitionSize)
	{
		for (uint32_t TriangleIndex = 0; TriangleIndex < NumTriangles; ++TriangleIndex)
		{
			Indexes[TriangleIndex] = TriangleIndex;
			SortedTo[TriangleIndex] = TriangleIndex;
		}
	}

	FGraphData* NewGraph(uint32_t NumAdjacency) const
	{
		auto Graph = std::make_unique<FGraphData>();
		Graph->Num = static_cast<int32_t>(Indexes.size());
		Graph->Adjacency.reserve(NumAdjacency);
		Graph->AdjacencyCost.reserve(NumAdjacency);
		Graph->AdjacencyOffset.resize(Indexes.size() + 1);
		return Graph.release();
	}

	void AddAdjacency(FGraphData& Graph, uint32_t AdjacentTriangleIndex, int32_t Cost) const
	{
		Graph.Adjacency.push_back(static_cast<int32_t>(SortedTo[AdjacentTriangleIndex]));
		Graph.AdjacencyCost.push_back(Cost);
	}

	bool PartitionStrict(FGraphData& Graph);

	void SortTrianglesByMorton(const std::vector<glm::vec3>& Positions,
		const std::vector<uint32_t>& TriangleIndices)
	{
		if (Indexes.empty())
			return;

		glm::vec3 BoundsMin = Positions.front();
		glm::vec3 BoundsMax = BoundsMin;
		for (const glm::vec3& Position : Positions)
		{
			BoundsMin = glm::min(BoundsMin, Position);
			BoundsMax = glm::max(BoundsMax, Position);
		}

		const glm::vec3 Extent = BoundsMax - BoundsMin;
		const float LongestExtent = std::max({Extent.x, Extent.y, Extent.z});
		const float NormalizationExtent = LongestExtent > 0.0f ? LongestExtent : 1.0f;

		std::vector<uint32_t> SortKeys(Indexes.size());
		for (uint32_t TriangleIndex = 0; TriangleIndex < Indexes.size(); ++TriangleIndex)
		{
			const uint32_t FirstCorner = TriangleIndex * 3;
			const glm::vec3 Center = (Positions[TriangleIndices[FirstCorner]] +
				Positions[TriangleIndices[FirstCorner + 1]] +
				Positions[TriangleIndices[FirstCorner + 2]]) * (1.0f / 3.0f);
			const glm::vec3 CenterLocal = glm::clamp(
				(Center - BoundsMin) / NormalizationExtent, 0.0f, 1.0f);

			const uint32_t X = static_cast<uint32_t>(CenterLocal.x * 1023.0f);
			const uint32_t Y = static_cast<uint32_t>(CenterLocal.y * 1023.0f);
			const uint32_t Z = static_cast<uint32_t>(CenterLocal.z * 1023.0f);
			SortKeys[TriangleIndex] = MortonCode3(X) | (MortonCode3(Y) << 1) | (MortonCode3(Z) << 2);
		}

		std::sort(Indexes.begin(), Indexes.end(), [&SortKeys](uint32_t A, uint32_t B)
		{
			if (SortKeys[A] == SortKeys[B])
				return A < B;
			return SortKeys[A] < SortKeys[B];
		});

		for (uint32_t NodeIndex = 0; NodeIndex < Indexes.size(); ++NodeIndex)
			SortedTo[Indexes[NodeIndex]] = NodeIndex;
	}

	// Each partition occupies the half-open interval [Begin, End) in Indexes.
	std::vector<FRange> Ranges;
	// Graph node index -> original triangle index.
	std::vector<uint32_t> Indexes;
	// Original triangle index -> graph node index.
	std::vector<uint32_t> SortedTo;

private:
	bool PartitionGraph(FGraphData& Graph, std::vector<uint32_t>& PartitionedIndexes,
		std::vector<FRange>& PartitionRanges) const;

	int32_t MinPartitionSize;
	int32_t MaxPartitionSize;

	// Spread the 10 coordinate bits to positions 0, 3, 6, ..., 27.
	static uint32_t MortonCode3(uint32_t Coordinate)
	{
		uint32_t Result = 0;
		for (uint32_t Bit = 0; Bit < 10; ++Bit)
			Result |= ((Coordinate >> Bit) & 1u) << (3 * Bit);
		return Result;
	}
};

} // namespace Nanite
} // namespace GameEngine
