#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Tasks/WaitEventTask.h>
#include <World/World.h>

namespace rocks {

WaitEventTask::WaitEventTask(Allocator& allocator, Callback&& function,
                             const Options& options) noexcept
    : AbilityTask(allocator), callback_(Move(function)), options_(options) {
}

Result<void> WaitEventTask::Prepare() noexcept {
    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    auto function = AbilitySystemComponent::EventWatcher::TryCreate(
        TaskAllocator(), [this](const AbilityEventData& event) noexcept { OnEvent(event); });
    if (!function) {
        return Result<void>::Failure(function.Error());
    }

    auto watch = AbilitySystem()->GetWorld().With<AbilitySystemComponent>(
        target.Value(), [&](AbilitySystemComponent& system) noexcept {
            return system.WatchEvents(options_.tag, Move(function.Value()), options_.exact);
        });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

void WaitEventTask::OnDestroy(bool ownerFinished) noexcept {
    AbilityTask::OnDestroy(ownerFinished);
    watch_.Reset();
}

void WaitEventTask::OnEvent(const AbilityEventData& event) noexcept {
    const SharedPtr<GameplayTask> hold = SharedFromThis();
    if (options_.once) {
        // 함수가 같은 이벤트를 또 보내도 한 번만 듣는다.
        watch_.Reset();
    }

    (void)Notify([&]() noexcept { callback_(event); });
    if (options_.once) {
        EndTask();
    }
}

} // namespace rocks
