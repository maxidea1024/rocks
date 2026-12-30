#include "WatchFromTask.h"

#include <Abilities/Tasks/WaitEventTask.h>

namespace rocks {

WaitEventTask::WaitEventTask(Allocator& allocator, Callback&& function,
                             const Options& options) noexcept
    : AbilityWatchTask(allocator, Move(function), options.once), options_(options) {
}

Result<void> WaitEventTask::Prepare() noexcept {
    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    auto watch = detail::WatchFromTask<AbilitySystemComponent::EventWatcher>(
        AbilitySystem()->GetWorld(), target.Value(), TaskAllocator(),
        [this](const AbilityEventData& event) noexcept { Hear(event); },
        [this](AbilitySystemComponent& system, auto&& function) noexcept {
            return system.WatchEvents(options_.tag, Move(function), options_.exact);
        });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

} // namespace rocks
