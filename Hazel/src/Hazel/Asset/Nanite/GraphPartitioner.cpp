#include "hzpch.h"
#include "GraphPartitioner.h"

#include <metis.h>
#include <utility>

namespace GameEngine {
namespace Nanite {

bool FGraphPartitioner::PartitionStrict(FGraphData& Graph)
{
	std::vector<uint32_t> PartitionedIndexes = Indexes;
	std::vector<FRange> PartitionRanges;
	if (Graph.Num > 0 && !PartitionGraph(Graph, PartitionedIndexes, PartitionRanges))
		return false;

	Indexes = std::move(PartitionedIndexes);
	Ranges = std::move(PartitionRanges);
	for (uint32_t NodeIndex = 0; NodeIndex < Indexes.size(); ++NodeIndex)
		SortedTo[Indexes[NodeIndex]] = NodeIndex;
	return true;
}

bool FGraphPartitioner::PartitionGraph(FGraphData& Graph, std::vector<uint32_t>& PartitionedIndexes,
	std::vector<FRange>& PartitionRanges) const
{
	if (Graph.Num <= MaxPartitionSize)
	{
		PartitionRanges.push_back({ Graph.Offset, Graph.Offset + Graph.Num });
		return true;
	}

	const int32_t TargetSize = (MinPartitionSize + MaxPartitionSize) / 2;
	const int32_t TargetCount = std::max(2, (Graph.Num + TargetSize / 2) / TargetSize);
	const real_t LeftFraction = static_cast<real_t>(TargetCount / 2) / TargetCount;
	std::vector<idx_t> PartIds(Graph.Num);

	if (!Graph.Adjacency.empty())
	{
		idx_t NumConstraints = 1;
		idx_t NumParts = 2;
		idx_t CutCost = 0;
		real_t PartWeights[] = { LeftFraction, 1.0f - LeftFraction };
		idx_t Options[METIS_NOPTIONS];
		METIS_SetDefaultOptions(Options);
		Options[METIS_OPTION_UFACTOR] = TargetCount >= 128 || MaxPartitionSize / MinPartitionSize > 1 ? 200 : 1;

		const int Result = METIS_PartGraphRecursive(&Graph.Num, &NumConstraints,
			Graph.AdjacencyOffset.data(), Graph.Adjacency.data(), nullptr, nullptr,
			Graph.AdjacencyCost.data(), &NumParts, PartWeights, nullptr, Options, &CutCost, PartIds.data());
		if (Result != METIS_OK)
		{
			LOG_ERROR("[Nanite] METIS failed to partition {} nodes (error {}).", Graph.Num, Result);
			return false;
		}
	}

	int32_t LeftCount = static_cast<int32_t>(std::count(PartIds.begin(), PartIds.end(), 0));
	if (LeftCount == 0 || LeftCount == Graph.Num)
	{
		// Split in the current order when there are no edges or METIS returns an empty side.
		LeftCount = std::clamp(static_cast<int32_t>(Graph.Num * LeftFraction), 1, Graph.Num - 1);
		std::fill(PartIds.begin(), PartIds.begin() + LeftCount, 0);
		std::fill(PartIds.begin() + LeftCount, PartIds.end(), 1);
	}

	// Make both sides contiguous in Indexes, preserving the previous order within each side.
	std::vector<int32_t> OldToNew(Graph.Num);
	std::vector<int32_t> NewToOld(Graph.Num);
	std::vector<uint32_t> NewIndexes(Graph.Num);
	int32_t NextNode[] = { 0, LeftCount };
	for (int32_t OldNode = 0; OldNode < Graph.Num; ++OldNode)
	{
		const int32_t NewNode = NextNode[PartIds[OldNode]]++;
		OldToNew[OldNode] = NewNode;
		NewToOld[NewNode] = OldNode;
		NewIndexes[NewNode] = PartitionedIndexes[Graph.Offset + OldNode];
	}
	std::copy(NewIndexes.begin(), NewIndexes.end(), PartitionedIndexes.begin() + Graph.Offset);

	const int32_t Boundaries[] = { 0, LeftCount, Graph.Num };
	for (int32_t Side = 0; Side < 2; ++Side)
	{
		const int32_t Begin = Boundaries[Side];
		const int32_t End = Boundaries[Side + 1];
		if (End - Begin <= MaxPartitionSize)
		{
			PartitionRanges.push_back({ Graph.Offset + Begin, Graph.Offset + End });
			continue;
		}

		FGraphData Child;
		Child.Offset = Graph.Offset + Begin;
		Child.Num = End - Begin;
		Child.AdjacencyOffset.reserve(Child.Num + 1);
		for (int32_t Node = Begin; Node < End; ++Node)
		{
			Child.AdjacencyOffset.push_back(static_cast<int32_t>(Child.Adjacency.size()));
			const int32_t OldNode = NewToOld[Node];
			for (int32_t Edge = Graph.AdjacencyOffset[OldNode]; Edge < Graph.AdjacencyOffset[OldNode + 1]; ++Edge)
			{
				const int32_t Neighbor = OldToNew[Graph.Adjacency[Edge]];
				if (Neighbor >= Begin && Neighbor < End)
				{
					Child.Adjacency.push_back(Neighbor - Begin);
					Child.AdjacencyCost.push_back(Graph.AdjacencyCost[Edge]);
				}
			}
		}
		Child.AdjacencyOffset.push_back(static_cast<int32_t>(Child.Adjacency.size()));
		if (!PartitionGraph(Child, PartitionedIndexes, PartitionRanges))
			return false;
	}
	return true;
}

} // namespace Nanite
} // namespace GameEngine
