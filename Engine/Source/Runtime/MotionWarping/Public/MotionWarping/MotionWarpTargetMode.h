#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 구간을 지나는 동안 목표를 어떻게 쓰는지다(Docs/Design/MotionWarping 2.2절 — UE
// FMotionWarpingTarget의 bWarpingPaused·bRootMotionPaused).
ROCKS_ENUM(ScriptType)
enum class MotionWarpTargetMode : uint8 {
    // 목표에 맞춘다.
    Warp = 0,
    // 애니메이션 그대로 움직인다. Warp로 돌리면 남은 구간에서 맞춘다.
    KeepAnimation = 1,
    // 구간이 맞추는 성분(이동, 회전)을 움직이지 않는다.
    Hold = 2
};

} // namespace rocks
