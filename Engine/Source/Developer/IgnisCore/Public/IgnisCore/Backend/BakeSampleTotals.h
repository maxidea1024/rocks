#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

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
