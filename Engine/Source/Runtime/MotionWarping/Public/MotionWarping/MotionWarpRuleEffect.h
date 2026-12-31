#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 목표의 규칙이 맞으면 하는 일이다(Docs/Design/MotionWarping 2.4절 — UE ESwitchOffConditionEffect).
ROCKS_ENUM(ScriptType)
enum class MotionWarpRuleEffect : uint8 {
    // 따라가던 목표를 지금 자리에 고정한다. 목표를 다시 줄 때까지 그대로다.
    StopFollowing = 0,
    // 그 목표를 쓰는 지나는 구간을 끈다. 구간을 벗어날 때까지 다시 켜지지 않는다.
    DisableWindow = 1,
    // 맞는 동안 MotionWarpTargetMode::KeepAnimation처럼 움직인다.
    KeepAnimation = 2,
    // 맞는 동안 MotionWarpTargetMode::Hold처럼 움직인다.
    Hold = 3
};

} // namespace rocks
