#pragma once

#include <Base/Types.h>
#include <IgnisCore/Backend/BakeSampleTotals.h>

namespace rocks::ignis {

// 할당 하나의 굽기 통계다(result.rigr).
struct BakeAllocationResult {
    friend constexpr bool operator==(const BakeAllocationResult&,
                                     const BakeAllocationResult&) noexcept = default;

    // 라이트맵 단위들의 표본 수다.
    BakeSampleTotals samples;
    // 표본점이 있는 texel 수와 그 가운데 값을 쓸 수 없는 수다(IGN013).
    uint32 coveredTexels = 0;
    uint32 invalidTexels = 0;
    // 할당 파일이 담은 Baked…Layer bit다. 게시가 파일을 열기 전에 atlas를 나눈다.
    uint32 layers = 0;
};

} // namespace rocks::ignis
