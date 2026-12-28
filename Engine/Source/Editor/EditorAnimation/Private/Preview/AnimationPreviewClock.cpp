#include "AnimationPreviewClock.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

void AnimationPreviewClock::Step() noexcept {
    isPlaying_ = false;
    ++steps_;
}

Result<void> AnimationPreviewClock::SetSpeed(double speed) noexcept {
    if (!math::IsFinite(speed) || speed <= 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    speed_ = speed;
    return Result<void>::Success();
}

double AnimationPreviewClock::Take(double realSeconds, bool isRealtime) noexcept {
    const double stepped = static_cast<double>(steps_) * StepSeconds;
    steps_ = 0;
    if (!isPlaying_) {
        return stepped * speed_;
    }

    const bool isValid = math::IsFinite(realSeconds) && realSeconds > 0.0;
    return isRealtime && isValid ? math::Min(realSeconds, MaxFrameSeconds) * speed_ : 0.0;
}

} // namespace rocks::editor
