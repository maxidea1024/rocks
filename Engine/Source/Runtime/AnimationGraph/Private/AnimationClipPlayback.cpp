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
}

void AnimationClipPlayback::Request(const AnimationClipSampleStep& step, bool restarted) noexcept {
    nextClip_ = step.clip;
    seconds_ = step.seconds;
    loop_ = step.loop;
    passes_ = step.advance && !restarted;
    weight_ = 1.0f;
    rootMotion_ = 1.0f;
    sample_ = true;
}

void AnimationClipPlayback::Advance(const AnimationGraphData& data, double deltaSeconds) noexcept {
    ROCKS_ASSERT(nextClip_ < data.clips.Size());
    const AnimationClipData& clip = *data.clips[nextClip_].data;
    const double length = clip.playLength;
    const double target = math::Clamp(static_cast<double>(seconds_), 0.0, length);
    const bool starts = !started_ || clip_ != nextClip_;
    clip_ = nextClip_;
    started_ = true;
    ++advances_;
    if (sample_) {
        const double from = starts || !passes_ ? target : travel_.endSeconds;
        travel_ = TravelClipTo(from, target, length, loop_);
        return;
    }

    const double rate = static_cast<double>(rate_) * clip.rateScale;
    double from = travel_.endSeconds;
    if (starts) {
        from = seconds_ == 0.0f && rate < 0.0 ? length : target;
    }

    travel_ = MoveClipTime(from, deltaSeconds * rate, length, loop_);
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
    return AnimationRemainingTime::At(travel_.endSeconds / length,
                                      static_cast<double>(rate_) * clip.rateScale / length,
                                      travel_.loops);
}

} // namespace rocks
