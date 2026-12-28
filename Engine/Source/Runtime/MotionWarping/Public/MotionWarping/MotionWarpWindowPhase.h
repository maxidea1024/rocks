#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 구간 하나의 상태다(Docs/Design/MotionWarping 3.1절 — UE ERootMotionModifierState).
ROCKS_ENUM(ScriptType)
enum class MotionWarpWindowPhase : uint8 {
    // 구간 안에 있지 않다. 나머지 상태 값은 뜻이 없다.
    Waiting = 0,
    // 지나는 중이고 움직임을 고친다.
    Active = 1,
    // 지나는 중이지만 목표가 없어 애니메이션 그대로다.
    NoTarget = 2,
    // 지나는 중이지만 목표의 모드가 Warp가 아니다.
    Paused = 3,
    // 게임이 껐다. 구간을 벗어날 때까지 고치지 않는다.
    Disabled = 4
};

} // namespace rocks
