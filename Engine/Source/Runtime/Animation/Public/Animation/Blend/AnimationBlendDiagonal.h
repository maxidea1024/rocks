#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 직사각형으로 놓인 네 표본을 삼각형 둘로 나누는 대각선의 방향이다(UE
// EPreferredTriangulationDirection과 같은 순서·뜻 — Docs/Design/AnimationBlend 4.2절). 번호는 저장
// 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationBlendDiagonal : uint8 {
    // 삼각 분할이 고른 대로 둔다.
    None = 0,
    // 원점을 향하지 않는 대각선이다(기본값).
    Tangential = 1,
    // 원점을 향하는 대각선이다.
    Radial = 2
};

// AnimationBlendDiagonal 값의 수다.
inline constexpr uint32 AnimationBlendDiagonalCount = 3;

} // namespace rocks
