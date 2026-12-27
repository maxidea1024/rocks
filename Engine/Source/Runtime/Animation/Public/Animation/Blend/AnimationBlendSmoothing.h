#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 블렌드의 입력을 완화하는 방식이다(UE EFilterInterpolationType과 같은 순서·뜻 —
// Docs/Design/AnimationBlend 5.1절). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationBlendSmoothing : uint8 {
    // 완화 시간 안의 입력을 고르게 평균한다.
    Average ROCKS_ENUMERATOR(DisplayName = "Averaged") = 0,
    // 새 입력일수록 가중이 크다.
    Linear = 1,
    Cubic = 2,
    // 완화 시간의 가운데 입력이 가장 크다.
    EaseInOut ROCKS_ENUMERATOR(DisplayName = "Ease In/Out") = 3,
    // 지수로 다가간다.
    Exponential = 4,
    // 감쇠 스프링으로 다가간다(기본값).
    Spring ROCKS_ENUMERATOR(DisplayName = "Spring Damper") = 5
};

// AnimationBlendSmoothing 값의 수다.
inline constexpr uint32 AnimationBlendSmoothingCount = 6;

} // namespace rocks
