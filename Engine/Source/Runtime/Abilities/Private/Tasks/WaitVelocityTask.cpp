#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Tasks/WaitVelocityTask.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/World.h>

namespace rocks {

WaitVelocityTask::WaitVelocityTask(Allocator& allocator, Callback&& function,
                                   const Options& options) noexcept
    : AbilityConditionTask(allocator, Move(function), options.once), options_(options) {
}

Result<void> WaitVelocityTask::Prepare() noexcept {
    const auto direction = options_.direction.TryNormalize();
    if (!direction || !math::IsFinite(options_.minimumSpeed)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    options_.direction = direction.Value();
    const AbilitySystemComponent& abilities = *AbilitySystem();
    movement_ = abilities.GetWorld().FindComponent<MovementComponent>(abilities.AvatarActor());
    if (movement_.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return SetTimer(0.0);
}

void WaitVelocityTask::OnTimer() noexcept {
    if (!ReadSpeed(GetWorld()).HasValue()) {
        EndTask();
        return;
    }

    Review();
    if (!IsFinished()) {
        (void)SetTimer(0.0);
    }
}

bool WaitVelocityTask::Holds() const noexcept {
    const Optional<double> speed = ReadSpeed(GetWorld());
    return speed.HasValue() && speed.Value() > options_.minimumSpeed;
}

Optional<double> WaitVelocityTask::ReadSpeed(World& world) const noexcept {
    const auto speed =
        world.With<MovementComponent>(movement_, [this](const MovementComponent& value) noexcept {
            return Dot(value.Velocity(), options_.direction);
        });
    return speed ? Optional<double>(speed.Value()) : Optional<double>();
}

} // namespace rocks
