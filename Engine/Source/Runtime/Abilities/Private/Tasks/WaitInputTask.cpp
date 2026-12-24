#include "../AbilityInstance.h"
#include "../AbilityGrant.h"
#include "../AbilityTaskAccess.h"

#include <Abilities/Tasks/WaitInputTask.h>

namespace rocks {

WaitInputTask::WaitInputTask(Allocator& allocator, Callback&& function, Until until) noexcept
    : AbilityTask(allocator), callback_(Move(function)), until_(until) {
}

Result<void> WaitInputTask::Prepare() noexcept {
    auto function = Function<void(const detail::AbilitySignal&)>::TryCreate(
        TaskAllocator(), [this](const detail::AbilitySignal&) noexcept { Review(); });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    const detail::AbilitySignal signal = until_ == Until::Released
                                             ? detail::AbilitySignal::InputReleased
                                             : detail::AbilitySignal::InputPressed;
    auto watch = detail::AbilityTaskAccess::Instance(*this)->signals.Add(
        detail::AbilitySignalKey{.signal = signal}, Move(function.Value()));
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    start_ = Now();
    return Result<void>::Success();
}

void WaitInputTask::Activate() noexcept {
    AbilityTask::Activate();
    if (until_ != Until::Pressed) {
        Review();
    }
}

void WaitInputTask::Review() noexcept {
    // 능력의 함수가 그 사이에 또 누르거나 뗐을 수 있다. 누른 것은 그래도 누른 것이다.
    const SharedPtr<detail::AbilityInstance> instance = detail::AbilityTaskAccess::Instance(*this);
    if (!instance || instance->grant == nullptr ||
        (until_ != Until::Pressed && instance->grant->inputPressed != (until_ == Until::Held))) {
        return;
    }

    const SharedPtr<GameplayTask> hold = SharedFromThis();
    watch_.Reset();
    const double waited = Now() - start_;
    (void)Notify([&]() noexcept { callback_(waited); });
    EndTask();
}

void WaitInputTask::OnDestroy(bool ownerFinished) noexcept {
    AbilityTask::OnDestroy(ownerFinished);
    watch_.Reset();
}

} // namespace rocks
