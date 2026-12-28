#include "AnimationBlendPlayState.h"

#include "../../Preview/AnimationPreviewClock.h"

#include <Core/Math/MathUtility.h>

namespace rocks::editor {

namespace animation_blend_play_state {

// position을 0부터 1 사이로 되돌린다. 반복이면 나머지, 아니면 끝이다.
double Fold(double position, bool isLooping) noexcept {
    if (position >= 0.0 && position <= 1.0) {
        return position;
    }

    return isLooping ? position - math::Floor(position) : math::Clamp(position, 0.0, 1.0);
}

} // namespace animation_blend_play_state

void AnimationBlendPlayState::Play(AnimationPreviewDirection direction, double position) noexcept {
    const bool isForward = direction == AnimationPreviewDirection::Forward;
    const bool isAtEnd = isForward ? position >= 1.0 : position <= 0.0;
    if (!isPlaying_ && isAtEnd) {
        Seek(isForward ? 0.0 : 1.0);
    }

    direction_ = direction;
    isPlaying_ = true;
}

void AnimationBlendPlayState::Seek(double position) noexcept {
    if (!math::IsFinite(position)) {
        return;
    }

    isPlaying_ = false;
    frames_ = 0;
    seek_ = math::Clamp(position, 0.0, 1.0);
}

void AnimationBlendPlayState::Step(int32 frames) noexcept {
    isPlaying_ = false;
    frames_ += frames;
}

Result<void> AnimationBlendPlayState::SetSpeed(double speed) noexcept {
    if (!math::IsFinite(speed) || speed <= 0.0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    speed_ = speed;
    return Result<void>::Success();
}

double AnimationBlendPlayState::Position(double last, double length) const noexcept {
    const double from = seek_ ? *seek_ : last;
    if (frames_ == 0 || !(length > 0.0)) {
        return from;
    }

    // 빠르기는 곱하지 않는다. 한 프레임은 늘 같은 시간이다.
    const double moved = static_cast<double>(frames_) * AnimationPreviewClock::StepSeconds / length;
    return animation_blend_play_state::Fold(from + moved, isLooping_);
}

AnimationBlendPlayStep AnimationBlendPlayState::Take(double realSeconds, bool isRealtime,
                                                     double last, double length) noexcept {
    AnimationBlendPlayStep step;
    if (seek_ || (frames_ != 0 && length > 0.0)) {
        step.position = Position(last, length);
    }

    seek_.Reset();
    frames_ = 0;
    step.seconds = AdvanceSeconds(realSeconds);
    step.rate = direction_ == AnimationPreviewDirection::Forward ? 1.0f : -1.0f;
    step.isPlaying = isPlaying_ && isRealtime;
    step.isLooping = isLooping_;
    return step;
}

double AnimationBlendPlayState::AdvanceSeconds(double realSeconds) const noexcept {
    const bool isValid = math::IsFinite(realSeconds) && realSeconds > 0.0;
    return isValid ? math::Min(realSeconds, AnimationPreviewClock::MaxFrameSeconds) * speed_ : 0.0;
}

} // namespace rocks::editor
