#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/Tasks/RepeatTask.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

RepeatTask::RepeatTask(Allocator& allocator, Callback&& function, const Options& options) noexcept
    : AbilityTask(allocator), callback_(Move(function)), options_(options) {
}

Result<void> RepeatTask::Prepare() noexcept {
    if (options_.count == 0 || !math::IsFinite(options_.interval) ||
        options_.interval < AbilityMinimumSeconds) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 자리를 미리 얻어 두면 도는 동안에는 실패하지 않는다.
    start_ = Now();
    return SetTimerAt(start_ + options_.interval);
}

void RepeatTask::Activate() noexcept {
    AbilityTask::Activate();
    Step();
}

void RepeatTask::OnTimer() noexcept {
    Step();
}

void RepeatTask::Step() noexcept {
    const RepeatStep step{done_, done_ + 1 == options_.count};
    ++done_;
    // 함수가 이 task를 끝내면 정한 때도 함께 지워진다.
    if (!step.isLast) {
        (void)SetTimerAt(start_ + static_cast<double>(options_.interval) * done_);
    }

    (void)Notify([&]() noexcept { callback_(step); });
    if (step.isLast) {
        EndTask();
    }
}

} // namespace rocks
