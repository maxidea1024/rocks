#include "WatchFromTask.h"

#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/Tasks/WaitEffectRemovedTask.h>

namespace rocks {

WaitEffectRemovedTask::WaitEffectRemovedTask(Allocator& allocator, Callback&& function,
                                             const AbilityEffectHandle& effect) noexcept
    : AbilityTask(allocator), callback_(Move(function)), effect_(effect) {
}

Result<void> WaitEffectRemovedTask::Prepare() noexcept {
    if (effect_.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    World& world = AbilitySystem()->GetWorld();
    bool attached = false;
    (void)world.With<AbilitySystemComponent>(effect_.Component(),
                                             [&](const AbilitySystemComponent& system) noexcept {
                                                 attached = system.HasEffect(effect_);
                                             });
    if (!attached) {
        return Result<void>::Success();
    }

    auto watch = detail::WatchFromTask<AbilitySystemComponent::EffectWatcher>(
        world, effect_.Component(), TaskAllocator(),
        [this](const AbilityEffectEvent& event) noexcept {
            if (event.kind == AbilityEffectEventKind::Removed) {
                Finish(event.removal);
            }
        },
        [this](AbilitySystemComponent& system, auto&& function) noexcept {
            return system.WatchEffect(effect_, Move(function));
        });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

void WaitEffectRemovedTask::Activate() noexcept {
    AbilityTask::Activate();
    if (!watch_.IsValid()) {
        Finish(AbilityEffectRemoval::None);
    }
}

void WaitEffectRemovedTask::Finish(AbilityEffectRemoval removal) noexcept {
    const SharedPtr<GameplayTask> hold = SharedFromThis();
    watch_.Reset();
    (void)Notify([&]() noexcept { callback_(removal); });
    EndTask();
}

void WaitEffectRemovedTask::OnDestroy(bool ownerFinished) noexcept {
    AbilityTask::OnDestroy(ownerFinished);
    watch_.Reset();
}

} // namespace rocks
