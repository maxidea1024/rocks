#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Abilities/Tasks/WaitTagCountTask.h>
#include <World/World.h>

namespace rocks {

WaitTagCountTask::WaitTagCountTask(Allocator& allocator, Callback&& function,
                                   const Options& options) noexcept
    : AbilityTask(allocator), callback_(Move(function)), options_(options) {
}

Result<void> WaitTagCountTask::Prepare() noexcept {
    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        TaskAllocator(), [this](const TagCountChange& change) noexcept {
            const uint32 count = change.now;
            (void)Notify([&]() noexcept { callback_(count); });
        });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    auto watch = AbilitySystem()->GetWorld().With<AbilitySystemComponent>(
        target.Value(), [&](AbilitySystemComponent& system) noexcept {
            return system.WatchTag(options_.tag, TagWatchKind::Count, Move(function.Value()));
        });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

void WaitTagCountTask::OnDestroy(bool ownerFinished) noexcept {
    AbilityTask::OnDestroy(ownerFinished);
    watch_.Reset();
}

} // namespace rocks
