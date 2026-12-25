#pragma once

#include "HashUtils.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <glm/glm.hpp>
#include <initializer_list>
#include <unordered_map>
#include <vector>

namespace GameEngine
{
namespace Nanite
{

// One entry is stored for every index in the triangle index buffer. The
// entry represents the directed edge from this index to the next index in
// the same triangle.
struct FAdjacency
{
    std::vector<int32_t> Direct;
    std::unordered_map<uint32_t, std::vector<uint32_t>> Extended;

    explicit FAdjacency(uint32_t NumEdges)
        : Direct(NumEdges, -1)
    {
    }

    void Link(uint32_t EdgeIndex0, uint32_t EdgeIndex1)
    {
        if (Direct[EdgeIndex0] < 0 && Direct[EdgeIndex1] < 0)
        {
            Direct[EdgeIndex0] = static_cast<int32_t>(EdgeIndex1);
            Direct[EdgeIndex1] = static_cast<int32_t>(EdgeIndex0);
        }
        else
        {
            AddExtended(EdgeIndex0, EdgeIndex1);
            AddExtended(EdgeIndex1, EdgeIndex0);
        }
    }

    template<typename FuncType>
    void ForAll(uint32_t EdgeIndex, FuncType&& Function) const
    {
        const int32_t DirectIndex = Direct[EdgeIndex];
        if (DirectIndex >= 0)
            Function(EdgeIndex, static_cast<uint32_t>(DirectIndex));

        const auto It = Extended.find(EdgeIndex);
        if (It != Extended.end())
        {
            for (uint32_t OtherEdgeIndex : It->second)
                Function(EdgeIndex, OtherEdgeIndex);
        }
    }

private:
    void AddExtended(uint32_t EdgeIndex, uint32_t OtherEdgeIndex)
    {
        if (Direct[EdgeIndex] == static_cast<int32_t>(OtherEdgeIndex))
            return;

        std::vector<uint32_t>& Neighbors = Extended[EdgeIndex];
        if (std::find(Neighbors.begin(), Neighbors.end(), OtherEdgeIndex) == Neighbors.end())
            Neighbors.push_back(OtherEdgeIndex);
    }
};

inline uint32_t Cycle3(uint32_t Value)
{
    const uint32_t ValueMod3 = Value % 3;
    return Value - ValueMod3 + ((1u << ValueMod3) & 3u);
}

inline uint32_t HashPosition(const glm::vec3& Position)
{
    uint32_t Bits[3];
    std::memcpy(&Bits[0], &Position.x, sizeof(uint32_t));
    std::memcpy(&Bits[1], &Position.y, sizeof(uint32_t));
    std::memcpy(&Bits[2], &Position.z, sizeof(uint32_t));

    // Normalize -0.0 and +0.0 so equal geometric positions hash equally.
    if (Position.x == 0.0f) Bits[0] = 0;
    if (Position.y == 0.0f) Bits[1] = 0;
    if (Position.z == 0.0f) Bits[2] = 0;

    return Murmur32({Bits[0], Bits[1], Bits[2]});
}

class FEdgeHash
{
public:
    template<typename FGetPosition>
    void Add(uint32_t EdgeIndex, FGetPosition&& GetPosition)
    {
        const glm::vec3 Position0 = GetPosition(EdgeIndex);
        const glm::vec3 Position1 = GetPosition(Cycle3(EdgeIndex));
        const uint32_t Hash = Murmur32({HashPosition(Position0), HashPosition(Position1)});
        Buckets[Hash].push_back(EdgeIndex);
    }

    template<typename FGetPosition, typename FuncType>
    void ForAllMatching(uint32_t EdgeIndex, FGetPosition&& GetPosition, FuncType&& Function) const
    {
        const glm::vec3 Position0 = GetPosition(EdgeIndex);
        const glm::vec3 Position1 = GetPosition(Cycle3(EdgeIndex));
        const uint32_t Hash0 = HashPosition(Position0);
        const uint32_t Hash1 = HashPosition(Position1);

        // Query the opposite directed edge, Position1 -> Position0.
        const uint32_t ReverseHash = Murmur32({Hash1, Hash0});
        const auto It = Buckets.find(ReverseHash);
        if (It != Buckets.end())
        {
            for (uint32_t OtherEdgeIndex : It->second)
            {
                const glm::vec3 OtherPosition0 = GetPosition(OtherEdgeIndex);
                const glm::vec3 OtherPosition1 = GetPosition(Cycle3(OtherEdgeIndex));
                if (Position0 == OtherPosition1 && Position1 == OtherPosition0)
                    Function(static_cast<int32_t>(EdgeIndex), static_cast<int32_t>(OtherEdgeIndex));
            }
        }

    }

private:
    std::unordered_map<uint32_t, std::vector<uint32_t>> Buckets;
};

class FDisjointSet
{
public:
    explicit FDisjointSet(uint32_t Size)
        : Parents(Size)
    {
        for (uint32_t Index = 0; Index < Size; ++Index)
            Parents[Index] = Index;
    }

    void UnionSequential(uint32_t X, uint32_t Y)
    {
        if (X < Y)
            std::swap(X, Y);

        uint32_t ParentX = X;
        uint32_t ParentY = Parents[Y];
        while (ParentX != ParentY)
        {
            Parents[Y] = ParentX;
            if (Y == ParentY)
                return;
            Y = ParentY;
            ParentY = Parents[Y];
        }
    }

    uint32_t Find(uint32_t Index)
    {
        const uint32_t Start = Index;
        uint32_t Root = Parents[Index];
        while (Root != Index)
        {
            Index = Root;
            Root = Parents[Index];
        }

        Index = Start;
        uint32_t Parent = Parents[Index];
        while (Parent != Root)
        {
            Parents[Index] = Root;
            Index = Parent;
            Parent = Parents[Index];
        }
        return Root;
    }

private:
    std::vector<uint32_t> Parents;
};

} // namespace Nanite
} // namespace GameEngine
