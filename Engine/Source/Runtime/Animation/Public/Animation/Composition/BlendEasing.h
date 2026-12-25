#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 블렌드 가중이 0에서 1로 가는 곡선이다(UE EAlphaBlendOption과 같은 순서·뜻 —
// Docs/Design/AnimationComposition 4.1절). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class BlendEasing : uint8 {
    Linear = 0,
    Cubic ROCKS_ENUMERATOR(DisplayName = "Cubic In") = 1,
    // UE의 기본값이다.
    Hermite ROCKS_ENUMERATOR(DisplayName = "Hermite-Cubic InOut") = 2,
    Sinusoidal = 3,
    QuadraticInOut ROCKS_ENUMERATOR(DisplayName = "Quadratic InOut") = 4,
    CubicInOut ROCKS_ENUMERATOR(DisplayName = "Cubic InOut") = 5,
    QuarticInOut ROCKS_ENUMERATOR(DisplayName = "Quartic InOut") = 6,
    QuinticInOut ROCKS_ENUMERATOR(DisplayName = "Quintic InOut") = 7,
    CircularIn = 8,
    CircularOut = 9,
    CircularInOut ROCKS_ENUMERATOR(DisplayName = "Circular InOut") = 10,
    ExponentialIn = 11,
    ExponentialOut = 12,
    ExponentialInOut ROCKS_ENUMERATOR(DisplayName = "Exponential InOut") = 13,
    // 커브 에셋의 값을 쓴다(커브가 없으면 오류다 — Linear로 대신하지 않는다).
    Custom = 14
};

// BlendEasing 값의 수다.
inline constexpr uint32 BlendEasingCount = 15;

} // namespace rocks
