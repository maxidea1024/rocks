#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/TagCountChange.h>
#include <Abilities/TagWatchKind.h>
#include <Abilities/Tasks/WaitTagTask.h>
#include <World/World.h>

namespace rocks {

WaitTagTask::WaitTagTask(Allocator& allocator, Callback&& function, const Options& options) noexcept
    : AbilityConditionTask(allocator, Move(function), options.once), options_(options) {
}

Result<void> WaitTagTask::Prepare() noexcept {
    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        TaskAllocator(), [this](const TagCountChange& change) noexcept {
            present_ = change.now != 0;
            Review();
        });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    auto watch = AbilitySystem()->GetWorld().With<AbilitySystemComponent>(
        target.Value(), [&](AbilitySystemComponent& system) noexcept {
            present_ = system.TagCount(options_.tag) != 0;
            return system.WatchTag(options_.tag, TagWatchKind::Presence, Move(function.Value()));
        });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

void WaitTagTask::OnDestroy(bool ownerFinished) noexcept {
    AbilityConditionTask::OnDestroy(ownerFinished);
    watch_.Reset();
}

bool WaitTagTask::Holds() const noexcept {
    return present_ == (options_.until == Until::Present);
}

} // namespace rocks
