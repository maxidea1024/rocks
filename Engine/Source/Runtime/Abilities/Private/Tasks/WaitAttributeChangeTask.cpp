#include "WatchAttributeFromTask.h"

#include <Abilities/Tasks/WaitAttributeChangeTask.h>

namespace rocks {

WaitAttributeChangeTask::WaitAttributeChangeTask(Allocator& allocator, Callback&& function,
                                                 const Options& options) noexcept
    : AbilityWatchTask(allocator, Move(function), options.once), options_(options) {
}

Result<void> WaitAttributeChangeTask::Prepare() noexcept {
    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    auto watch = detail::WatchAttributeFromTask(
        AbilitySystem()->GetWorld(), target.Value(), TaskAllocator(), options_.attribute,
        [this](const AttributeChange& change) noexcept { Hear(change); });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

} // namespace rocks
