#include "../AvatarMovement.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Tasks/WaitMovementModeTask.h>
#include <Base/InitializerList.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Character.h>
#include <World/World.h>

namespace rocks {

WaitMovementModeTask::WaitMovementModeTask(Allocator& allocator, Callback&& function,
                                           const Options& options) noexcept
    : AbilityTask(allocator), callback_(Move(function)), options_(options) {
}

Result<void> WaitMovementModeTask::Prepare() noexcept {
    const AbilitySystemComponent& abilities = *AbilitySystem();
    World& world = abilities.GetWorld();
    character_ = abilities.AvatarActor();
    const auto mode =
        detail::CurrentMovementMode(world, detail::CharacterMovementOf(world, character_));
    if (!mode.HasValue()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    last_ = mode.Value();
    // 시작하지 못한 task의 등록은 Character가 사라질 때까지 남는다.
    const WeakPtr<GameplayTask> weak(SharedFromThis());
    const auto subscription = world.With<Character>(character_, [&](Character& value) noexcept {
        return value.movementModeChanged.TryAddLambda([this, weak](MovementMode, uint8) noexcept {
            if (const SharedPtr<GameplayTask> hold = weak.Lock()) {
                OnChange();
            }
        });
    });
    if (!subscription) {
        return Result<void>::Failure(subscription.Error());
    }

    subscription_ = subscription.Value();
    return Result<void>::Success();
}

void WaitMovementModeTask::OnChange() noexcept {
    if (IsFinished() || closed_) {
        return;
    }

    // 앞서 들은 쪽이 또 바꿨으면 알림의 값은 지난 것이고, 새 변화를 먼저 들었다.
    World& world = GetWorld();
    const auto mode =
        detail::CurrentMovementMode(world, detail::CharacterMovementOf(world, character_));
    if (!mode.HasValue()) {
        return;
    }

    MovementModeChange change = mode.Value();
    if (change.now == last_.now && change.nowCustom == last_.nowCustom) {
        return;
    }

    change.previous = last_.now;
    change.previousCustom = last_.nowCustom;
    last_ = change;
    if (options_.mode.HasValue() && options_.mode.Value() != change.now) {
        return;
    }

    closed_ = options_.once;
    const bool told = Notify([&]() noexcept { callback_(change); });
    closed_ = closed_ && told;
    if (closed_) {
        EndTask();
    }
}

void WaitMovementModeTask::OnDestroy(bool ownerFinished) noexcept {
    World& world = GetWorld();
    AbilityTask::OnDestroy(ownerFinished);
    (void)world.With<Character>(character_, [this](Character& value) noexcept {
        (void)value.movementModeChanged.Remove(subscription_);
    });
}

} // namespace rocks
