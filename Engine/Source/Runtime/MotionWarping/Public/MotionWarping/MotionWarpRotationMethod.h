#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 남은 회전을 시간에 나누는 방법이다(Docs/Design/MotionWarping 3.4절 — UE
// EMotionWarpRotationMethod).
ROCKS_ENUM()
enum class MotionWarpRotationMethod : uint8 {
    // 남은 시간에 고르게 나눈다.
    Slerp = 0,
    // Slerp와 같되 maxRotationRate를 넘지 않는다. 목표의 방향에 닿지 못할 수 있다.
    ClampedSlerp = 1,
    // maxRotationRate로 돌고 목표의 방향에 닿으면 멈춘다.
    ConstantRate = 2,
    // 애니메이션의 yaw와 pitch에 배율을 곱한다. 애니메이션이 도는 동안에만 돈다.
    Scale = 3
};

} // namespace rocks
