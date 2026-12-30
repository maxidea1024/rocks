#include "CharacterMovementInternal.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <World/ScopedMovementUpdate.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <Collision/CollisionTypes.h>
#include <World/Physics/MoveOptions.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>

// CharacterMovementComponent 걷기다(Docs/Design/EngineRuntime 35.7절 — UE
// CharacterMovementComponent.cpp PhysWalking·MoveAlongFloor·StepUp·난간·충돌 응답 재정의).
namespace rocks {

using character_movement::CallCharacter;

namespace {

// UE_DELTA(1e-5)다 — 바닥 법선이 거의 수직 위인지 볼 때 쓴다(UE SlideAlongSurface).
constexpr double FloorNormalUpTolerance = 1.0e-5;

} // namespace

// --- 걷기 ---

void CharacterMovementComponent::PhysWalking(double deltaSeconds, int32 iterations) noexcept {
    // UE PhysWalking(CMC — NavWalking 분기 제외).
    if (deltaSeconds < MinTickTime) {
        return;
    }

    const auto canRun = [this]() noexcept {
        return !CharacterOwner().IsNull() &&
               (HasController() || settings_.runPhysicsWithNoController || hasRootMotion_);
    };
    if (!canRun()) {
        acceleration_ = Vec3d();
        velocity_ = Vec3d();
        return;
    }

    if (!IsUpdatedQueryCollisionEnabled()) {
        SetMovementMode(MovementMode::Walking);
        return;
    }

    justTeleported_ = false;
    bool checkedFall = false;
    bool triedLedgeMove = false;
    double remaining = deltaSeconds;
    const MovementMode startingMode = movementMode_;
    const uint8 startingCustomMode = customMovementMode_;
    while (remaining >= MinTickTime && iterations < settings_.maxSimulationIterations && canRun()) {
        ++iterations;
        justTeleported_ = false;
        const double timeTick = SimulationTimeStep(remaining, iterations);
        remaining -= timeTick;
        // 이번 단계를 되돌릴 때 쓸 값이다.
        const ObjectHandle oldBase = movementBase_;
        Vec3d previousBaseLocation;
        Quatd previousBaseRotation;
        (void)MovementBaseTransform(oldBase, previousBaseLocation, previousBaseRotation);
        // 질의 충돌이 꺼진 움직이는 base에서는 바닥을 잃으면 반드시 떨어진다(UE bMustJump).
        const bool oldBaseForcesJump =
            oldBase.IsNull() || (!BaseHasQueryCollision(oldBase) && IsDynamicBase(oldBase));
        const Vec3d oldLocation = UpdatedLocation();
        const FindFloorResult oldFloor = currentFloor_;
        MaintainHorizontalGroundVelocity();
        const Vec3d oldVelocity = velocity_;
        acceleration_ = math::VectorPlaneProject(acceleration_, -gravityDirection_);
        // 난간 이동을 시도한 단계는 그 속도를 그대로 쓴다(UE CVar bLedgeMovementApplyDirectMove).
        if (!triedLedgeMove) {
            CalcVelocity(timeTick, settings_.groundFriction, false, MaxBrakingDeceleration());
        }

        ApplyRootMotionToVelocity();
        if (movementMode_ != startingMode || customMovementMode_ != startingCustomMode) {
            // 속도 계산 중 모드가 바뀌었으면 남은 시간을 새 모드로 돈다.
            StartNewPhysics(remaining + timeTick, iterations - 1);
            return;
        }

        const Vec3d moveVelocity = velocity_;
        const Vec3d delta = moveVelocity * timeTick;
        const bool zeroDelta = delta.IsNearlyZero(KindaSmallNumber);
        StepDownResult stepDown;
        if (zeroDelta) {
            remaining = 0.0;
        } else {
            MoveAlongFloor(moveVelocity, timeTick, &stepDown);
            if (IsSwimming()) {
                // 막 물에 들어갔다(UE PhysWalking — 35.14절).
                StartSwimming(oldLocation, oldVelocity, timeTick, remaining, iterations);
                return;
            }

            if (movementMode_ != startingMode || customMovementMode_ != startingCustomMode) {
                // 이동 중 모드가 바뀌었으면 쓰지 못한 시간을 새 모드로 돈다.
                const double desiredDist = delta.Length();
                if (desiredDist > KindaSmallNumber) {
                    const double actualDist =
                        ProjectToGravityFloor(UpdatedLocation() - oldLocation).Length();
                    remaining += timeTick * (1.0 - math::Min(1.0, actualDist / desiredDist));
                }

                StartNewPhysics(remaining, iterations);
                return;
            }
        }

        // 바닥을 갱신한다(step up이 이미 구했으면 그것).
        if (stepDown.computedFloor) {
            currentFloor_ = stepDown.floorResult;
        } else {
            FindFloor(UpdatedLocation(), currentFloor_, zeroDelta);
        }

        const bool checkLedges = !CanWalkOffLedges();
        if (checkLedges && !currentFloor_.IsWalkableFloor()) {
            // 난간에서 멈추거나 옆으로 비켜 간다.
            const Vec3d newDelta =
                triedLedgeMove ? Vec3d() : GetLedgeMove(oldLocation, delta, oldFloor);
            if (!(newDelta.LengthSquared() == 0.0)) {
                RevertMove(oldLocation, oldBase, previousBaseLocation, oldFloor, false);
                triedLedgeMove = true;
                velocity_ = newDelta * (1.0 / timeTick);
                remaining += timeTick;
                --iterations;
                continue;
            }

            const bool mustJump = zeroDelta || oldBaseForcesJump;
            if ((mustJump || !checkedFall) &&
                CheckFall(oldFloor, currentFloor_.hitResult, delta, oldLocation, remaining,
                          timeTick, iterations, mustJump)) {
                return;
            }

            checkedFall = true;
            // 갈 곳이 없으면 제자리에 멈춘다.
            RevertMove(oldLocation, oldBase, previousBaseLocation, oldFloor, true);
            remaining = 0.0;
            break;
        }

        if (currentFloor_.IsWalkableFloor()) {
            if (ShouldCatchAir(oldFloor, currentFloor_)) {
                HandleWalkingOffLedge(oldFloor.hitResult.impactNormal, oldFloor.hitResult.normal,
                                      oldLocation, timeTick);
                if (IsMovingOnGround()) {
                    StartFalling(iterations, remaining, timeTick, delta, oldLocation);
                }

                return;
            }

            AdjustFloorHeight();
            SetBaseFromFloor(currentFloor_);
        } else if (currentFloor_.hitResult.startPenetrating && remaining <= 0.0) {
            // 바닥에 박혔으면 위로 빼낸다(이번 프레임 마지막 단계일 때만).
            HitResult hit = currentFloor_.hitResult;
            hit.traceEnd = hit.traceStart - gravityDirection_ * MaxFloorDist;
            const Vec3d adjustment = GetPenetrationAdjustment(hit);
            (void)ResolvePenetration(adjustment, hit, UpdatedRotation());
            forceNextFloorCheck_ = true;
        }

        if (IsSwimming()) {
            // 빠져나오다 물에 들어갔다(UE PhysWalking).
            StartSwimming(oldLocation, velocity_, timeTick, remaining, iterations);
            return;
        }

        if (!currentFloor_.IsWalkableFloor() && !currentFloor_.hitResult.startPenetrating) {
            const bool mustJump = justTeleported_ || zeroDelta || oldBaseForcesJump;
            if ((mustJump || !checkedFall) &&
                CheckFall(oldFloor, currentFloor_.hitResult, delta, oldLocation, remaining,
                          timeTick, iterations, mustJump)) {
                return;
            }

            checkedFall = true;
        }

        // 위치 차로 속도를 다시 구한다(높이 보정은 빼고).
        if (IsMovingOnGround() && !justTeleported_ && !hasRootMotion_ && timeTick >= MinTickTime) {
            velocity_ = (UpdatedLocation() - oldLocation) * (1.0 / timeTick);
            MaintainHorizontalGroundVelocity();
        }

        // 못 움직였으면 이번 프레임은 끝이다.
        if (UpdatedLocation() == oldLocation) {
            remaining = 0.0;
            break;
        }
    }

    if (IsMovingOnGround()) {
        MaintainHorizontalGroundVelocity();
    }
}

void CharacterMovementComponent::MoveAlongFloor(const Vec3d& velocity, double deltaSeconds,
                                                StepDownResult* outStepDown) noexcept {
    // UE MoveAlongFloor.
    if (!currentFloor_.IsWalkableFloor()) {
        return;
    }

    // 바닥 경사를 따라 움직인다.
    const Vec3d delta = ProjectToGravityFloor(velocity) * deltaSeconds;
    HitResult hit;
    Vec3d rampVector =
        ComputeGroundMovementDelta(delta, currentFloor_.hitResult, currentFloor_.lineTrace);
    (void)SafeMoveUpdatedComponent(rampVector, UpdatedRotation(), true, hit, TeleportMode::None);
    double lastMoveTimeSlice = deltaSeconds;
    if (hit.startPenetrating) {
        // 박힌 채 시작하면 미끄러져 빠져나가 본다.
        HandleImpact(hit, 0.0, Vec3d());
        (void)SlideAlongSurface(delta, 1.0, hit.normal, hit, true);
        if (hit.startPenetrating) {
            OnCharacterStuckInGeometry(&hit);
        }

        return;
    }

    if (!hit.IsValidBlockingHit()) {
        return;
    }

    // 걸을 수 있는 경사에 막혔으면 남은 이동을 그 경사로 한 번 더 간다.
    double percentTimeApplied = hit.time;
    if (hit.time > 0.0 && GravitySpaceZ(hit.normal) > KindaSmallNumber && IsWalkable(hit)) {
        const double initialPercentRemaining = 1.0 - percentTimeApplied;
        rampVector = ComputeGroundMovementDelta(delta * initialPercentRemaining, hit, false);
        lastMoveTimeSlice = initialPercentRemaining * lastMoveTimeSlice;
        (void)SafeMoveUpdatedComponent(rampVector, UpdatedRotation(), true, hit,
                                       TeleportMode::None);
        const double secondHitPercent = hit.time * initialPercentRemaining;
        percentTimeApplied = math::Clamp(percentTimeApplied + secondHitPercent, 0.0, 1.0);
    }

    if (!hit.IsValidBlockingHit()) {
        return;
    }

    if (CanStepUp(hit) || (!hit.component.IsNull() && hit.component == movementBase_)) {
        // 오를 수 있는 것이면 계단을 오른다. 못 오르면 벽처럼 미끄러진다.
        const Vec3d preStepUpLocation = UpdatedLocation();
        if (!StepUp(gravityDirection_, delta * (1.0 - percentTimeApplied), hit, outStepDown)) {
            HandleImpact(hit, lastMoveTimeSlice, rampVector);
            (void)SlideAlongSurface(delta, 1.0 - percentTimeApplied, hit.normal, hit, true);
        } else if (!settings_.maintainHorizontalGroundVelocity) {
            // 오른 만큼을 속도에 넣지 않는다.
            justTeleported_ = true;
            const double stepUpTimeSlice = (1.0 - percentTimeApplied) * deltaSeconds;
            if (!hasRootMotion_ && stepUpTimeSlice >= KindaSmallNumber) {
                velocity_ = ProjectToGravityFloor((UpdatedLocation() - preStepUpLocation) *
                                                  (1.0 / stepUpTimeSlice));
            }
        }
    } else if (!hit.component.IsNull()) {
        const ObjectHandle character = CharacterOwner();
        auto canStep = GetWorld().With<PrimitiveComponent>(
            hit.component, [character](PrimitiveComponent& primitive) noexcept {
                return primitive.CanCharacterStepUp(character);
            });
        if (canStep && !canStep.Value()) {
            HandleImpact(hit, lastMoveTimeSlice, rampVector);
            (void)SlideAlongSurface(delta, 1.0 - percentTimeApplied, hit.normal, hit, true);
        }
    }
}

Vec3d CharacterMovementComponent::ComputeGroundMovementDelta(const Vec3d& delta,
                                                             const HitResult& rampHit,
                                                             bool hitFromLineTrace) const noexcept {
    // UE ComputeGroundMovementDelta: 경사면을 따라 같은 수평 거리를 간다.
    const Vec3d floorNormal = rampHit.impactNormal;
    const double floorNormalZ = GravitySpaceZ(floorNormal);
    const double contactNormalZ = GravitySpaceZ(rampHit.normal);
    if (floorNormalZ < (1.0 - KindaSmallNumber) && floorNormalZ > KindaSmallNumber &&
        contactNormalZ > KindaSmallNumber && !hitFromLineTrace && IsWalkable(rampHit)) {
        const double floorDotDelta = Dot(floorNormal, delta);
        Vec3d rampMovement = delta;
        SetGravitySpaceZ(rampMovement, -floorDotDelta / floorNormalZ);
        if (settings_.maintainHorizontalGroundVelocity) {
            return rampMovement;
        }

        return component_checks::SafeNormal(rampMovement) * delta.Length();
    }

    return delta;
}

void CharacterMovementComponent::MaintainHorizontalGroundVelocity() noexcept {
    // UE MaintainHorizontalGroundVelocity.
    if (GravitySpaceZ(velocity_) != 0.0) {
        if (settings_.maintainHorizontalGroundVelocity) {
            velocity_ = ProjectToGravityFloor(velocity_);
        } else {
            velocity_ =
                component_checks::SafeNormal(ProjectToGravityFloor(velocity_)) * velocity_.Length();
        }
    }
}

bool CharacterMovementComponent::CanStepUp(const HitResult& hit) const noexcept {
    // UE CanStepUp.
    if (!hit.IsValidBlockingHit() || !HasValidData() || movementMode_ == MovementMode::Falling) {
        return false;
    }

    // 컴포넌트가 없는 hit는 알려진 좋은 base다.
    if (hit.component.IsNull()) {
        return true;
    }

    const ObjectHandle character = CharacterOwner();
    auto canStep = GetWorld().With<PrimitiveComponent>(
        hit.component, [character](PrimitiveComponent& primitive) noexcept {
            return primitive.CanCharacterStepUp(character);
        });
    if (!canStep || !canStep.Value()) {
        return false;
    }

    if (hit.actor.IsNull()) {
        return true;
    }

    auto base = GetWorld().With<Actor>(hit.actor, [character](Actor& actor) noexcept {
        return actor.CanBeBaseForCharacter(character);
    });
    return base && base.Value();
}

bool CharacterMovementComponent::StepUp(const Vec3d& gravityDirection, const Vec3d& delta,
                                        const HitResult& inHit,
                                        StepDownResult* outStepDown) noexcept {
    // UE StepUp(CMC): 위로 → 앞으로 → 아래로 sweep. 실패하면 시작 자리로 되돌린다(35.10절 3 —
    // 묶은 이동 갱신 범위의 RevertMove라 실패한 오르기의 겹침·hit 알림이 없다, PhysicsModule
    // 11.3.7절).
    if (!CanStepUp(inHit) || settings_.maxStepHeight <= 0.0) {
        return false;
    }

    const Vec3d oldLocation = UpdatedLocation();
    const Quatd pawnRotation = UpdatedRotation();
    double pawnRadius = 0.0;
    double pawnHalfHeight = 0.0;
    if (!CapsuleSize(pawnRadius, pawnHalfHeight)) {
        return false;
    }

    const Vec3d up = -gravityDirection;
    // capsule 아래 반구보다 높은 곳은 계단이 아니다.
    const double initialImpactZ = Dot(inHit.impactPoint, up);
    const double oldLocationZ = Dot(oldLocation, up);
    if (initialImpactZ > oldLocationZ + (pawnHalfHeight - pawnRadius)) {
        return false;
    }

    if (gravityDirection.LengthSquared() == 0.0) {
        return false;
    }

    double stepTravelUpHeight = settings_.maxStepHeight;
    double stepTravelDownHeight = stepTravelUpHeight;
    const double stepSideZ = -Dot(inHit.impactNormal, gravityDirection);
    double pawnInitialFloorBaseZ = oldLocationZ - pawnHalfHeight;
    double pawnFloorPointZ = pawnInitialFloorBaseZ;
    if (IsMovingOnGround() && currentFloor_.IsWalkableFloor()) {
        // 바닥 위 떠 있는 거리만큼 덜 오른다.
        const double floorDist = math::Max(0.0, currentFloor_.DistanceToFloor());
        pawnInitialFloorBaseZ -= floorDist;
        stepTravelUpHeight = math::Max(stepTravelUpHeight - floorDist, 0.0);
        stepTravelDownHeight = settings_.maxStepHeight + MaxFloorDist * 2.0;
        const bool hitVerticalFace =
            !IsWithinEdgeTolerance(inHit.location, inHit.impactPoint, pawnRadius);
        if (!currentFloor_.lineTrace && !hitVerticalFace) {
            pawnFloorPointZ = Dot(currentFloor_.hitResult.impactPoint, up);
        } else {
            pawnFloorPointZ -= currentFloor_.floorDist;
        }
    }

    // 바닥보다 낮은 곳에 닿았으면 계단이 아니다.
    if (initialImpactZ <= pawnInitialFloorBaseZ) {
        return false;
    }

    // 늘 켠 범위다(UE FScopedCapsuleMovementUpdate(UpdatedComponent, true) — CMC:7623).
    ScopedMovementUpdate scopedStepUp(GetWorld(), UpdatedComponent());
    const auto revert = [&scopedStepUp]() noexcept { scopedStepUp.RevertMove(); };

    // 위로.
    HitResult sweepUpHit;
    (void)MoveUpdatedComponent(up * stepTravelUpHeight, pawnRotation, true, &sweepUpHit,
                               TeleportMode::None);
    if (sweepUpHit.startPenetrating) {
        revert();
        return false;
    }

    // 앞으로.
    HitResult hit;
    (void)MoveUpdatedComponent(delta, pawnRotation, true, &hit, TeleportMode::None);
    if (hit.blockingHit) {
        if (hit.startPenetrating) {
            revert();
            return false;
        }

        // 위와 앞이 모두 막혔으면 위 hit도 알린다.
        if (sweepUpHit.blockingHit) {
            HandleImpact(sweepUpHit, 0.0, Vec3d());
        }

        HandleImpact(hit, 0.0, Vec3d());
        if (IsFalling()) {
            return true;
        }

        // 위에서 막혔어도 미끄러져 본다.
        const double forwardHitTime = hit.time;
        const double forwardSlideAmount =
            SlideAlongSurface(delta, 1.0 - hit.time, hit.normal, hit, true);
        if (IsFalling()) {
            revert();
            return false;
        }

        // 앞으로도 미끄러짐으로도 못 갔으면 실패다.
        if (forwardHitTime == 0.0 && forwardSlideAmount == 0.0) {
            revert();
            return false;
        }
    }

    // 아래로.
    (void)MoveUpdatedComponent(gravityDirection * stepTravelDownHeight, UpdatedRotation(), true,
                               &hit, TeleportMode::None);
    if (hit.startPenetrating) {
        revert();
        return false;
    }

    StepDownResult stepDownResult;
    if (hit.IsValidBlockingHit()) {
        // 최대 계단 높이를 넘게 올랐으면 실패다.
        const double deltaZ = Dot(hit.impactPoint, up) - pawnFloorPointZ;
        if (deltaZ > settings_.maxStepHeight) {
            revert();
            return false;
        }

        // 걸을 수 없는 면에 내렸으면 실패다(내려가는 쪽 경사는 허용).
        if (!IsWalkable(hit)) {
            const bool normalTowardsMe = Dot(delta, hit.impactNormal) < 0.0;
            if (normalTowardsMe) {
                revert();
                return false;
            }

            // 올라가는 경우는 허용하지 않는다.
            if (Dot(hit.location, up) > oldLocationZ) {
                revert();
                return false;
            }
        }

        // 가장자리에 너무 가까우면 실패다.
        if (!IsWithinEdgeTolerance(hit.location, hit.impactPoint, pawnRadius)) {
            revert();
            return false;
        }

        // 오를 수 없는 것 위로는 오르지 않는다.
        if (deltaZ > 0.0 && !CanStepUp(hit)) {
            revert();
            return false;
        }

        // 바닥을 미리 구해 둔다.
        if (outStepDown != nullptr) {
            FindFloor(UpdatedLocation(), stepDownResult.floorResult, false, &hit);
            // 높아졌는데 바닥이 없고 수직 계단 옆면이 아니면 실패다.
            if (Dot(hit.location, up) > oldLocationZ && !stepDownResult.floorResult.blockingHit &&
                stepSideZ < MaxStepSideZ) {
                revert();
                return false;
            }

            stepDownResult.computedFloor = true;
        }
    }

    if (outStepDown != nullptr) {
        *outStepDown = stepDownResult;
    }

    // 계단 높이가 속도에 섞이지 않게 한다.
    justTeleported_ = justTeleported_ || !settings_.maintainHorizontalGroundVelocity;
    return true;
}

bool CharacterMovementComponent::CheckFall(const FindFloorResult& oldFloor, const HitResult&,
                                           const Vec3d& delta, const Vec3d& oldLocation,
                                           double remainingTime, double timeTick, int32 iterations,
                                           bool mustJump) noexcept {
    // UE CheckFall.
    if (!HasValidData()) {
        return false;
    }

    if (mustJump || CanWalkOffLedges()) {
        HandleWalkingOffLedge(oldFloor.hitResult.impactNormal, oldFloor.hitResult.normal,
                              oldLocation, timeTick);
        if (IsMovingOnGround()) {
            StartFalling(iterations, remainingTime, timeTick, delta, oldLocation);
        }

        return true;
    }

    return false;
}

void CharacterMovementComponent::StartFalling(int32 iterations, double remainingTime,
                                              double timeTick, const Vec3d& delta,
                                              const Vec3d& subLocation) noexcept {
    // UE StartFalling(편집기 첫 프레임 지연 분기 제외 — Tryout도 바로 떨어진다).
    const double desiredDist = delta.Length();
    const double actualDist = ProjectToGravityFloor(UpdatedLocation() - subLocation).Length();
    remainingTime =
        desiredDist < KindaSmallNumber
            ? 0.0
            : remainingTime + timeTick * (1.0 - math::Min(1.0, actualDist / desiredDist));
    if (IsMovingOnGround()) {
        SetMovementMode(MovementMode::Falling);
    }

    StartNewPhysics(remainingTime, iterations);
}

void CharacterMovementComponent::HandleWalkingOffLedge(const Vec3d& previousFloorImpactNormal,
                                                       const Vec3d& previousFloorContactNormal,
                                                       const Vec3d& previousLocation,
                                                       double timeDelta) noexcept {
    CallCharacter(GetWorld(), CharacterOwner(), [&](Character& character) noexcept {
        character.NotifyWalkingOffLedge(previousFloorImpactNormal, previousFloorContactNormal,
                                        previousLocation, timeDelta);
    });
}

Vec3d CharacterMovementComponent::GetLedgeMove(const Vec3d& oldLocation, const Vec3d& delta,
                                               const FindFloorResult& oldFloor) noexcept {
    // UE GetLedgeMove(CVar bLedgeMovementDetectEdgeNormal 참).
    if (!HasValidData() || delta.LengthSquared() == 0.0) {
        return Vec3d();
    }

    FindFloorResult ledgeFloor = oldFloor;
    if (settings_.useFlatBaseForFloorChecks) {
        // 가장자리 법선은 capsule 바닥으로 다시 구한다.
        settings_.useFlatBaseForFloorChecks = false;
        FindFloor(oldLocation, ledgeFloor, false);
        settings_.useFlatBaseForFloorChecks = true;
    }

    if (!ledgeFloor.IsWalkableFloor()) {
        ledgeFloor = currentFloor_;
    }

    Vec3d ledgeNormal;
    Vec3d ledgeMove;
    if (ledgeFloor.blockingHit && GravitySpaceZ(ledgeFloor.hitResult.normal) > KindaSmallNumber) {
        // 바닥 법선과 접촉 법선에서 가장자리 바깥 방향을 구해 그 면을 따라 간다.
        ledgeNormal = Cross(ledgeFloor.hitResult.impactNormal, ledgeFloor.hitResult.normal);
        ledgeNormal = Cross(ledgeFloor.hitResult.impactNormal, ledgeNormal);
        ledgeNormal = component_checks::SafeNormal(ProjectToGravityFloor(ledgeNormal));
        ledgeMove = ComputeSlideVector(delta, 1.0, -ledgeNormal, ledgeFloor.hitResult);
    }

    if (ledgeNormal.LengthSquared() != 0.0) {
        return CheckLedgeDirection(oldLocation, ledgeMove, oldFloor) ? ledgeMove : Vec3d();
    }

    // 가장자리 법선이 없으면 옆 두 방향을 본다(UE — 월드 XY 기준).
    Vec3d sideDir(delta.y, -delta.x, 0.0);
    if (CheckLedgeDirection(oldLocation, sideDir, oldFloor)) {
        return sideDir;
    }

    sideDir = sideDir * -1.0;
    if (CheckLedgeDirection(oldLocation, sideDir, oldFloor)) {
        return sideDir;
    }

    return Vec3d();
}

bool CharacterMovementComponent::CheckLedgeDirection(const Vec3d& oldLocation,
                                                     const Vec3d& sideStep,
                                                     const FindFloorResult&) const noexcept {
    // UE CheckLedgeDirection: 옆으로 가서 그 아래 걸을 수 있는 바닥이 있는지.
    const Vec3d sideDest = oldLocation + sideStep;
    const CollisionShape capsule = PawnCapsuleShape();
    HitResult result;
    const bool blocked = SweepCapsule(oldLocation, sideDest, worldToGravity_, capsule, result);
    if (!blocked || IsWalkable(result)) {
        if (!blocked) {
            (void)SweepCapsule(sideDest,
                               sideDest + gravityDirection_ * (settings_.maxStepHeight +
                                                               settings_.ledgeCheckThreshold),
                               worldToGravity_, capsule, result);
        }

        if (result.time < 1.0 && IsWalkable(result)) {
            return true;
        }
    }

    return false;
}

bool CharacterMovementComponent::CanWalkOffLedges() const noexcept {
    if (!settings_.canWalkOffLedgesWhenCrouching && IsCrouching()) {
        return false;
    }

    return settings_.canWalkOffLedges;
}

bool CharacterMovementComponent::ShouldCatchAir(const FindFloorResult&,
                                                const FindFloorResult&) noexcept {
    // UE ShouldCatchAir: 기본은 거짓(파생이 경사 꼭대기에서 뜨게 할 수 있다).
    return false;
}

void CharacterMovementComponent::RevertMove(const Vec3d& oldLocation, ObjectHandle oldBase,
                                            const Vec3d& previousBaseLocation,
                                            const FindFloorResult& oldFloor,
                                            bool failMove) noexcept {
    // UE RevertMove: sweep 없이 되돌리고, 옛 base가 움직이지 않았으면 base·바닥을 되살린다.
    MoveOptions options;
    options.teleport = justTeleported_ ? TeleportMode::TeleportPhysics : TeleportMode::None;
    (void)MoveUpdatedComponentWith(oldLocation - UpdatedLocation(), UpdatedRotation(), false,
                                   nullptr, options);
    justTeleported_ = false;
    Vec3d oldBaseLocationNow;
    Quatd oldBaseRotationNow;
    const bool oldBaseValid =
        MovementBaseTransform(oldBase, oldBaseLocationNow, oldBaseRotationNow);
    if (oldBaseValid && (!IsDynamicBase(oldBase) || oldBaseLocationNow == previousBaseLocation)) {
        SetBase(oldBase);
        currentFloor_ = oldFloor;
    } else {
        SetBase({});
    }

    if (failMove) {
        velocity_ = Vec3d();
        acceleration_ = Vec3d();
    }
}

void CharacterMovementComponent::OnCharacterStuckInGeometry(const HitResult*) noexcept {
    // UE OnCharacterStuckInGeometry: 경고(주기 제한은 Debug 로그로 대신) 뒤 teleport로 표시.
    Log::Debug(LogGameplay, "Character is stuck in geometry");
    justTeleported_ = true;
}

// --- 충돌 응답 재정의 ---

void CharacterMovementComponent::HandleImpact(const HitResult& impact, double,
                                              const Vec3d&) noexcept {
    // UE HandleImpact: Character에 알리고 시뮬레이션하는 상대를 민다(경로 추종 알림은 CR30, 부딪힌
    // Pawn 알림은 CR31 — 35.13절).
    CallCharacter(GetWorld(), CharacterOwner(), [&impact](Character& character) noexcept {
        character.NotifyMoveBlockedBy(impact);
    });
    if (settings_.enablePhysicsInteraction) {
        const Vec3d fallingAcceleration = -gravityDirection_ * GravityZ();
        const Vec3d forceAccel = acceleration_ + (IsFalling() ? fallingAcceleration : Vec3d());
        ApplyImpactPhysicsForces(impact, forceAccel, velocity_);
    }
}

bool CharacterMovementComponent::BaseHasQueryCollision(ObjectHandle base) const noexcept {
    if (base.IsNull() || !HasWorld()) {
        return false;
    }

    auto query =
        GetWorld().With<PrimitiveComponent>(base, [](PrimitiveComponent& primitive) noexcept {
            auto collision = primitive.TryResolveCollision();
            return collision && CollisionEnabledHasQuery(collision.Value().collisionEnabled);
        });
    return query && query.Value();
}

double CharacterMovementComponent::SlideAlongSurface(const Vec3d& delta, double time,
                                                     const Vec3d& inNormal, HitResult& hit,
                                                     bool handleImpact) noexcept {
    // UE SlideAlongSurface 재정의: 걷는 중엔 못 걷는 경사를 벽처럼, 머리 위 면은 바닥 쪽으로.
    if (!hit.blockingHit) {
        return 0.0;
    }

    Vec3d normal = inNormal;
    const double normalZ = GravitySpaceZ(normal);
    if (IsMovingOnGround()) {
        if (normalZ > 0.0) {
            if (!IsWalkable(hit)) {
                normal = component_checks::SafeNormal(ProjectToGravityFloor(normal));
            }
        } else if (normalZ < -KindaSmallNumber) {
            // 머리 위 면에 막히면 바닥으로 밀려 내려가지 않게 한다.
            if (currentFloor_.floorDist < MinFloorDist && currentFloor_.blockingHit) {
                const Vec3d floorNormal = currentFloor_.hitResult.normal;
                const bool floorOpposed = Dot(delta, floorNormal) < 0.0 &&
                                          GravitySpaceZ(floorNormal) < 1.0 - FloorNormalUpTolerance;
                if (floorOpposed) {
                    normal = floorNormal;
                }

                normal = component_checks::SafeNormal(ProjectToGravityFloor(normal));
            }
        }
    }

    return PawnMovementComponent::SlideAlongSurface(delta, time, normal, hit, handleImpact);
}

void CharacterMovementComponent::TwoWallAdjust(Vec3d& delta, const HitResult& hit,
                                               const Vec3d& oldHitNormal) const noexcept {
    // UE TwoWallAdjust 재정의: 걷는 중엔 위로 올라가지 않게.
    const Vec3d inDelta = delta;
    PawnMovementComponent::TwoWallAdjust(delta, hit, oldHitNormal);
    if (!IsMovingOnGround()) {
        return;
    }

    const double deltaZ = GravitySpaceZ(delta);
    if (deltaZ > 0.0) {
        const double hitNormalZ = GravitySpaceZ(hit.normal);
        if ((hitNormalZ >= settings_.walkableFloorZ || IsWalkable(hit)) &&
            hitNormalZ > KindaSmallNumber) {
            // 걸을 수 있는 경사면 그 경사를 따라 간다.
            const double time = 1.0 - hit.time;
            const Vec3d scaledDelta = component_checks::SafeNormal(delta) * inDelta.Length();
            const double newDeltaZ = GravitySpaceZ(scaledDelta) / hitNormalZ;
            delta = (ProjectToGravityFloor(inDelta) - gravityDirection_ * newDeltaZ) * time;
            // 계단 높이보다 많이 오르지 않는다.
            const double newZ = GravitySpaceZ(delta);
            if (newZ > settings_.maxStepHeight) {
                delta = delta * (settings_.maxStepHeight / newZ);
            }
        } else {
            delta = ProjectToGravityFloor(delta);
        }
    } else if (deltaZ < 0.0) {
        // 바닥으로 파고들지 않는다.
        if (currentFloor_.floorDist < MinFloorDist && currentFloor_.blockingHit) {
            delta = ProjectToGravityFloor(delta);
        }
    }
}

Vec3d CharacterMovementComponent::GetPenetrationAdjustment(const HitResult& hit) const noexcept {
    // UE GetPenetrationAdjustment 재정의: 기하·Pawn별 최대 탈출 거리로 자른다.
    Vec3d result = PawnMovementComponent::GetPenetrationAdjustment(hit);
    if (!CharacterOwner().IsNull() && HasWorld()) {
        double maxDistance = settings_.maxDepenetrationWithGeometry;
        if (!hit.actor.IsNull() && GetWorld().With<Pawn>(hit.actor, [](Pawn&) noexcept {})) {
            maxDistance = settings_.maxDepenetrationWithPawn;
        }

        result = math::ClampedToMaxSize(result, maxDistance);
    }

    return result;
}

Result<bool> CharacterMovementComponent::ResolvePenetration(const Vec3d& adjustment,
                                                            const HitResult& hit,
                                                            const Quatd& rotation) noexcept {
    // UE ResolvePenetrationImpl 재정의: 빠져나온 이동은 teleport로 친다(모은 값을 돌려준다).
    auto resolved = PawnMovementComponent::ResolvePenetration(adjustment, hit, rotation);
    if (!resolved) {
        return resolved;
    }

    justTeleported_ = justTeleported_ || resolved.Value();
    return Result<bool>::Success(justTeleported_);
}

} // namespace rocks
