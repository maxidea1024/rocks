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
        TaskAllocator(), [this](const TagCountChange&) noexcept { Review(); });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    system_ = target.Value();
    auto watch = AbilitySystem()->GetWorld().With<AbilitySystemComponent>(
        system_, [&](AbilitySystemComponent& system) noexcept {
            told_ = system.TagCount(options_.tag);
            return system.WatchTag(options_.tag, TagWatchKind::Count, Move(function.Value()));
        });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

void WaitTagCountTask::Review() noexcept {
    // 시작하기 전의 변화를 이제 알릴 수도 있다. 지금 수가 아는 것과 다를 때만 부른다.
    const auto count = GetWorld().With<AbilitySystemComponent>(
        system_, [this](const AbilitySystemComponent& system) noexcept {
            return system.TagCount(options_.tag);
        });
    if (!count || count.Value() == told_) {
        return;
    }

    told_ = count.Value();
    (void)Notify([this]() noexcept { callback_(told_); });
}

void WaitTagCountTask::OnDestroy(bool ownerFinished) noexcept {
    AbilityTask::OnDestroy(ownerFinished);
    watch_.Reset();
}

} // namespace rocks
