#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

void AnimationClipPlayback::Request(const AnimationClipPlayStep& step) noexcept {
    nextClip_ = step.clip;
    seconds_ = step.start;
    rate_ = step.rate;
    loop_ = step.loop;
    weight_ = step.weight;
    rootMotion_ = step.rootMotion.ValueOr(step.weight);
    sample_ = false;
    sync_.settings = step.sync;
}

void AnimationClipPlayback::Request(const AnimationClipSampleStep& step, bool restarted) noexcept {
    nextClip_ = step.clip;
    seconds_ = step.seconds;
    loop_ = step.loop;
    passes_ = step.advance && !restarted;
    weight_ = 1.0f;
    rootMotion_ = 1.0f;
    sample_ = true;
    sync_.settings = step.sync;
}

void AnimationClipPlayback::BeginAdvance(const AnimationGraphData& data) noexcept {
    ROCKS_ASSERT(nextClip_ < data.clips.Size());
    const AnimationClipData& clip = *data.clips[nextClip_].data;
    const double length = clip.playLength;
    const bool starts = !started_ || clip_ != nextClip_;
    clip_ = nextClip_;
    started_ = true;
    ++advances_;
    if (starts) {
        hasSpeed_ = false;
        sync_.Leave();
    }

    // 표본이 지나가면 지난 시간에서 출발한다.
    start_ = travel_.endSeconds;
    if (starts || (sample_ && !passes_)) {
        const bool fromEnd = !sample_ && seconds_ == 0.0f && OwnSpeed(clip) < 0.0;
        start_ = fromEnd ? length : math::Clamp(static_cast<double>(seconds_), 0.0, length);
    }
}

double AnimationClipPlayback::OwnSpeed(const AnimationClipData& clip) const noexcept {
    return static_cast<double>(rate_) * clip.rateScale;
}

ClipTravel AnimationClipPlayback::OwnTravel(const AnimationClipData& clip, double seconds,
                                            double deltaSeconds) const noexcept {
    const double length = clip.playLength;
    if (sample_) {
        return TravelClipTo(start_, math::Clamp(static_cast<double>(seconds_), 0.0, length), length,
                            loop_);
    }

    return MoveClipTime(seconds, deltaSeconds * OwnSpeed(clip), length, loop_);
}

void AnimationClipPlayback::EndAdvance(const AnimationClipData& clip, const ClipTravel& travel,
                                       double deltaSeconds, bool follows) noexcept {
    travel_ = travel;
    if (!follows) {
        speed_ = OwnSpeed(clip);
    } else if (deltaSeconds > 0.0) {
        speed_ = (travel.endSeconds - travel.startSeconds +
                  static_cast<double>(travel.loops) * clip.playLength) /
                 deltaSeconds;
    } else if (!hasSpeed_) {
        speed_ = OwnSpeed(clip);
    }

    hasSpeed_ = true;
}

AnimationRemainingTime
AnimationClipPlayback::RemainingTime(const AnimationClipData& clip) const noexcept {
    // 표본의 시간은 게임이 정하므로 끝이 없다.
    if (sample_) {
        return AnimationRemainingTime();
    }

    if (!(clip.playLength > 0.0f)) {
        return AnimationRemainingTime{0.0, 0.0f, false};
    }

    const double length = clip.playLength;
    // 따르다가 끝에 닿아 멈춘 재생은 다 끝난 것이다. 자기 방향으로 재면 남은 것이 0이다.
    const bool isDone =
        !loop_ && speed_ == 0.0 && (travel_.endSeconds <= 0.0 || travel_.endSeconds >= length);
    return AnimationRemainingTime::At(travel_.endSeconds / length,
                                      (isDone ? OwnSpeed(clip) : speed_) / length, travel_.loops);
}

} // namespace rocks
