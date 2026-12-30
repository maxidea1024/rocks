#include "CharacterMovementInternal.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Math/VolumeShape.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Physics/PhysicsVolume.generated.h>
#include <World/Physics/PhysicsVolume.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/SceneComponent.generated.h>

// CharacterMovementComponent 헤엄이다(Docs/Design/EngineRuntime 35.14절 — UE
// CharacterMovementComponent.cpp ImmersionDepth·PhysSwimming·StartSwimming·Swim·FindWaterLine·
// PhysicsVolumeChanged·ShouldJumpOutOfWater·CheckWaterJump).
namespace rocks {

namespace {

// UE PhysSwimming의 계단 오르기 조건(닿은 면이 거의 수직, 위아래 이동 비율 범위 — PhysFlying과
// 같은 값)이다.
constexpr double SwimStepNormalZ = 0.2;
constexpr double SwimStepMaxUpDown = 0.5;
constexpr double SwimStepMinUpDown = -0.2;
// UE PhysSwimming: 계단을 오르는 동안 물을 떠날 수 있어 위로 가는 속도를 잠시 둔다(UE HACK 값 1).
constexpr double SwimStepUpVelocityZ = 1.0;

} // namespace

double CharacterMovementComponent::ImmersionDepth() const noexcept {
    // UE ImmersionDepth(CMC:3807). 볼륨 line trace(UE LineTraceComponent)는 영역 형상 선분
    // 진입이다(35.15절 3).
    if (CharacterOwner().IsNull() || !HasWorld()) {
        return 0.0;
    }

    World& world = GetWorld();
    const ObjectHandle volume = PhysicsVolumeHandle();
    if (!ResolvePhysicsVolume(world, volume).waterVolume) {
        return 0.0;
    }

    double radius = 0.0;
    double halfHeight = 0.0;
    (void)CapsuleSize(radius, halfHeight);
    if (halfHeight == 0.0 || settings_.buoyancy == 0.0) {
        return 1.0;
    }

    auto root =
        world.With<Actor>(volume, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return 1.0;
    }

    auto shape = world.With<ShapeComponent>(
        root.Value(), [](ShapeComponent& value) noexcept { return value.TryWorldVolumeShape(); });
    if (!shape) {
        // UE: brush가 없으면 hit 없음(time 1)이다.
        return 1.0;
    }

    const Vec3d location = UpdatedLocation();
    const Vec3d up = -gravityDirection_ * halfHeight;
    auto entry = TrySegmentEntry(shape.Value(), location + up, location - up);
    if (!entry || !entry.Value().hit || entry.Value().time >= 1.0) {
        return 1.0;
    }

    return 1.0 - entry.Value().time;
}

void CharacterMovementComponent::HandleSwimmingWallHit(const HitResult&, double) noexcept {
    // UE HandleSwimmingWallHit: 기본 응답은 없다.
}

void CharacterMovementComponent::PhysSwimming(double deltaSeconds, int32 iterations) noexcept {
    // UE PhysSwimming(CMC:4605).
    if (deltaSeconds < MinTickTime) {
        return;
    }

    const double depth = ImmersionDepth();
    const double netBuoyancy = settings_.buoyancy * depth;
    const double originalAccelZ = GravitySpaceZ(acceleration_);
    bool limitedUpAccel = false;
    const double upLimit = SwimUpVelocityFraction * settings_.maxSwimSpeed;
    if (!hasRootMotion_ && GravitySpaceZ(velocity_) > upLimit && netBuoyancy != 0.0) {
        // 물 밖으로 향하는 위 속도를 줄인다.
        SetGravitySpaceZ(velocity_, math::Max(upLimit, GravitySpaceZ(velocity_) * depth * depth));
    } else if (depth < SwimLimitedUpAccelDepth) {
        limitedUpAccel = originalAccelZ > 0.0;
        SetGravitySpaceZ(acceleration_, math::Min(SwimLimitedUpAccelZ, originalAccelZ));
    }

    ++iterations;
    Vec3d oldLocation = UpdatedLocation();
    justTeleported_ = false;
    if (!hasRootMotion_) {
        const double friction = FluidFrictionScale * PhysicsVolumeValues().fluidFriction * depth;
        CalcVelocity(deltaSeconds, friction, true, MaxBrakingDeceleration());
        velocity_ =
            velocity_ - gravityDirection_ * (GravityZ() * deltaSeconds * (1.0 - netBuoyancy));
    }

    ApplyRootMotionToVelocity();
    Vec3d adjusted = velocity_ * deltaSeconds;
    HitResult hit;
    const double remainingTime = deltaSeconds * Swim(adjusted, hit);
    // 물을 떠났으면 OnPhysicsVolumeChanged가 모드를 바꿨다.
    if (!IsSwimming()) {
        StartNewPhysics(remainingTime, iterations);
        return;
    }

    if (hit.time < 1.0 && !CharacterOwner().IsNull()) {
        HandleSwimmingWallHit(hit, deltaSeconds);
        if (limitedUpAccel && GravitySpaceZ(velocity_) >= 0.0) {
            // 수면에서 장애물에 막히면 위로 가게 둔다.
            velocity_ = velocity_ - gravityDirection_ * (originalAccelZ * deltaSeconds);
            adjusted = velocity_ * ((1.0 - hit.time) * deltaSeconds);
            (void)Swim(adjusted, hit);
            if (!IsSwimming()) {
                StartNewPhysics(remainingTime, iterations);
                return;
            }
        }

        const Vec3d velocityDir = component_checks::SafeNormal(velocity_);
        const double upDown = Dot(velocityDir, gravityDirection_);
        bool steppedUp = false;
        if (math::Abs(GravitySpaceZ(hit.impactNormal)) < SwimStepNormalZ &&
            upDown < SwimStepMaxUpDown && upDown > SwimStepMinUpDown && CanStepUp(hit)) {
            const double stepZ = GravitySpaceZ(UpdatedLocation());
            const Vec3d realVelocity = velocity_;
            SetGravitySpaceZ(velocity_, SwimStepUpVelocityZ);
            steppedUp = StepUp(gravityDirection_, adjusted * (1.0 - hit.time), hit, nullptr);
            if (steppedUp) {
                if (!IsSwimming()) {
                    StartNewPhysics(remainingTime, iterations);
                    return;
                }

                // 오른 높이를 속도에 넣지 않게 옛 위치를 같이 올린다.
                const double locationZ =
                    GravitySpaceZ(UpdatedLocation()) + (GravitySpaceZ(oldLocation) - stepZ);
                SetGravitySpaceZ(oldLocation, locationZ);
            }

            velocity_ = realVelocity;
        }

        if (!steppedUp) {
            HandleImpact(hit, deltaSeconds, adjusted);
            (void)SlideAlongSurface(adjusted, 1.0 - hit.time, hit.normal, hit, true);
        }
    }

    const double movedTime = deltaSeconds - remainingTime;
    if (!hasRootMotion_ && !justTeleported_ && movedTime > KindaSmallNumber &&
        !CharacterOwner().IsNull()) {
        // 물 밖으로 뛰는 중이면 위 속도는 그대로 둔다.
        const bool waterJump = !PhysicsVolumeValues().waterVolume;
        const double velocityZ = GravitySpaceZ(velocity_);
        velocity_ = (UpdatedLocation() - oldLocation) * (1.0 / movedTime);
        if (waterJump) {
            SetGravitySpaceZ(velocity_, velocityZ);
        }
    }

    if (!PhysicsVolumeValues().waterVolume && IsSwimming()) {
        // 볼륨 변경 통지가 모드를 바꾸지 않았으면 떨어진다.
        SetMovementMode(MovementMode::Falling);
    }

    if (!IsSwimming()) {
        StartNewPhysics(remainingTime, iterations);
    }
}

void CharacterMovementComponent::StartSwimming(const Vec3d& oldLocation, const Vec3d& oldVelocity,
                                               double timeTick, double remainingTime,
                                               int32 iterations) noexcept {
    // UE StartSwimming(CMC:4725).
    if (remainingTime < MinTickTime || timeTick < MinTickTime) {
        return;
    }

    if (!hasRootMotion_ && !justTeleported_) {
        // 평균 속도의 두 배 − 옛 속도가 끝 속도다(등가속).
        velocity_ = (UpdatedLocation() - oldLocation) * (1.0 / timeTick);
        velocity_ = velocity_ * 2.0 - oldVelocity;
        velocity_ = math::ClampedToMaxSize(velocity_, PhysicsVolumeValues().terminalVelocity);
    }

    const Vec3d location = UpdatedLocation();
    const Vec3d end = FindWaterLine(location, oldLocation);
    if (!(end == location)) {
        const double actualDist = (location - oldLocation).Length();
        if (actualDist > KindaSmallNumber) {
            remainingTime += timeTick * (end - location).Length() / actualDist;
        }

        (void)MoveUpdatedComponent(end - location, UpdatedRotation(), true, nullptr,
                                   TeleportMode::None);
    }

    const double velocityZ = GravitySpaceZ(velocity_);
    if (!hasRootMotion_ && velocityZ > 2.0 * SwimBobSpeed && velocityZ < 0.0) {
        // 물에 떨어진 직후 출렁임을 부드럽게 한다.
        SetGravitySpaceZ(velocity_, SwimBobSpeed - ProjectToGravityFloor(velocity_).Length() *
                                                       SwimBobHorizontalFactor);
    }

    if (remainingTime >= MinTickTime && iterations < settings_.maxSimulationIterations) {
        PhysSwimming(remainingTime, iterations);
    }
}

double CharacterMovementComponent::Swim(const Vec3d& delta, HitResult& hit) noexcept {
    // UE Swim(CMC:4761).
    const Vec3d start = UpdatedLocation();
    double airTime = 0.0;
    (void)SafeMoveUpdatedComponent(delta, UpdatedRotation(), true, hit, TeleportMode::None);
    if (!PhysicsVolumeValues().waterVolume) {
        // 물을 떠났다 — 수면으로 되돌린다.
        const Vec3d location = UpdatedLocation();
        const Vec3d end = FindWaterLine(start, location);
        const double desiredDist = delta.Length();
        if (!(end == location) && desiredDist > KindaSmallNumber) {
            airTime = (end - location).Length() / desiredDist;
            if (Dot(location - start, end - location) > 0.0) {
                airTime = 0.0;
            }

            (void)SafeMoveUpdatedComponent(end - location, UpdatedRotation(), true, hit,
                                           TeleportMode::None);
        }
    }

    return airTime;
}

Vec3d CharacterMovementComponent::FindWaterLine(const Vec3d& inWater,
                                                const Vec3d& outOfWater) noexcept {
    // UE FindWaterLine(CMC:4784): 물 밖 → 물 안 line trace(대상 object type 채널, 기본 응답 Block,
    // 소유 Actor 제외)에서 world geometry가 아닌 물 볼륨의 첫 hit다.
    Vec3d result = outOfWater;
    if (CharacterOwner().IsNull() || UpdatedComponent().IsNull() || !HasWorld()) {
        return result;
    }

    World& world = GetWorld();
    auto channel = world.With<PrimitiveComponent>(
        UpdatedComponent(), [](PrimitiveComponent& primitive) noexcept {
            auto collision = primitive.TryResolveCollision();
            return collision ? collision.Value().objectType : CollisionChannel::Pawn;
        });
    if (!channel) {
        return result;
    }

    const ObjectHandle owner = CharacterOwner();
    QueryParams params;
    params.ignoreActors = Span<const ObjectHandle>(&owner, 1);
    if (!LineTraceAll(world, outOfWater, inWater, QueryFilter::ByChannel(channel.Value()), params,
                      waterLineHits_)) {
        return result;
    }

    const ObjectHandle current = PhysicsVolumeHandle();
    for (const HitResult& check : waterLineHits_) {
        if (check.component.IsNull() || check.actor.IsNull() || check.actor == owner) {
            continue;
        }

        // UE IsWorldGeometry: Movable이 아니고 object type이 WorldStatic이다.
        auto worldGeometry = world.With<PrimitiveComponent>(
            check.component, [](PrimitiveComponent& primitive) noexcept {
                auto collision = primitive.TryResolveCollision();
                return primitive.Mobility() != ComponentMobility::Movable && collision &&
                       collision.Value().objectType == CollisionChannel::WorldStatic;
            });
        if (!worldGeometry || worldGeometry.Value()) {
            continue;
        }

        auto water = world.With<PhysicsVolume>(
            check.actor, [](PhysicsVolume& volume) noexcept { return volume.IsWaterVolume(); });
        if (water && water.Value()) {
            const Vec3d direction = component_checks::SafeNormal(inWater - outOfWater);
            result = check.location;
            result = check.actor == current ? result + direction * WaterLineNudge
                                            : result - direction * WaterLineNudge;
            break;
        }
    }

    return result;
}

void CharacterMovementComponent::OnPhysicsVolumeChanged(ObjectHandle newVolume) noexcept {
    // UE PhysicsVolumeChanged(CMC:6764).
    if (!HasValidData()) {
        return;
    }

    const PhysicsVolumeProperties volume = ResolvePhysicsVolume(GetWorld(), newVolume);
    if (!newVolume.IsNull() && volume.waterVolume) {
        // 못 헤엄치면 경로 추종을 멈추는 일(UE OnUnableToMove)은 내비(CR30)다.
        if (CanEverSwim() && !IsSwimming()) {
            SetMovementMode(MovementMode::Swimming);
        }
    } else if (IsSwimming()) {
        // 물을 떠났다 — 위를 보며 올라가면 물 밖으로 뛸지 본다.
        SetMovementMode(MovementMode::Falling);
        Vec3d jumpDir;
        Vec3d wallNormal;
        if (GravitySpaceZ(acceleration_) > 0.0 && ShouldJumpOutOfWater(jumpDir) &&
            Dot(jumpDir, acceleration_) > 0.0 && CheckWaterJump(jumpDir, wallNormal)) {
            JumpOutOfWater(wallNormal);
            SetGravitySpaceZ(velocity_, settings_.outOfWaterZ);
        }
    }
}

bool CharacterMovementComponent::ShouldJumpOutOfWater(Vec3d& jumpDir) noexcept {
    // UE ShouldJumpOutOfWater(CMC:6804).
    const ObjectHandle controller = ControllerHandle();
    if (controller.IsNull() || !HasWorld()) {
        return false;
    }

    auto rotation = GetWorld().With<Controller>(
        controller, [](Controller& value) noexcept { return value.ControlRotation(); });
    if (!rotation) {
        return false;
    }

    if (GravitySpaceZ(velocity_) > 0.0 && rotation.Value().pitch > settings_.jumpOutOfWaterPitch) {
        jumpDir = rotation.Value().Vector();
        return true;
    }

    return false;
}

void CharacterMovementComponent::JumpOutOfWater(const Vec3d&) noexcept {
    // UE JumpOutOfWater: 기본 응답은 없다(속도는 OnPhysicsVolumeChanged가 정한다).
}

bool CharacterMovementComponent::CheckWaterJump(const Vec3d& checkPoint,
                                                Vec3d& wallNormal) noexcept {
    // UE CheckWaterJump(CMC:6825): 앞(1.2 × 반지름)에 Pawn이 아닌 벽이 있고, 물 밖 계단 높이 위에서
    // 벽 쪽 3.2 × 반지름까지 막히지 않거나 걸을 수 있는 면이면 뛸 수 있다.
    if (!HasValidData()) {
        return false;
    }

    double radius = 0.0;
    double halfHeight = 0.0;
    if (!CapsuleSize(radius, halfHeight)) {
        return false;
    }

    const Vec3d direction = component_checks::SafeNormal(ProjectToGravityFloor(checkPoint));
    const Vec3d location = UpdatedLocation();
    const Vec3d wallCheck = location + direction * (WaterJumpWallDistanceScale * radius);
    HitResult hitInfo;
    if (!SweepCapsule(location, wallCheck, worldToGravity_, PawnCapsuleShape(), hitInfo)) {
        return false;
    }

    const bool hitPawn =
        !hitInfo.actor.IsNull() &&
        static_cast<bool>(GetWorld().With<Pawn>(hitInfo.actor, [](Pawn&) noexcept {}));
    if (hitPawn) {
        return false;
    }

    wallNormal = -hitInfo.impactNormal;
    const Vec3d start = location - gravityDirection_ * settings_.maxOutOfWaterStepHeight;
    const Vec3d end = start + wallNormal * (WaterJumpCheckDistanceScale * radius);
    HitResult ledge;
    return !LineTraceFloor(start, end, ledge) || IsWalkable(ledge);
}

} // namespace rocks
