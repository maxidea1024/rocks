#include <MotionWarping/MotionWarpRuleOutcome.h>

namespace rocks {

void MotionWarpRuleOutcome::Add(MotionWarpRuleEffect effect) noexcept {
    switch (effect) {
    case MotionWarpRuleEffect::StopFollowing:
        stopsFollowing = true;
        break;
    case MotionWarpRuleEffect::DisableWindow:
        disablesWindows = true;
        break;
    case MotionWarpRuleEffect::KeepAnimation:
        mode = StricterMotionWarpMode(mode, MotionWarpTargetMode::KeepAnimation);
        break;
    case MotionWarpRuleEffect::Hold:
        mode = MotionWarpTargetMode::Hold;
        break;
    }
}

MotionWarpTargetMode StricterMotionWarpMode(MotionWarpTargetMode left,
                                            MotionWarpTargetMode right) noexcept {
    if (left == MotionWarpTargetMode::Hold || right == MotionWarpTargetMode::Hold) {
        return MotionWarpTargetMode::Hold;
    }

    return left == MotionWarpTargetMode::Warp ? right : left;
}

} // namespace rocks
