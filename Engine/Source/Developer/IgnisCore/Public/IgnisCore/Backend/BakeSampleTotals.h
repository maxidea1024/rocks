#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 버린 표본(IGN020)이 전체의 이 수분의 1을 넘으면 Warning이다.
inline constexpr uint64 BakeRejectedWarningDivisor = 100;

// 단위나 할당 하나의 표본 수 합이다. IGN020과 IGN022가 쓴다.
struct BakeSampleTotals {
    constexpr void Add(const BakeSampleTotals& other) noexcept {
        finishedSamples += other.finishedSamples;
        rejectedSamples += other.rejectedSamples;
        overflowRays += other.overflowRays;
    }

    friend constexpr bool operator==(const BakeSampleTotals&,
                                     const BakeSampleTotals&) noexcept = default;

    // 버린 표본까지 센 수다.
    uint64 finishedSamples = 0;
    uint64 rejectedSamples = 0;
    // 반투명 층이 넘친 광선 수다.
    uint64 overflowRays = 0;
};

} // namespace rocks::ignis
