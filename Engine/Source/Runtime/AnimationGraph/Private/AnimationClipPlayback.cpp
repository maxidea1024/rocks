#include <AnimationGraph/AnimationClipPlayback.h>
#include <AnimationGraph/AnimationGraphData.h>
#include <Base/Compiler.h>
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

#if ROCKS_WITH_EDITOR_DATA
    if (IsMoved() && !sample_) {
        start_ = math::Clamp(movedSeconds_, 0.0, length);
        sync_.beyond = 0.0;
    }
#endif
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
    const double length = clip.playLength;
    const double distance =
        travel.endSeconds - travel.startSeconds + static_cast<double>(travel.loops) * length;
    // 끝에 멈춘 재생은 거기까지 온 빠르기를 지킨다. 그래야 남은 시간이 0이다.
    const bool isStopped =
        distance == 0.0 && !loop_ && (travel.endSeconds <= 0.0 || travel.endSeconds >= length);
    if (follows && deltaSeconds > 0.0 && !isStopped) {
        speed_ = distance / deltaSeconds;
    } else if (!follows || !hasSpeed_) {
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
    return AnimationRemainingTime::At(travel_.endSeconds / length, speed_ / length, travel_.loops);
}

} // namespace rocks
