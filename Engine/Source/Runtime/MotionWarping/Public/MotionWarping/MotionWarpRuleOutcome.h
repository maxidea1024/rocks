#pragma once

#include <MotionWarping/MotionWarpRuleEffect.h>
#include <MotionWarping/MotionWarpTargetMode.h>

namespace rocks {

// 한 목표의 맞은 규칙을 모은 결과다(Docs/Design/MotionWarping 2.4절).
struct MotionWarpRuleOutcome {
    bool stopsFollowing = false;
    bool disablesWindows = false;
    // 규칙이 멈춘 정도다. Warp면 멈추지 않는다.
    MotionWarpTargetMode mode = MotionWarpTargetMode::Warp;

    ROCKS_MOTIONWARPING_API void Add(MotionWarpRuleEffect effect) noexcept;
};

// 둘 가운데 더 멈추는 쪽이다. Warp, KeepAnimation, Hold의 차례다.
ROCKS_MOTIONWARPING_API MotionWarpTargetMode
StricterMotionWarpMode(MotionWarpTargetMode left, MotionWarpTargetMode right) noexcept;

} // namespace rocks
