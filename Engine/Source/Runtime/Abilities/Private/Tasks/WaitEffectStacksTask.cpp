#include "WatchFromTask.h"

#include <Abilities/Tasks/WaitEffectStacksTask.h>

namespace rocks {

WaitEffectStacksTask::WaitEffectStacksTask(Allocator& allocator, Callback&& function,
                                           const AbilityEffectHandle& effect) noexcept
    : AbilityWatchTask(allocator, Move(function), false), effect_(effect) {
}

Result<void> WaitEffectStacksTask::Prepare() noexcept {
    // 컴포넌트가 떠났으면 효과도 없다.
    World& world = AbilitySystem()->GetWorld();
    const auto attached = world.With<AbilitySystemComponent>(
        effect_.Component(), [this](const AbilitySystemComponent& system) noexcept {
            return system.HasEffect(effect_);
        });
    if (!attached || !attached.Value()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto watch = detail::WatchFromTask<AbilitySystemComponent::EffectWatcher>(
        world, effect_.Component(), TaskAllocator(),
        [this](const AbilityEffectEvent& event) noexcept { OnEffect(event); },
        [this](AbilitySystemComponent& system, auto&& function) noexcept {
            return system.WatchEffect(effect_, Move(function));
        });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    return Result<void>::Success();
}

void WaitEffectStacksTask::OnEffect(const AbilityEffectEvent& event) noexcept {
    if (event.kind == AbilityEffectEventKind::StacksChanged) {
        Hear(event);
    } else if (event.kind == AbilityEffectEventKind::Removed) {
        EndTask();
    }
}

} // namespace rocks
