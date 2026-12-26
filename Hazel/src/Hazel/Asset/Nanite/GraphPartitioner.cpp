#include "hzpch.h"
#include "GraphPartitioner.h"
#include "Hazel/Utils/TriangleUtils.h"

#include <array>
#include <metis.h>
#include <tuple>
#include <utility>

namespace GameEngine {
namespace Nanite {

void FGraphPartitioner::SortByMorton(const std::vector<glm::vec3>& Centers)
{
	glm::vec3 BoundsMin = Centers.front();
	glm::vec3 BoundsMax = BoundsMin;
	for (const auto& Center : Centers)
	{
		BoundsMin = glm::min(BoundsMin, Center);
		BoundsMax = glm::max(BoundsMax, Center);
	}
	const glm::vec3 Extent = BoundsMax - BoundsMin;
	const float Longest = std::max({ Extent.x, Extent.y, Extent.z });
	const float Scale = Longest > 0.0f ? Longest : 1.0f;

	std::vector<uint32_t> SortKeys(Centers.size());
	for (uint32_t Index = 0; Index < Centers.size(); ++Index)
	{
		const glm::vec3 Local = glm::clamp((Centers[Index] - BoundsMin) / Scale, 0.0f, 1.0f);
		const glm::uvec3 Grid(Local * 1023.0f);
		SortKeys[Index] = MortonCode3(Grid.x) | (MortonCode3(Grid.y) << 1) | (MortonCode3(Grid.z) << 2);
	}
	std::sort(Indexes.begin(), Indexes.end(), [&SortKeys](uint32_t A, uint32_t B)
	{
		return std::tie(SortKeys[A], A) < std::tie(SortKeys[B], B);
	});
	for (uint32_t Node = 0; Node < Indexes.size(); ++Node)
		SortedTo[Indexes[Node]] = Node;
}

void FGraphPartitioner::BuildLocalityLinks(FDisjointSet& Components, const std::vector<glm::vec3>& Centers,
	const std::vector<float>& SizeSquared)
{
	LocalityLinks.clear();
	if (Indexes.empty())
		return;
	SortByMorton(Centers);

	const int32_t Num = static_cast<int32_t>(Indexes.size());
	std::vector<uint32_t> Islands(Num);
	for (int32_t Node = 0; Node < Num; ++Node)
		Islands[Node] = Components.Find(Indexes[Node]);
	if (std::all_of(Islands.begin(), Islands.end(), [&](uint32_t Island) { return Island == Islands.front(); }))
		return;

	// A run is a contiguous span of the same component in Morton order.
	std::vector<FRange> IslandRuns(Num);
	for (int32_t Begin = 0; Begin < Num;)
	{
		int32_t End = Begin + 1;
		while (End < Num && Islands[End] == Islands[Begin])
			++End;
		std::fill(IslandRuns.begin() + Begin, IslandRuns.begin() + End, FRange{ Begin, End });
		Begin = End;
	}

	constexpr int32_t MaxRunLength = 128;
	constexpr int32_t ScanSteps = 16;
	constexpr size_t MaxLinks = 5;
	constexpr float MaxDistanceInElementSizes = 2.0f;
	LocalityLinks.resize(Num);
	for (int32_t Node = 0; Node < Num; ++Node)
	{
		if (IslandRuns[Node].End - IslandRuns[Node].Begin >= MaxRunLength)
			continue;

		const uint32_t Index = Indexes[Node];
		std::array<std::pair<float, uint32_t>, ScanSteps * 2> Candidates;
		size_t Count = 0;
		for (int32_t Step : { -1, 1 })
		{
			int32_t OtherNode = Node + Step;
			for (int32_t Scan = 0; Scan < ScanSteps && OtherNode >= 0 && OtherNode < Num; ++Scan)
			{
				if (Islands[Node] == Islands[OtherNode])
				{
					const auto Run = IslandRuns[OtherNode];
					OtherNode = Step > 0 ? Run.End : Run.Begin - 1;
					continue;
				}

				const uint32_t Other = Indexes[OtherNode];
				const glm::vec3 Delta = Centers[Index] - Centers[Other];
				const float DistanceSquared = glm::dot(Delta, Delta);
				const float LimitSquared = MaxDistanceInElementSizes * MaxDistanceInElementSizes *
					std::max(SizeSquared[Index], SizeSquared[Other]);
				if (DistanceSquared <= LimitSquared)
					Candidates[Count++] = { DistanceSquared, Other };
				OtherNode += Step;
			}
		}

		const size_t NumLinks = std::min(Count, MaxLinks);
		std::partial_sort(Candidates.begin(), Candidates.begin() + NumLinks, Candidates.begin() + Count);
		for (size_t Link = 0; Link < NumLinks; ++Link)
		{
			const uint32_t Other = Candidates[Link].second;
			LocalityLinks[Index].push_back(Other);
			LocalityLinks[Other].push_back(Index);
		}
	}

	for (auto& Links : LocalityLinks)
	{
		std::sort(Links.begin(), Links.end());
		Links.erase(std::unique(Links.begin(), Links.end()), Links.end());
	}
}

void FGraphPartitioner::AddLocalityLinks(FGraphData& Graph, uint32_t ElementIndex) const
{
	if (LocalityLinks.empty())
		return;
	for (uint32_t Neighbor : LocalityLinks[ElementIndex])
		AddAdjacency(Graph, Neighbor, 1);
}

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
