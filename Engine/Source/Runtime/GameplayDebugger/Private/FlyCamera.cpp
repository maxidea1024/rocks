#include "FlyCamera.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Gameplay/Components/FloatingVelocity.h>
#include <Gameplay/Components/SpectatorPawnMovement.h>

namespace rocks::detail {

namespace {

FloatingVelocityLimits ScaledLimits(double scale) noexcept {
    FloatingVelocityLimits limits;
    limits.maxSpeed = SpectatorPawnMovement::DefaultMaxSpeed * scale;
    limits.acceleration = SpectatorPawnMovement::DefaultAcceleration * scale;
    limits.deceleration = SpectatorPawnMovement::DefaultSpectatorDeceleration * scale;
    limits.turningBoost = SpectatorPawnMovement::DefaultTurningBoost;
    return limits;
}

} // namespace

void FlyCamera::Place(const Vec3d& location, const Rotator<double>& rotation, double fov) noexcept {
    *this = FlyCamera();
    location_ = location;
    fov_ = math::Clamp(fov, MinFov, MaxFov);
    rotation_ = Rotator<double>(rotation.pitch, rotation.yaw, 0.0);
    Turn(0.0, 0.0);
}

void FlyCamera::StartOrbit(const Vec3d& center) noexcept {
    const Vec3d offset = center - location_;
    const double distance = offset.Length();
    if (distance >= MinOrbitRadius) {
        rotation_ = math::ToOrientationRotator(offset);
    }

    isOrbiting_ = true;
    orbitCenter_ = center;
    orbitRadius_ = math::Max(distance, MinOrbitRadius);
    velocity_ = {};
    Orbit({}, 0.0);
}

void FlyCamera::MoveOrbitCenter(const Vec3d& center) noexcept {
    orbitCenter_ = center;
}

void FlyCamera::StopOrbit() noexcept {
    isOrbiting_ = false;
    velocity_ = {};
}

void FlyCamera::Move(const FlyCameraInput& input, double deltaSeconds) noexcept {
    const double step = math::Clamp(deltaSeconds, 0.0, MaxStepSeconds);
    speedScale_ = math::Clamp(speedScale_ + input.speedSteps * SpeedStep, SpeedStep, MaxSpeedScale);
    fov_ = math::Clamp(fov_ + input.fovDegrees + input.fovRate * step, MinFov, MaxFov);
    Turn(input.yawDegrees + input.yawRate * step, input.pitchDegrees + input.pitchRate * step);
    if (isOrbiting_) {
        Orbit(input.move, step);
    } else {
        Fly(input.move, step);
    }
}

void FlyCamera::Turn(double yaw, double pitch) noexcept {
    const double limit = isOrbiting_ ? MaxOrbitPitch : MaxPitch;
    const double current = Rotator<double>::NormalizeAxis(rotation_.pitch);
    rotation_.pitch = math::Clamp(current + pitch, -limit, limit);
    rotation_.yaw = Rotator<double>::NormalizeAxis(rotation_.yaw + yaw);
}

void FlyCamera::Fly(const Vec3d& move, double deltaSeconds) noexcept {
    const Vec3d right = Rotator<double>(0.0, rotation_.yaw, 0.0).RotateVector(Vec3d::Right());
    const Vec3d direction = rotation_.Vector() * move.x + right * move.y + Vec3d::Up() * move.z;
    velocity_ = StepFloatingVelocity(velocity_, direction, ScaledLimits(speedScale_), deltaSeconds);
    location_ = location_ + velocity_ * deltaSeconds;
}

void FlyCamera::Orbit(const Vec3d& move, double deltaSeconds) noexcept {
    velocity_ = StepFloatingVelocity(velocity_, move, ScaledLimits(speedScale_), deltaSeconds);
    const Vec3d moved = velocity_ * deltaSeconds;
    orbitRadius_ -= moved.x;
    if (orbitRadius_ < MinOrbitRadius) {
        orbitRadius_ = MinOrbitRadius;
        velocity_.x = 0.0;
    }

    // 옆으로 간 거리를 중심에서 본 각도로 바꾼다. 오른쪽으로 가면 왼쪽을 보고, 위로 가면 아래를
    // 본다. 피치를 가두는 것은 마지막이라 움직임이 없어도 언제나 범위 안이다.
    const double flatRadius = orbitRadius_ * math::Cos(math::DegreesToRadians(rotation_.pitch));
    Turn(-math::RadiansToDegrees(math::Atan2(moved.y, flatRadius)),
         -math::RadiansToDegrees(math::Atan2(moved.z, orbitRadius_)));
    // 끝에 닿으면 남은 속도를 버린다. 그러지 않으면 반대로 움직일 때 먼저 그 속도를 줄여야 한다.
    if (math::Abs(rotation_.pitch) >= MaxOrbitPitch && velocity_.z * rotation_.pitch < 0.0) {
        velocity_.z = 0.0;
    }

    location_ = orbitCenter_ - rotation_.Vector() * orbitRadius_;
}

} // namespace rocks::detail
