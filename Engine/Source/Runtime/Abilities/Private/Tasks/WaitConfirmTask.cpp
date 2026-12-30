#include "../AbilitySystemAccess.h"
#include "../AbilitySystemState.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Tasks/WaitConfirmTask.h>

namespace rocks {

WaitConfirmTask::WaitConfirmTask(Allocator& allocator, Callback&& function,
                                 const Options& options) noexcept
    : AbilityWatchTask(allocator, Move(function), true), options_(options) {
}

Result<void> WaitConfirmTask::Prepare() noexcept {
    auto function = Callback::TryCreate(
        TaskAllocator(), [this](const ConfirmAnswer& answer) noexcept { Hear(answer); });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    // 도는 능력의 컴포넌트는 World에 있다.
    auto watch = detail::AbilitySystemAccess::State(*AbilitySystem())
                     ->ConfirmWatches()
                     .Add(options_.cancelOnly, Move(function.Value()));
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

} // namespace rocks
