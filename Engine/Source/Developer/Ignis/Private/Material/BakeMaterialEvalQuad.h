#pragma once

#include "BakeMaterialBatch.h"

namespace rocks::bake_material {

// quad 미분이 빼는 두 칸이다(second − first).
struct EvalQuadPair {
    uint32 first = 0;
    uint32 second = 0;
};

// 격자 묶음의 칸 lane이 속한 quad에서 가로(horizontal — ddx_fine) 또는 세로(ddy_fine) 미분의 두
// 칸이다. 칸은 행 우선 8 × 8이다.
inline EvalQuadPair EvalQuadPairOf(uint32 lane, bool horizontal) noexcept {
    const uint32 step = horizontal ? 1u : BakeMaterialGridSide;
    return EvalQuadPair{lane & ~step, lane | step};
}

} // namespace rocks::bake_material
