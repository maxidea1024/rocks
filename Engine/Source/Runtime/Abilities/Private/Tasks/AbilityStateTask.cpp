#include "../AbilityInstance.h"
#include "../AbilityList.h"
#include "../AbilityTaskAccess.h"

#include <Abilities/Tasks/AbilityStateTask.h>

namespace rocks {

AbilityStateTask::AbilityStateTask(Allocator& allocator, Callback&& function,
                                   const Options& options) noexcept
    : AbilityTask(allocator), callback_(Move(function)), options_(options) {
}

Result<void> AbilityStateTask::Prepare() noexcept {
    if (options_.name.IsNone()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto function = Function<void(const detail::AbilitySignal&)>::TryCreate(
        TaskAllocator(), [this](const detail::AbilitySignal&) noexcept { Finish(); });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    auto watch = detail::AbilityTaskAccess::Instance(*this)->signals.Add(
        detail::AbilitySignalKey{detail::AbilitySignal::EndState, options_.name, this},
        Move(function.Value()));
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

void AbilityStateTask::Activate() noexcept {
    AbilityTask::Activate();
    if (options_.endCurrent) {
        const SharedPtr<detail::AbilityInstance> instance =
            detail::AbilityTaskAccess::Instance(*this);
        (void)detail::AbilityList::SignalEndState(*instance, Name{}, this);
    }
}

void AbilityStateTask::Finish() noexcept {
    const SharedPtr<GameplayTask> hold = SharedFromThis();
    told_ = true;
    watch_.Reset();
    (void)Notify([this]() noexcept { callback_(AbilityStateEnd::Ended); });
    EndTask();
}

void AbilityStateTask::OnDestroy(bool ownerFinished) noexcept {
    if (ownerFinished && !told_) {
        told_ = true;
        watch_.Reset();
        (void)NotifyEnding([this]() noexcept {
            callback_(IsAbilityCancelled() ? AbilityStateEnd::Interrupted : AbilityStateEnd::Ended);
        });
        if (IsFinished()) {
            // 함수가 이 task의 EndTask를 불렀다.
            return;
        }
    }

    AbilityTask::OnDestroy(ownerFinished);
    watch_.Reset();
}

} // namespace rocks
