#pragma once

#include <Base/Types.h>

namespace rocks {

// 재질 공간 표면 한 변의 범위다(2의 거듭제곱 — Docs/Design/Ignis 14.9.5절).
inline constexpr uint32 BakeMaterialSurfaceMinSize = 16;
inline constexpr uint32 BakeMaterialSurfaceMaxSize = 2048;
// 인스턴스 격자 한 변의 범위다.
inline constexpr uint32 BakeInstanceGridMinSize = 16;
inline constexpr uint32 BakeInstanceGridMaxSize = 4096;
// 라이트맵 texel 하나에 놓는 격자 texel 수(한 축)다.
inline constexpr uint32 BakeInstanceGridScale = 2;

// 라이트맵 할당 한 변(BakeAllocation::resolution)의 인스턴스 격자 한 변이다:
// clamp(resolution × 2, 16, 4096). 큰 resolution도 넘치지 않는다.
//
// 예: BakeInstanceGridSize(64) == 128, BakeInstanceGridSize(4) == 16.
constexpr uint32 BakeInstanceGridSize(uint32 resolution) noexcept {
    if (resolution >= BakeInstanceGridMaxSize / BakeInstanceGridScale) {
        return BakeInstanceGridMaxSize;
    }

    const uint32 scaled = resolution * BakeInstanceGridScale;
    return scaled < BakeInstanceGridMinSize ? BakeInstanceGridMinSize : scaled;
}

} // namespace rocks
