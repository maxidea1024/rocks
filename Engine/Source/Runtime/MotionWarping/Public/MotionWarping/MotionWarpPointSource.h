#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 목표에 놓을 애니메이션 안의 기준점을 정하는 방법이다(Docs/Design/MotionWarping 2.1절 — UE
// EWarpPointAnimProvider).
ROCKS_ENUM()
enum class MotionWarpPointSource : uint8 {
    // root가 목표에 놓인다.
    None = 0,
    // MotionWarpEventSettings::pointTransform이 목표에 놓인다.
    Fixed = 1,
    // 구간의 끝에서 MotionWarpEventSettings::pointBone이 목표에 놓인다.
    Bone = 2
};

} // namespace rocks
