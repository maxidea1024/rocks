#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Gameplay/Components/FloatingVelocity.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.h>

namespace rocks {

namespace {

bool IsFasterThan(const Vec3d& velocity, double maxSpeed) noexcept {
    return velocity.LengthSquared() > maxSpeed * maxSpeed * MovementComponent::MaxSpeedSlack;
}

} // namespace

Vec3d StepFloatingVelocity(const Vec3d& velocity, const Vec3d& input,
                           const FloatingVelocityLimits& limits, double deltaSeconds) noexcept {
    // UE ApplyControlInputToVelocity(FloatingPawnMovement.cpp:105)다.
    const Vec3d control = math::ClampedToMaxSize(input, 1.0);
    const double analog = control.LengthSquared() > 0.0 ? control.Length() : 0.0;
    const double maxSpeed = math::Max(0.0, limits.maxSpeed) * analog;
    const bool isExceeding = IsFasterThan(velocity, maxSpeed);
    Vec3d next = velocity;
    if (analog > 0.0 && !isExceeding) {
        // 속도 크기를 늘리지 않고 방향을 가속보다 빨리 돌린다.
        if (next.LengthSquared() > 0.0) {
            const double turn = math::Clamp(deltaSeconds * limits.turningBoost, 0.0, 1.0);
            next = next + (control * next.Length() - next) * turn;
        }
    } else if (next.LengthSquared() > 0.0) {
        const double speed =
            math::Max(next.Length() - math::Abs(limits.deceleration) * deltaSeconds, 0.0);
        next = component_checks::SafeNormal(next) * speed;
        // 최대 속도를 넘던 중이면 제동이 최대 속도 아래로 내리지 않는다.
        if (isExceeding && next.LengthSquared() < maxSpeed * maxSpeed) {
            next = component_checks::SafeNormal(velocity) * maxSpeed;
        }
    }

    // 가속을 더하고 속도 크기를 자른다.
    const double limit = IsFasterThan(next, maxSpeed) ? next.Length() : maxSpeed;
    next = next + control * (math::Abs(limits.acceleration) * deltaSeconds);
    return math::ClampedToMaxSize(next, limit);
}

} // namespace rocks
