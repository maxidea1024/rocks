#include "CharacterMovementInternal.h"

#include <Collision/BodySettings.h>
#include <Collision/CollisionShape.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>

// CharacterMovementComponent 바닥 찾기다(Docs/Design/EngineRuntime 35.6절 — UE
// CharacterMovementComponent.cpp FindFloor·ComputeFloorDist·IsWalkable·perch·AdjustFloorHeight).
namespace rocks {

namespace {

// UE ComputeFloorDist의 capsule 축소 비율(첫 sweep 0.9, 겹침 뒤 0.1)이다.
constexpr double FloorShrinkScale = 0.9;
constexpr double FloorShrinkScaleOverlap = 0.1;
// UE FloorSweepTest의 평평한 바닥 상자 크기 비율(1/√2 근사 0.707)과 45° 회전이다.
constexpr double FlatBaseBoxScale = 0.707;
constexpr double FlatBaseBoxRotationRadians = math::Pi<double> * 0.25;
// UE ModifyWalkableFloorZ Unwalkable이 돌려주는 Z(어떤 법선보다 크다)다.
constexpr double UnwalkableFloorZ = 2.0;

// UE FWalkableSlopeOverride::ModifyWalkableFloorZ(EngineTypes.h:3791).
double ModifyWalkableFloorZ(const WalkableSlope& slope, double walkableFloorZ) noexcept {
    switch (slope.behavior) {
    case WalkableSlopeBehavior::Increase:
        return math::Min(walkableFloorZ, math::Cos(math::DegreesToRadians(math::Clamp(
                                             static_cast<double>(slope.angleDegrees), 0.0, 90.0))));
    case WalkableSlopeBehavior::Decrease:
        return math::Max(walkableFloorZ, math::Cos(math::DegreesToRadians(math::Clamp(
                                             static_cast<double>(slope.angleDegrees), 0.0, 90.0))));
    case WalkableSlopeBehavior::Unwalkable:
        return UnwalkableFloorZ;
    case WalkableSlopeBehavior::Default:
    default:
        return walkableFloorZ;
    }
}

} // namespace

bool CharacterMovementComponent::IsWalkable(const HitResult& hit) const noexcept {
    // UE IsWalkable(CMC:6985).
    if (!hit.IsValidBlockingHit()) {
        return false;
    }

    // 수직 면은 걷지 않는다.
    const double impactNormalZ = GravitySpaceZ(hit.impactNormal);
    if (impactNormalZ < KindaSmallNumber) {
        return false;
    }

    double testWalkableZ = settings_.walkableFloorZ;
    // 맞은 컴포넌트가 걷기 경사를 덮어쓸 수 있다.
    if (!hit.component.IsNull() && HasWorld()) {
        auto slope = GetWorld().With<PrimitiveComponent>(
            hit.component, [](PrimitiveComponent& primitive) noexcept {
                return primitive.GetBodySettings().walkableSlope;
            });
        if (slope) {
            testWalkableZ = ModifyWalkableFloorZ(slope.Value(), testWalkableZ);
        }
    }

    return impactNormalZ >= testWalkableZ;
}

bool CharacterMovementComponent::CachedBaseStillBlocks() const noexcept {
    // UE FindFloor 캐시 분기: base가 질의 충돌을 켜고 이 캐릭터의 object type에 Block이며 소유가
    // 파괴 대기가 아니어야 한다(빌리지 못하면 — 파괴됨 — 아니다).
    if (movementBase_.IsNull() || UpdatedComponent().IsNull() || !HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    auto ours = world.With<PrimitiveComponent>(
        UpdatedComponent(),
        [](PrimitiveComponent& primitive) noexcept { return primitive.TryResolveCollision(); });
    if (!ours) {
        return false;
    }

    const CollisionChannel channel = ours.Value().objectType;
    auto blocks =
        world.With<PrimitiveComponent>(movementBase_, [&](PrimitiveComponent& base) noexcept {
            if (base.GetState() == ComponentState::PendingDestroy) {
                return false;
            }

            auto collision = base.TryResolveCollision();
            return collision && CollisionEnabledHasQuery(collision.Value().collisionEnabled) &&
                   collision.Value().responses.Get(channel) == CollisionResponse::Block;
        });
    if (!blocks || !blocks.Value()) {
        return false;
    }

    auto baseOwner = world.With<PrimitiveComponent>(
        movementBase_, [](PrimitiveComponent& base) noexcept { return base.GetOwner(); });
    if (!baseOwner || baseOwner.Value().IsNull()) {
        return true;
    }

    auto alive = world.GetActorState(baseOwner.Value());
    return alive && alive.Value() != ActorState::PendingDestroy;
}

bool CharacterMovementComponent::IsWithinEdgeTolerance(const Vec3d& capsuleLocation,
                                                       const Vec3d& impactPoint,
                                                       double capsuleRadius) const noexcept {
    // UE IsWithinEdgeTolerance: 가장자리에서 SweepEdgeRejectDistance 안쪽이어야 한다.
    const double distanceSquared =
        ProjectToGravityFloor(impactPoint - capsuleLocation).LengthSquared();
    const double reduced = math::Max(SweepEdgeRejectDistance + KindaSmallNumber,
                                     capsuleRadius - SweepEdgeRejectDistance);
    return distanceSquared < reduced * reduced;
}

bool CharacterMovementComponent::FloorSweepTest(HitResult& outHit, const Vec3d& start,
                                                const Vec3d& end,
                                                const CollisionShape& shape) const noexcept {
    // UE FloorSweepTest: 기본은 capsule, useFlatBaseForFloorChecks면 capsule 안 상자를 45° 돌린
    // 것과 바로 놓은 것으로 두 번.
    if (!settings_.useFlatBaseForFloorChecks) {
        return SweepCapsule(start, end, worldToGravity_, shape, outHit);
    }

    const double radius = shape.radius;
    const double halfHeight = shape.halfHeight;
    const CollisionShape box = CollisionShape::Box(
        Vec3d(radius * FlatBaseBoxScale, radius * FlatBaseBoxScale, halfHeight));
    auto rotated = Quatd::TryFromAxisAngle(gravityDirection_, FlatBaseBoxRotationRadians);
    if (rotated && SweepCapsule(start, end, rotated.Value(), box, outHit)) {
        return true;
    }

    return SweepCapsule(start, end, worldToGravity_, box, outHit);
}

void CharacterMovementComponent::ComputeFloorDist(const Vec3d& capsuleLocation, double lineDistance,
                                                  double sweepDistance, FindFloorResult& outFloor,
                                                  double sweepRadius,
                                                  const HitResult* downwardSweep) const noexcept {
    // UE ComputeFloorDist(CMC).
    outFloor.Clear();
    double pawnRadius = 0.0;
    double pawnHalfHeight = 0.0;
    if (!CapsuleSize(pawnRadius, pawnHalfHeight)) {
        return;
    }

    bool skipSweep = false;
    if (downwardSweep != nullptr && downwardSweep->IsValidBlockingHit()) {
        // 주어진 sweep이 아래로 곧게 내려간 것이면 다시 쓰지 않고 쓴다.
        const Vec3d travel = downwardSweep->traceStart - downwardSweep->traceEnd;
        const bool downward = GravitySpaceZ(travel) > 0.0;
        const bool vertical = ProjectToGravityFloor(travel).LengthSquared() <= KindaSmallNumber;
        if (downward && vertical &&
            IsWithinEdgeTolerance(downwardSweep->location, downwardSweep->impactPoint,
                                  pawnRadius)) {
            skipSweep = true;
            const bool walkable = IsWalkable(*downwardSweep);
            const double floorDist = GravitySpaceZ(capsuleLocation - downwardSweep->location);
            outFloor.SetFromSweep(*downwardSweep, floorDist, walkable);
            if (walkable) {
                return;
            }
        }
    }

    // sweep이 line보다 길어야 hit를 sweep 결과로 읽을 수 있다(UE ensure).
    if (sweepDistance < lineDistance) {
        Log::Warning(LogGameplay, "Floor sweep distance is shorter than the line distance");
        return;
    }

    if (!skipSweep && sweepDistance > 0.0 && sweepRadius > 0.0) {
        // 바닥 위에서 시작한 sweep이 이상해지지 않게, 침투에서 빠져나오도록 높이를 줄인다.
        double shrinkHeight = (pawnHalfHeight - pawnRadius) * (1.0 - FloorShrinkScale);
        double traceDist = sweepDistance + shrinkHeight;
        double radius = sweepRadius;
        double halfHeight = pawnHalfHeight - shrinkHeight;
        HitResult hit;
        bool blocked =
            FloorSweepTest(hit, capsuleLocation, capsuleLocation + gravityDirection_ * traceDist,
                           CollisionShape::Capsule(radius, halfHeight));
        if (blocked) {
            // 옆의 것은 거르고 아래쪽만 본다.
            if (hit.startPenetrating ||
                !IsWithinEdgeTolerance(capsuleLocation, hit.impactPoint, radius)) {
                radius = math::Max(0.0, radius - SweepEdgeRejectDistance - KindaSmallNumber);
                if (radius > KindaSmallNumber) {
                    shrinkHeight = (pawnHalfHeight - pawnRadius) * (1.0 - FloorShrinkScaleOverlap);
                    traceDist = sweepDistance + shrinkHeight;
                    halfHeight = math::Max(pawnHalfHeight - shrinkHeight, radius);
                    hit = HitResult{};
                    blocked = FloorSweepTest(hit, capsuleLocation,
                                             capsuleLocation + gravityDirection_ * traceDist,
                                             CollisionShape::Capsule(radius, halfHeight));
                }
            }

            // 줄인 높이만큼 거리를 빼고, 음수로 침투에서 빠져나오게 둔다.
            const double maxPenetrationAdjust = math::Max(MaxFloorDist, pawnRadius);
            const double sweepResult =
                math::Max(-maxPenetrationAdjust, hit.time * traceDist - shrinkHeight);
            outFloor.SetFromSweep(hit, sweepResult, false);
            if (hit.IsValidBlockingHit() && IsWalkable(hit) && sweepResult <= sweepDistance) {
                outFloor.walkableFloor = true;
                return;
            }
        }
    }

    // sweep이 아무것도 못 맞혔으면 line trace는 하지 않는다(겹쳐 막혔으면 한다).
    if (!outFloor.blockingHit && !outFloor.hitResult.startPenetrating) {
        outFloor.floorDist = sweepDistance;
        return;
    }

    if (lineDistance > 0.0) {
        const double shrinkHeight = pawnHalfHeight;
        const double traceDist = lineDistance + shrinkHeight;
        HitResult hit;
        if (LineTraceFloor(capsuleLocation, capsuleLocation + gravityDirection_ * traceDist, hit) &&
            hit.time > 0.0) {
            // 시작을 높였던 만큼 뺀다(음수는 침투 탈출).
            const double maxPenetrationAdjust = math::Max(MaxFloorDist, pawnRadius);
            const double lineResult =
                math::Max(-maxPenetrationAdjust, hit.time * traceDist - shrinkHeight);
            outFloor.blockingHit = true;
            if (lineResult <= lineDistance && IsWalkable(hit)) {
                outFloor.SetFromLineTrace(hit, outFloor.floorDist, lineResult, true);
                return;
            }
        }
    }

    outFloor.walkableFloor = false;
}

void CharacterMovementComponent::FindFloor(const Vec3d& capsuleLocation, FindFloorResult& outFloor,
                                           bool canUseCachedLocation,
                                           const HitResult* downwardSweep) const noexcept {
    // UE FindFloor(CMC).
    if (!HasValidData() || !IsUpdatedQueryCollisionEnabled()) {
        outFloor.Clear();
        return;
    }

    // 걷는 중이면 높이 맞춤이 결과를 무효로 만들지 않게 조금 더 본다.
    const double heightCheckAdjust =
        IsMovingOnGround() ? MaxFloorDist + KindaSmallNumber : -MaxFloorDist;
    const double sweepTraceDist =
        math::Max(MaxFloorDist, settings_.maxStepHeight + heightCheckAdjust);
    const double lineTraceDist = sweepTraceDist;
    bool needToValidateFloor = true;
    auto* mutableThis = const_cast<CharacterMovementComponent*>(this);
    double pawnRadius = 0.0;
    double pawnHalfHeight = 0.0;
    (void)CapsuleSize(pawnRadius, pawnHalfHeight);
    if (settings_.alwaysCheckFloor || !canUseCachedLocation || forceNextFloorCheck_ ||
        justTeleported_) {
        mutableThis->forceNextFloorCheck_ = false;
        ComputeFloorDist(capsuleLocation, lineTraceDist, sweepTraceDist, outFloor, pawnRadius,
                         downwardSweep);
    } else if (!movementBase_.IsNull() && CachedBaseStillBlocks() &&
               !IsDynamicBase(movementBase_)) {
        // base가 그대로 질의에 막고 움직이지 않는 바닥이면 지난 결과를 쓴다(UE — Movable base는
        // 다시 잰다).
        outFloor = currentFloor_;
        needToValidateFloor = false;
    } else {
        mutableThis->forceNextFloorCheck_ = false;
        ComputeFloorDist(capsuleLocation, lineTraceDist, sweepTraceDist, outFloor, pawnRadius,
                         downwardSweep);
    }

    // 가장자리에 걸쳐 설(perch) 수 있는지 본다.
    if (needToValidateFloor && outFloor.blockingHit && !outFloor.lineTrace &&
        ShouldComputePerchResult(outFloor.hitResult, true)) {
        double maxPerchFloorDist =
            math::Max(MaxFloorDist, settings_.maxStepHeight + heightCheckAdjust);
        if (IsMovingOnGround()) {
            maxPerchFloorDist += math::Max(0.0, settings_.perchAdditionalHeight);
        }

        FindFloorResult perchFloor;
        if (ComputePerchResult(ValidPerchRadius(), outFloor.hitResult, maxPerchFloorDist,
                               perchFloor)) {
            // 높이 맞춤이 perch 거리 밖으로 밀어 올리지 않게 한다.
            const double averageFloorDist = (MinFloorDist + MaxFloorDist) * 0.5;
            const double moveUpDist = averageFloorDist - outFloor.floorDist;
            if (moveUpDist + perchFloor.floorDist >= maxPerchFloorDist) {
                outFloor.floorDist = averageFloorDist;
            }

            // 보통 capsule로는 못 서도 perch로 설 수 있으면 걸을 수 있는 법선으로 바꾼다.
            if (!outFloor.walkableFloor) {
                outFloor.SetFromLineTrace(perchFloor.hitResult, outFloor.floorDist,
                                          math::Max(outFloor.floorDist, MinFloorDist), true);
            }
        } else {
            // 바닥이 없거나 못 걷는데 perch도 안 되면 떨어진다.
            outFloor.walkableFloor = false;
        }
    }
}

bool CharacterMovementComponent::ShouldComputePerchResult(const HitResult& hit,
                                                          bool checkRadius) const noexcept {
    // UE ShouldComputePerchResult.
    if (!hit.IsValidBlockingHit() || PerchRadiusThreshold() <= SweepEdgeRejectDistance) {
        return false;
    }

    if (checkRadius) {
        const double distanceSquared =
            ProjectToGravityFloor(hit.impactPoint - hit.location).LengthSquared();
        const double standOnEdgeRadius = ValidPerchRadius();
        if (distanceSquared <= standOnEdgeRadius * standOnEdgeRadius) {
            return false;
        }
    }

    return true;
}

bool CharacterMovementComponent::ComputePerchResult(double testRadius, const HitResult& hit,
                                                    double maxFloorDist,
                                                    FindFloorResult& outPerchFloor) const noexcept {
    // UE ComputePerchResult.
    if (maxFloorDist <= 0.0) {
        return false;
    }

    double pawnRadius = 0.0;
    double pawnHalfHeight = 0.0;
    if (!CapsuleSize(pawnRadius, pawnHalfHeight)) {
        return false;
    }

    const Vec3d capsuleLocation =
        settings_.useFlatBaseForFloorChecks ? hit.traceStart : hit.location;
    const double hitAboveBase =
        math::Max(0.0, GravitySpaceZ(hit.impactPoint - capsuleLocation) + pawnHalfHeight);
    const double perchLineDist = math::Max(0.0, maxFloorDist - hitAboveBase);
    const double perchSweepDist = math::Max(0.0, maxFloorDist);
    const double actualSweepDist = perchSweepDist + pawnRadius;
    ComputeFloorDist(capsuleLocation, perchLineDist, actualSweepDist, outPerchFloor, testRadius);
    if (!outPerchFloor.IsWalkableFloor()) {
        return false;
    }

    if (hitAboveBase + outPerchFloor.floorDist > maxFloorDist) {
        outPerchFloor.walkableFloor = false;
        return false;
    }

    return true;
}

double CharacterMovementComponent::PerchRadiusThreshold() const noexcept {
    return math::Max(0.0, settings_.perchRadiusThreshold);
}

double CharacterMovementComponent::ValidPerchRadius() const noexcept {
    double pawnRadius = 0.0;
    double pawnHalfHeight = 0.0;
    if (CharacterOwner().IsNull() || !CapsuleSize(pawnRadius, pawnHalfHeight)) {
        return 0.0;
    }

    return math::Clamp(pawnRadius - PerchRadiusThreshold(), MinPerchRadius, pawnRadius);
}

void CharacterMovementComponent::AdjustFloorHeight() noexcept {
    // UE AdjustFloorHeight: 바닥과의 거리를 [MinFloorDist, MaxFloorDist] 가운데로 맞춘다.
    if (!currentFloor_.IsWalkableFloor()) {
        return;
    }

    double oldFloorDist = currentFloor_.floorDist;
    if (currentFloor_.lineTrace) {
        if (oldFloorDist < MinFloorDist && currentFloor_.lineDist >= MinFloorDist) {
            // 가장자리에 걸친 sweep이 바닥 아래로 들어갔어도 line이 충분히 높으면 둔다.
            return;
        }

        oldFloorDist = currentFloor_.lineDist;
    }

    if (oldFloorDist >= MinFloorDist && oldFloorDist <= MaxFloorDist) {
        return;
    }

    HitResult adjustHit;
    const double initialZ = GravitySpaceZ(UpdatedLocation());
    const double averageFloorDist = (MinFloorDist + MaxFloorDist) * 0.5;
    const double moveDist = averageFloorDist - oldFloorDist;
    (void)SafeMoveUpdatedComponent(-gravityDirection_ * moveDist, UpdatedRotation(), true,
                                   adjustHit, TeleportMode::None);
    if (!adjustHit.IsValidBlockingHit()) {
        currentFloor_.floorDist += moveDist;
    } else if (moveDist > 0.0) {
        currentFloor_.floorDist += GravitySpaceZ(UpdatedLocation()) - initialZ;
    } else {
        currentFloor_.floorDist = GravitySpaceZ(UpdatedLocation() - adjustHit.location);
        if (IsWalkable(adjustHit)) {
            currentFloor_.SetFromSweep(adjustHit, currentFloor_.floorDist, true);
        }
    }

    // 높이 보정이 속도에 섞이지 않게 한다.
    justTeleported_ =
        justTeleported_ || !settings_.maintainHorizontalGroundVelocity || oldFloorDist < 0.0;
    forceNextFloorCheck_ = true;
}

void CharacterMovementComponent::SetBaseFromFloor(const FindFloorResult& floor) noexcept {
    // UE SetBaseFromFloor: 걸을 수 있는 바닥의 컴포넌트를 base로 삼는다.
    SetBase(floor.IsWalkableFloor() ? floor.hitResult.component : ObjectHandle{});
}

bool CharacterMovementComponent::IsValidLandingSpot(const Vec3d& capsuleLocation,
                                                    const HitResult& hit) const noexcept {
    // UE IsValidLandingSpot.
    if (!hit.blockingHit) {
        return false;
    }

    double pawnRadius = 0.0;
    double pawnHalfHeight = 0.0;
    if (!CapsuleSize(pawnRadius, pawnHalfHeight)) {
        return false;
    }

    if (!hit.startPenetrating) {
        if (!IsWalkable(hit)) {
            return false;
        }

        // 아래 반구보다 위에서 닿은 것(벽을 미끄러져 내려옴)은 거부한다.
        const double lowerHemisphereZ = GravitySpaceZ(hit.location) - pawnHalfHeight + pawnRadius;
        if (GravitySpaceZ(hit.impactPoint) >= lowerHemisphereZ) {
            return false;
        }

        if (!IsWithinEdgeTolerance(hit.location, hit.impactPoint, pawnRadius)) {
            return false;
        }
    } else if (GravitySpaceZ(hit.normal) < KindaSmallNumber) {
        // 수평·아래쪽 법선의 침투는 벽 옆 — 바닥으로 튀어 오르지 않는다.
        return false;
    }

    FindFloorResult floor;
    FindFloor(capsuleLocation, floor, false, &hit);
    return floor.IsWalkableFloor();
}

bool CharacterMovementComponent::ShouldCheckForValidLandingSpot(
    double, const Vec3d&, const HitResult& hit) const noexcept {
    // UE ShouldCheckForValidLandingSpot: capsule 아래쪽이 모서리에 닿았으면 아래 sweep이 위 면을
    // 찾을 수 있다.
    if (GravitySpaceZ(hit.normal) > KindaSmallNumber &&
        !hit.normal.Equals(hit.impactNormal, KindaSmallNumber)) {
        double pawnRadius = 0.0;
        double pawnHalfHeight = 0.0;
        if (CapsuleSize(pawnRadius, pawnHalfHeight) &&
            IsWithinEdgeTolerance(UpdatedLocation(), hit.impactPoint, pawnRadius)) {
            return true;
        }
    }

    return false;
}

} // namespace rocks
