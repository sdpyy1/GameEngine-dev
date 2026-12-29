#pragma once

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace GameEngine
{
// 只管理 [Offset, Offset + Num) 区间。每个分配器统一使用一种单位，例如 DWORD 或 Page。
class FSpanAllocator
{
public:
    // GrowOnly 只影响 GetMaxSize()，已释放的区间仍可复用。
    explicit FSpanAllocator(bool InGrowOnly = false)
        : GrowOnly(InGrowOnly)
    {
    }

    [[nodiscard]] uint32_t Allocate(uint32_t Num = 1)
    {
        if (Num == 0)
            throw std::invalid_argument("Cannot allocate an empty span");

        uint32_t Offset = FindAndTake(Num);
        if (Offset == UINT32_MAX && !PendingFreeSpans.empty())
        {
            Consolidate();
            Offset = FindAndTake(Num);
        }

        if (Offset == UINT32_MAX)
        {
            if (Num > UINT32_MAX - CurrentMaxSize)
                throw std::overflow_error("Span offset exceeds 32-bit range");

            Offset = CurrentMaxSize;
            CurrentMaxSize += Num;
            PeakMaxSize = (std::max)(PeakMaxSize, CurrentMaxSize);
        }

        CurrentSize += Num;
        return Offset;
    }

    // 调用方保证整段仍在分配中，且之前的 GPU 访问已结束。
    void Free(uint32_t Offset, uint32_t Num = 1)
    {
        if (Num == 0 || Num > CurrentSize || Offset > CurrentMaxSize - Num)
            throw std::invalid_argument("Invalid span to free");

#ifndef NDEBUG
        const auto Overlaps = [Offset, Num](const FSpan& Span) {
            return Span.Num && Offset < Span.Offset + Span.Num && Span.Offset < Offset + Num;
        };
        assert(std::none_of(FreeSpans.begin(), FreeSpans.end(), Overlaps));
        assert(std::none_of(PendingFreeSpans.begin(), PendingFreeSpans.end(), Overlaps));
#endif
        PendingFreeSpans.push_back({ Offset, Num });
        CurrentSize -= Num;
    }

    // 批量合并相邻空闲区间并收回末尾空间。已分配的 Offset 保持不变。
    void Consolidate()
    {
        if (PendingFreeSpans.empty() && FirstNonEmptySpan == 0)
            return;

        const auto ByOffset = [](const FSpan& A, const FSpan& B) { return A.Offset < B.Offset; };
        std::sort(PendingFreeSpans.begin(), PendingFreeSpans.end(), ByOffset);
        const std::size_t SortedCount = FreeSpans.size();
        FreeSpans.insert(FreeSpans.end(), PendingFreeSpans.begin(), PendingFreeSpans.end());
        PendingFreeSpans.clear();
        std::inplace_merge(FreeSpans.begin(), FreeSpans.begin() + SortedCount, FreeSpans.end(), ByOffset);

        std::size_t Count = 0;
        for (const FSpan Span : FreeSpans)
        {
            if (Span.Num == 0)
                continue;
            if (Count && FreeSpans[Count - 1].Offset + FreeSpans[Count - 1].Num == Span.Offset)
                FreeSpans[Count - 1].Num += Span.Num;
            else
                FreeSpans[Count++] = Span;
        }
        FreeSpans.resize(Count);
        FirstNonEmptySpan = 0;

        if (!FreeSpans.empty() && FreeSpans.back().Offset + FreeSpans.back().Num == CurrentMaxSize)
        {
            CurrentMaxSize = FreeSpans.back().Offset;
            FreeSpans.pop_back();
        }
    }

    // 实际占用量不包括空洞，Buffer 容量则必须覆盖整个地址范围。
    uint32_t GetSparselyAllocatedSize() const { return CurrentSize; }
    uint32_t GetMaxSize() const { return GrowOnly ? PeakMaxSize : CurrentMaxSize; }

    void Reset()
    {
        FreeSpans.clear();
        PendingFreeSpans.clear();
        FirstNonEmptySpan = 0;
        CurrentSize = CurrentMaxSize = PeakMaxSize = 0;
    }

private:
    struct FSpan
    {
        uint32_t Offset;
        uint32_t Num;
    };

    // 优先使用低地址的第一个足够大的区间。耗尽的记录留到 Consolidate 统一清理。
    uint32_t FindAndTake(uint32_t Num)
    {
        for (std::size_t i = FirstNonEmptySpan; i < FreeSpans.size(); ++i)
        {
            auto& Span = FreeSpans[i];
            if (Span.Num < Num)
                continue;

            const uint32_t Offset = Span.Offset;
            Span.Offset += Num;
            Span.Num -= Num;
            while (FirstNonEmptySpan < FreeSpans.size() && FreeSpans[FirstNonEmptySpan].Num == 0)
                ++FirstNonEmptySpan;
            return Offset;
        }
        return UINT32_MAX;
    }

    std::vector<FSpan> FreeSpans;
    std::vector<FSpan> PendingFreeSpans;
    std::size_t FirstNonEmptySpan = 0;
    uint32_t CurrentSize = 0;
    uint32_t CurrentMaxSize = 0;
    uint32_t PeakMaxSize = 0;
    bool GrowOnly;
};
}
