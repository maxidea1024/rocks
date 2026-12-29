#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <TextureStreaming/DeviceMemoryBudget.h>

namespace rocks::streaming {

namespace {

constexpr uint64 Unlimited = NumericLimits<uint64>::Max();

constexpr uint64 AddSaturated(uint64 left, uint64 right) noexcept {
    return left + math::Min(right, Unlimited - left);
}

} // namespace

bool DeviceMemoryPressure::NoteFailure(uint64 liveBytes, uint32 generation) noexcept {
    const bool lowers = generation == generation_ || ceilingBytes_ == Unlimited;
    if (lowers) {
        const bool raisedTooSoon = ticksSinceRaise_ < MinWaitTicks;
        waitTicks_ = raisedTooSoon ? math::Min(waitTicks_ * 2, MaxWaitTicks) : MinWaitTicks;
        ceilingBytes_ = math::Min(ceilingBytes_, liveBytes);
        learnedBytes_ = ceilingBytes_;
        ++generation_;
    }

    ticksLeft_ = waitTicks_;
    return lowers;
}

bool DeviceMemoryPressure::Tick(const StreamingRoom& room) noexcept {
    ticksSinceRaise_ += ticksSinceRaise_ != NumericLimits<uint32>::Max() ? 1u : 0u;
    if (ceilingBytes_ == Unlimited || --ticksLeft_ != 0) {
        return false;
    }

    // 임시 상한을 아주 작게 정해도 몇십 번 안에 돌아온다.
    constexpr uint64 MinStepDivisor = 16;
    const uint64 step = math::Max(room.temporaryBytes, ceilingBytes_ / MinStepDivisor);
    ceilingBytes_ = AddSaturated(ceilingBytes_, step);
    const uint64 full = AddSaturated(room.shareBytes, room.temporaryBytes);
    const uint64 goal = full != Unlimited ? full : AddSaturated(learnedBytes_, learnedBytes_);
    if (ceilingBytes_ >= goal) {
        ceilingBytes_ = Unlimited;
    }

    ticksLeft_ = waitTicks_;
    ticksSinceRaise_ = 0;
    return true;
}

StreamingRoom DeviceMemoryPressure::Limit(const StreamingRoom& room) const noexcept {
    if (ceilingBytes_ == Unlimited) {
        return room;
    }

    // 몫만 낮추면 임시 상한을 더한 값이 실제 용량보다 커서 같은 실패를 되풀이한다.
    StreamingRoom limited;
    limited.temporaryBytes = math::Clamp(ceilingBytes_ / 4, uint64{1}, room.temporaryBytes);
    limited.shareBytes = math::Min(
        room.shareBytes, ceilingBytes_ - math::Min(ceilingBytes_, limited.temporaryBytes));
    return limited;
}

} // namespace rocks::streaming
