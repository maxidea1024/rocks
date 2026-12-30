#include <DedicatedServer/ServerFramePacer.h>

namespace rocks {
namespace {

constexpr uint64 PacerSecond = 1'000'000'000;

} // namespace

ServerFramePacer::ServerFramePacer(uint32 framesPerSecond, uint32 maxCatchUpFrames) noexcept
    : framesPerSecond_(framesPerSecond == 0                   ? 1
                       : framesPerSecond > MaxFramesPerSecond ? MaxFramesPerSecond
                                                              : framesPerSecond),
      maxCatchUpFrames_(maxCatchUpFrames == 0 ? 1 : maxCatchUpFrames) {
}

uint64 ServerFramePacer::OffsetOf(uint64 frame) const noexcept {
    // 초와 나머지를 나눠 곱해 오래 돌아도 넘치지 않는다.
    return frame / framesPerSecond_ * PacerSecond +
           frame % framesPerSecond_ * PacerSecond / framesPerSecond_;
}

uint64 ServerFramePacer::LastDueFrame(uint64 elapsed) const noexcept {
    // OffsetOf(frame) <= elapsed인 가장 큰 frame이다. OffsetOf가 내림이므로
    // frame * 1초 / rate < elapsed + 1과 같다.
    return elapsed / PacerSecond * framesPerSecond_ +
           ((elapsed % PacerSecond + 1) * framesPerSecond_ - 1) / PacerSecond;
}

ServerFramePlan ServerFramePacer::PlanFrame(uint64 now) noexcept {
    ServerFramePlan plan;
    if (!started_) {
        started_ = true;
        origin_ = now;
        nextFrame_ = 1;
        return plan;
    }

    const uint64 elapsed = now > origin_ ? now - origin_ : 0;
    const uint64 due = OffsetOf(nextFrame_);
    if (elapsed < due) {
        plan.waitNanoseconds = due - elapsed;
    } else {
        const uint64 pending = LastDueFrame(elapsed) - nextFrame_ + 1;
        if (pending > maxCatchUpFrames_) {
            plan.droppedFrames = pending - maxCatchUpFrames_;
            nextFrame_ += plan.droppedFrames;
        }
    }

    ++nextFrame_;
    return plan;
}

} // namespace rocks
