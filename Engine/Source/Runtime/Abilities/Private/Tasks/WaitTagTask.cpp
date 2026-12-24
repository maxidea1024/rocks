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

    system_ = target.Value();
    auto function = AbilitySystemComponent::TagWatcher::TryCreate(
        TaskAllocator(), [this](const TagCountChange&) noexcept { Review(); });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    auto watch = AbilitySystem()->GetWorld().With<AbilitySystemComponent>(
        system_, [&](AbilitySystemComponent& system) noexcept {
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
    // 태그의 알림을 받을 때는 그 뒤에 또 바뀌었을 수 있다. 지금 가진 것을 본다.
    const auto count = GetWorld().With<AbilitySystemComponent>(
        system_, [this](const AbilitySystemComponent& system) noexcept {
            return system.TagCount(options_.tag);
        });
    return count && (count.Value() != 0) == (options_.until == Until::Present);
}

} // namespace rocks
