#include "CharacterMovementInternal.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/SceneComponent.generated.h>

// CharacterMovementComponent 낙하·착지·날기·점프다(Docs/Design/EngineRuntime 35.7절 — UE
// CharacterMovementComponent.cpp PhysFalling·ProcessLanded·PhysFlying·DoJump).
namespace rocks {

using character_movement::CallCharacter;
using character_movement::WithCharacter;

namespace {

// UE PhysFlying의 계단 오르기 조건(닿은 면이 거의 수직 — |Z| < 0.2, 위아래 이동 비율 범위)이다.
constexpr double FlyingStepNormalZ = 0.2;
constexpr double FlyingStepMaxUpDown = 0.5;
constexpr double FlyingStepMinUpDown = -0.2;
// UE PhysFalling 끼인 자리 탈출(perch 도랑): 이동 문턱 배율·무작위 속도 비율·최소 위 속도다.
constexpr double DitchMaxZMovedPerSecond = 0.2;
constexpr double DitchMaxMoved2DPerSecond = 4.0;
constexpr double DitchRandomSpeedFraction = 0.25;
constexpr double DitchMinUpSpeed = 1.0;
// UE PhysFalling: 수평 속도가 이보다 작으면 수평 성분을 버린다(UE_KINDA_SMALL_NUMBER × 10).
constexpr double FallingHorizontalStopSquared = 1.0e-3;

} // namespace

// --- 점프 ---

bool CharacterMovementComponent::CanAttemptJump() const noexcept {
    // UE CanAttemptJump: 점프 능력(IsJumpAllowed — canJump), 웅크리려 하지 않음, 땅·공중이다.
    return settings_.canJump && !wantsToCrouch_ && (IsMovingOnGround() || IsFalling());
}

bool CharacterMovementComponent::DoJump(double) noexcept {
    // UE DoJump(bReplayingMoves, DeltaTime).
    const bool canJump =
        WithCharacter(GetWorld(), CharacterOwner(), false,
                      [](Character& character) noexcept { return character.CanJump(); });
    if (!canJump) {
        return false;
    }

    // 위아래로 못 움직이는 평면 제약이면 뛰지 않는다.
    if (IsConstrainedToPlane() &&
        math::Abs(math::Abs(GravitySpaceZ(PlaneConstraintNormal())) - 1.0) <= SmallNumber) {
        return false;
    }

    // 첫 점프는 늘 위 속도를 주고, 누르고 있는 동안은 dontFallBelowJumpZVelocityDuringJump면 그
    // 아래로 떨어지지 않게 한다.
    const int32 preJumpCount =
        WithCharacter(GetWorld(), CharacterOwner(), 0, [](Character& character) noexcept {
            return character.JumpCurrentCountPreJump();
        });
    if (preJumpCount == 0 || settings_.dontFallBelowJumpZVelocityDuringJump) {
        SetGravitySpaceZ(velocity_, math::Max(GravitySpaceZ(velocity_), settings_.jumpZVelocity));
    }

    SetMovementMode(MovementMode::Falling);
    return true;
}

void CharacterMovementComponent::NotifyJumpApex() noexcept {
    CallCharacter(GetWorld(), CharacterOwner(),
                  [](Character& character) noexcept { character.NotifyJumpApex(); });
}

// --- 낙하 ---

Vec3d CharacterMovementComponent::GetFallingLateralAcceleration(double deltaSeconds) noexcept {
    // UE GetFallingLateralAcceleration: 수평 가속만, air control로 줄이고 최대 가속으로 자른다.
    // root motion 중에는 줄이지 않는다.
    Vec3d fallAcceleration = ProjectToGravityFloor(acceleration_);
    if (!hasRootMotion_ && fallAcceleration.LengthSquared() > 0.0) {
        fallAcceleration = GetAirControl(deltaSeconds, settings_.airControl, fallAcceleration);
        fallAcceleration = math::ClampedToMaxSize(fallAcceleration, MaxAcceleration());
    }

    return fallAcceleration;
}

Vec3d CharacterMovementComponent::GetAirControl(double deltaSeconds, double tickAirControl,
                                                const Vec3d& fallAcceleration) noexcept {
    // UE GetAirControl.
    if (tickAirControl != 0.0) {
        tickAirControl = BoostAirControl(deltaSeconds, tickAirControl, fallAcceleration);
    }

    return fallAcceleration * tickAirControl;
}

double CharacterMovementComponent::BoostAirControl(double, double tickAirControl,
                                                   const Vec3d&) noexcept {
    // UE BoostAirControl: 거의 멈춘 수평 속도에서는 처음 조작을 키운다.
    if (settings_.airControlBoostMultiplier > 0.0 &&
        ProjectToGravityFloor(velocity_).LengthSquared() <
            settings_.airControlBoostVelocityThreshold *
                settings_.airControlBoostVelocityThreshold) {
        tickAirControl = math::Min(1.0, settings_.airControlBoostMultiplier * tickAirControl);
    }

    return tickAirControl;
}

bool CharacterMovementComponent::ShouldLimitAirControl(
    double, const Vec3d& fallAcceleration) const noexcept {
    return ProjectToGravityFloor(fallAcceleration).LengthSquared() > 0.0;
}

Vec3d CharacterMovementComponent::LimitAirControl(double, const Vec3d& fallAcceleration,
                                                  const HitResult& hit,
                                                  bool checkForValidLandingSpot) const noexcept {
    // UE LimitAirControl: 벽 쪽으로 미는 공중 조작은 벽을 따라서만.
    Vec3d result = fallAcceleration;
    if (hit.IsValidBlockingHit() && GravitySpaceZ(hit.normal) > VerticalSlopeNormalZ) {
        if (!checkForValidLandingSpot || !IsValidLandingSpot(hit.location, hit)) {
            if (Dot(fallAcceleration, hit.normal) < 0.0) {
                const Vec3d normal2D =
                    component_checks::SafeNormal(ProjectToGravityFloor(hit.normal));
                result = math::VectorPlaneProject(fallAcceleration, normal2D);
            }
        }
    } else if (hit.startPenetrating) {
        // 침투에서 빠져나가는 쪽만 허용한다.
        return Dot(result, hit.normal) > 0.0 ? result : Vec3d();
    }

    return result;
}

Vec3d CharacterMovementComponent::NewFallVelocity(const Vec3d& initialVelocity,
                                                  const Vec3d& gravity,
                                                  double deltaSeconds) const noexcept {
    // UE NewFallVelocity: 중력을 더하고 지금 물리 볼륨의 종단 속도로 자른다(35.14절).
    Vec3d result = initialVelocity;
    if (deltaSeconds > 0.0) {
        result = result + gravity * deltaSeconds;
        const double terminalLimit = math::Abs(PhysicsVolumeValues().terminalVelocity);
        if (result.LengthSquared() > terminalLimit * terminalLimit) {
            const Vec3d gravityDir = component_checks::SafeNormal(gravity);
            if (Dot(result, gravityDir) > terminalLimit) {
                result = math::PointPlaneProject(result, Vec3d(), gravityDir) +
                         gravityDir * terminalLimit;
            }
        }
    }

    return result;
}

Vec3d CharacterMovementComponent::HandleSlopeBoosting(const Vec3d& slideResult, const Vec3d& delta,
                                                      double time, const Vec3d& normal,
                                                      const HitResult& hit) const noexcept {
    // UE HandleSlopeBoosting: 경사에 미끄러져 원래보다 높이 오르지 않게 한다.
    Vec3d result = slideResult;
    const double resultZ = GravitySpaceZ(result);
    if (resultZ > 0.0) {
        const double zLimit = GravitySpaceZ(delta) * time;
        if (resultZ - zLimit > KindaSmallNumber) {
            if (zLimit > 0.0) {
                // 방향을 바꾸지 않게 벡터 전체를 줄인다.
                result = result * (zLimit / resultZ);
            } else {
                // 내려가던 중 위로 꺾이려 했으면 수평으로만.
                result = Vec3d();
            }

            // 남은 몫은 면에 평행한 수평 이동으로.
            const Vec3d remainderXY = ProjectToGravityFloor(slideResult - result);
            const Vec3d normalXY = component_checks::SafeNormal(ProjectToGravityFloor(normal));
            result =
                result + PawnMovementComponent::ComputeSlideVector(remainderXY, 1.0, normalXY, hit);
        }
    }

    return result;
}

Vec3d CharacterMovementComponent::ComputeSlideVector(const Vec3d& delta, double time,
                                                     const Vec3d& normal,
                                                     const HitResult& hit) const noexcept {
    // UE ComputeSlideVector 재정의: 떨어지는 중엔 경사로 솟구치지 않게.
    Vec3d result = PawnMovementComponent::ComputeSlideVector(delta, time, normal, hit);
    if (IsFalling()) {
        result = HandleSlopeBoosting(result, delta, time, normal, hit);
    }

    return result;
}

void CharacterMovementComponent::PhysFalling(double deltaSeconds, int32 iterations) noexcept {
    // UE PhysFalling(CMC — root motion·움직이는 base 속도·헤엄 진입 제외).
    if (deltaSeconds < MinTickTime) {
        return;
    }

    const Vec3d fallAcceleration =
        ProjectToGravityFloor(GetFallingLateralAcceleration(deltaSeconds));
    const bool limitedAirControl = ShouldLimitAirControl(deltaSeconds, fallAcceleration);
    double remaining = deltaSeconds;
    while (remaining >= MinTickTime && iterations < settings_.maxSimulationIterations) {
        ++iterations;
        double timeTick = SimulationTimeStep(remaining, iterations);
        remaining -= timeTick;
        const Vec3d oldLocation = UpdatedLocation();
        const Quatd pawnRotation = UpdatedRotation();
        justTeleported_ = false;
        const Vec3d oldVelocity = velocity_;
        const double maxDecel = MaxBrakingDeceleration();
        // 수평 속도만 공중 조작으로 계산한다(가속은 잠시 공중 가속으로).
        {
            const Vec3d savedAcceleration = acceleration_;
            acceleration_ = fallAcceleration;
            if (hasCustomGravity_) {
                velocity_ = ProjectToGravityFloor(velocity_);
                const Vec3d gravityRelativeOffset = oldVelocity - velocity_;
                CalcVelocity(timeTick, settings_.fallingLateralFriction, false, maxDecel);
                velocity_ = velocity_ + gravityRelativeOffset;
            } else {
                velocity_.z = 0.0;
                CalcVelocity(timeTick, settings_.fallingLateralFriction, false, maxDecel);
                velocity_.z = oldVelocity.z;
            }

            acceleration_ = savedAcceleration;
        }

        // 지금 중력이다.
        const Vec3d gravity = -gravityDirection_ * GravityZ();
        double gravityTime = timeTick;
        // 점프가 미는 동안은 중력이 달라질 수 있다.
        bool endingJumpForce = false;
        const double jumpForceRemaining =
            WithCharacter(GetWorld(), CharacterOwner(), 0.0, [](Character& character) noexcept {
                return character.JumpForceTimeRemaining();
            });
        if (jumpForceRemaining > 0.0) {
            const double jumpForceTime = math::Min(jumpForceRemaining, timeTick);
            gravityTime = settings_.applyGravityWhileJumping
                              ? timeTick
                              : math::Max(0.0, timeTick - jumpForceTime);
            CallCharacter(GetWorld(), CharacterOwner(), [&](Character& character) noexcept {
                character.SetJumpForceTimeRemaining(jumpForceRemaining - jumpForceTime);
                if (character.JumpForceTimeRemaining() <= 0.0) {
                    character.ResetJumpState();
                    endingJumpForce = true;
                }
            });
        }

        velocity_ = NewFallVelocity(velocity_, gravity, gravityTime);
        // root motion은 수평 속도만 정하고 중력은 그대로 받는다.
        ApplyRootMotionToVelocity();
        // 꼭대기를 정확히 지나도록 substep한다(UE CVar ForceJumpPeakSubstep 1).
        const double oldVelocityZ = GravitySpaceZ(oldVelocity);
        if (oldVelocityZ > 0.0 && GravitySpaceZ(velocity_) <= 0.0 &&
            numJumpApexAttempts_ < settings_.maxJumpApexAttemptsPerSimulation) {
            const Vec3d derivedAccel = (velocity_ - oldVelocity) * (1.0 / timeTick);
            const double derivedAccelZ = GravitySpaceZ(derivedAccel);
            if (math::Abs(derivedAccelZ) > SmallNumber) {
                const double timeToApex = -oldVelocityZ / derivedAccelZ;
                if (timeToApex >= ApexTimeMinimum && timeToApex < timeTick) {
                    const Vec3d apexVelocity = oldVelocity + derivedAccel * timeToApex;
                    if (hasCustomGravity_) {
                        velocity_ = ProjectToGravityFloor(apexVelocity);
                    } else {
                        velocity_ = apexVelocity;
                        velocity_.z = 0.0;
                    }

                    // 꼭대기까지만 움직이고 남은 시간은 다음 반복으로 돌려준다.
                    remaining += timeTick - timeToApex;
                    timeTick = timeToApex;
                    --iterations;
                    ++numJumpApexAttempts_;
                }
            }
        }

        if (notifyApex_ && GravitySpaceZ(velocity_) < 0.0) {
            // 꼭대기를 지나 내려가기 시작했다.
            notifyApex_ = false;
            NotifyJumpApex();
        }

        // 중점 적분으로 위치 변화를 구한다.
        Vec3d adjusted = (oldVelocity + velocity_) * (0.5 * timeTick);
        if (endingJumpForce && !settings_.applyGravityWhileJumping) {
            // 일부는 등속, 일부는 중력 가속이다.
            const double nonGravityTime = math::Max(0.0, timeTick - gravityTime);
            adjusted =
                oldVelocity * nonGravityTime + (oldVelocity + velocity_) * (0.5 * gravityTime);
        }

        HitResult hit;
        (void)SafeMoveUpdatedComponent(adjusted, pawnRotation, true, hit, TeleportMode::None);
        if (!HasValidData()) {
            return;
        }

        double lastMoveTimeSlice = timeTick;
        double subTimeTickRemaining = timeTick * (1.0 - hit.time);
        if (IsSwimming()) {
            // 막 물에 들어갔다(UE PhysFalling — 35.14절).
            remaining += subTimeTickRemaining;
            StartSwimming(oldLocation, oldVelocity, timeTick, remaining, iterations);
            return;
        }

        if (!hit.blockingHit) {
            // 막히지 않았다 — 아래 수평 속도 정리로 간다.
        } else if (IsValidLandingSpot(UpdatedLocation(), hit)) {
            remaining += subTimeTickRemaining;
            ProcessLanded(hit, remaining, iterations);
            return;
        } else {
            // 충돌 굴절은 적분 이동이 아니라 마지막 속도로 구한다(중력 효과가 미끄러짐에 다
            // 들어가게).
            adjusted = velocity_ * timeTick;
            // 보통은 못 서는 자리지만 위 면을 찾을 수 있는지 본다.
            if (!hit.startPenetrating && ShouldCheckForValidLandingSpot(timeTick, adjusted, hit)) {
                const Vec3d pawnLocation = UpdatedLocation();
                FindFloorResult floor;
                FindFloor(pawnLocation, floor, false);
                if (!floor.lineTrace && floor.IsWalkableFloor() &&
                    IsValidLandingSpot(pawnLocation, floor.hitResult)) {
                    remaining += subTimeTickRemaining;
                    ProcessLanded(floor.hitResult, remaining, iterations);
                    return;
                }
            }

            HandleImpact(hit, lastMoveTimeSlice, adjusted);
            if (!HasValidData() || !IsFalling()) {
                return;
            }

            // 닿은 것에 따라 공중 조작을 제한한다.
            Vec3d velocityNoAirControl = oldVelocity;
            Vec3d airControlAccel = acceleration_;
            if (limitedAirControl) {
                const Vec3d savedAcceleration = acceleration_;
                const Vec3d savedVelocity = velocity_;
                acceleration_ = Vec3d();
                velocity_ = oldVelocity;
                if (hasCustomGravity_) {
                    velocity_ = ProjectToGravityFloor(velocity_);
                    const Vec3d gravityRelativeOffset = oldVelocity - velocity_;
                    CalcVelocity(timeTick, settings_.fallingLateralFriction, false, maxDecel);
                    velocityNoAirControl = velocity_ + gravityRelativeOffset;
                } else {
                    velocity_.z = 0.0;
                    CalcVelocity(timeTick, settings_.fallingLateralFriction, false, maxDecel);
                    velocityNoAirControl = Vec3d(velocity_.x, velocity_.y, oldVelocity.z);
                }

                velocityNoAirControl = NewFallVelocity(velocityNoAirControl, gravity, gravityTime);
                acceleration_ = savedAcceleration;
                velocity_ = savedVelocity;
                airControlAccel = (velocity_ - velocityNoAirControl) * (1.0 / timeTick);
                const Vec3d airControlDeltaV =
                    LimitAirControl(lastMoveTimeSlice, airControlAccel, hit, false) *
                    lastMoveTimeSlice;
                adjusted = (velocityNoAirControl + airControlDeltaV) * lastMoveTimeSlice;
            }

            const Vec3d oldHitNormal = hit.normal;
            const Vec3d oldHitImpactNormal = hit.impactNormal;
            Vec3d delta = ComputeSlideVector(adjusted, 1.0 - hit.time, oldHitNormal, hit);
            // 굴절 뒤 속도다. 시뮬레이션하는 상대면 그 접점 속도에 맞춘다(UE CVar
            // p.UseTargetVelocityOnImpact 1).
            if (!velocity_.IsNearlyZero(KindaSmallNumber) && IsSimulatedBase(hit.component)) {
                const Vec3d contactVelocity =
                    MovementBaseVelocity(hit.component) +
                    MovementBaseTangentialVelocity(hit.component, hit.impactPoint);
                velocity_ = DeflectedVelocity(
                    velocity_ -
                    hit.impactNormal * Dot(velocity_ - contactVelocity, hit.impactNormal));
            } else if (subTimeTickRemaining > KindaSmallNumber && !justTeleported_) {
                velocity_ = DeflectedVelocity(delta * (1.0 / subTimeTickRemaining));
            }

            if (subTimeTickRemaining > KindaSmallNumber && Dot(delta, adjusted) > 0.0) {
                // 굴절 방향으로 간다.
                (void)SafeMoveUpdatedComponent(delta, pawnRotation, true, hit, TeleportMode::None);
                if (hit.blockingHit) {
                    // 두 번째 벽이다.
                    lastMoveTimeSlice = subTimeTickRemaining;
                    subTimeTickRemaining = subTimeTickRemaining * (1.0 - hit.time);
                    if (IsValidLandingSpot(UpdatedLocation(), hit)) {
                        remaining += subTimeTickRemaining;
                        ProcessLanded(hit, remaining, iterations);
                        return;
                    }

                    HandleImpact(hit, lastMoveTimeSlice, delta);
                    if (!HasValidData() || !IsFalling()) {
                        return;
                    }

                    // 마지막 이동은 공중 조작 없이 굴절을 다시 구한다.
                    if (limitedAirControl && GravitySpaceZ(hit.normal) > VerticalSlopeNormalZ) {
                        const Vec3d lastMoveNoAirControl = velocityNoAirControl * lastMoveTimeSlice;
                        delta = ComputeSlideVector(lastMoveNoAirControl, 1.0, oldHitNormal, hit);
                    }

                    const Vec3d preTwoWallDelta = delta;
                    TwoWallAdjust(delta, hit, oldHitNormal);
                    // 예각 모서리에서 위로 솟구치지 않게 한다.
                    delta = HandleSlopeBoosting(delta, preTwoWallDelta, 1.0 - hit.time, hit.normal,
                                                hit);
                    // 공중 조작은 둘째 벽을 따라서만, 첫 벽으로 되돌아가지 않게.
                    if (limitedAirControl) {
                        const Vec3d airControlDeltaV =
                            LimitAirControl(subTimeTickRemaining, airControlAccel, hit, false) *
                            subTimeTickRemaining;
                        if (Dot(airControlDeltaV, oldHitNormal) > 0.0) {
                            delta = delta + airControlDeltaV * subTimeTickRemaining;
                        }
                    }

                    if (subTimeTickRemaining > KindaSmallNumber && !justTeleported_) {
                        velocity_ = DeflectedVelocity(delta * (1.0 / subTimeTickRemaining));
                    }

                    // 둘 다 못 서는 두 경사 사이(도랑)에 끼었는지다.
                    const bool ditch = GravitySpaceZ(oldHitImpactNormal) > 0.0 &&
                                       GravitySpaceZ(hit.impactNormal) > 0.0 &&
                                       math::Abs(GravitySpaceZ(delta)) <= KindaSmallNumber &&
                                       Dot(hit.impactNormal, oldHitImpactNormal) < 0.0;
                    (void)SafeMoveUpdatedComponent(delta, pawnRotation, true, hit,
                                                   TeleportMode::None);
                    if (hit.time == 0.0) {
                        // 끼였으면 옆으로 비켜 본다.
                        Vec3d sideDelta = component_checks::SafeNormal(
                            ProjectToGravityFloor(oldHitNormal + hit.impactNormal));
                        if (sideDelta.IsNearlyZero(KindaSmallNumber)) {
                            if (hasCustomGravity_) {
                                const Vec3d relative = RotateWorldToGravity(oldHitNormal);
                                sideDelta = component_checks::SafeNormal(
                                    RotateGravityToWorld(Vec3d(relative.y, -relative.x, 0.0)));
                            } else {
                                sideDelta = component_checks::SafeNormal(
                                    Vec3d(oldHitNormal.y, -oldHitNormal.x, 0.0));
                            }
                        }

                        (void)SafeMoveUpdatedComponent(sideDelta, pawnRotation, true, hit,
                                                       TeleportMode::None);
                    }

                    if (ditch || IsValidLandingSpot(UpdatedLocation(), hit) || hit.time == 0.0) {
                        remaining = 0.0;
                        ProcessLanded(hit, remaining, iterations);
                        return;
                    }

                    if (PerchRadiusThreshold() > 0.0 && hit.time == 1.0 &&
                        GravitySpaceZ(oldHitImpactNormal) >= settings_.walkableFloorZ) {
                        // perch 반지름 안 가상의 도랑에 있을 수 있다 — 조금 흔들어 빼낸다.
                        const Vec3d pawnLocation = UpdatedLocation();
                        const double zMoved = math::Abs(GravitySpaceZ(pawnLocation - oldLocation));
                        const double moved2D =
                            ProjectToGravityFloor(pawnLocation - oldLocation).Length();
                        if (zMoved <= DitchMaxZMovedPerSecond * timeTick &&
                            moved2D <= DitchMaxMoved2DPerSecond * timeTick) {
                            Vec3d relative = RotateWorldToGravity(velocity_);
                            relative.x += DitchRandomSpeedFraction * MaxSpeed() *
                                          (random_.NextDouble01() - 0.5);
                            relative.y += DitchRandomSpeedFraction * MaxSpeed() *
                                          (random_.NextDouble01() - 0.5);
                            relative.z =
                                math::Max(settings_.jumpZVelocity * DitchRandomSpeedFraction,
                                          DitchMinUpSpeed);
                            velocity_ = RotateGravityToWorld(relative);
                            (void)SafeMoveUpdatedComponent(velocity_ * timeTick, pawnRotation, true,
                                                           hit, TeleportMode::None);
                        }
                    }
                }
            }
        }

        // 수평 속도가 아주 작으면 버린다.
        if (ProjectToGravityFloor(velocity_).LengthSquared() <= FallingHorizontalStopSquared) {
            velocity_ = GravitySpaceComponentZ(velocity_);
        }
    }
}

void CharacterMovementComponent::ProcessLanded(const HitResult& hit, double remainingTime,
                                               int32 iterations) noexcept {
    // UE ProcessLanded: Character 착지 알림 → 땅 모드 → 남은 시간을 새 모드로.
    CallCharacter(GetWorld(), CharacterOwner(),
                  [&hit](Character& character) noexcept { character.NotifyLanded(hit); });
    if (IsFalling()) {
        SetPostLandedPhysics(hit);
    }

    // 경로 추종에 착지를 알린다(UE CMC:6403 — 다음 물리 시작 전).
    NotifyPathFollowingLanded();
    StartNewPhysics(remainingTime, iterations);
}

void CharacterMovementComponent::SetPostLandedPhysics(const HitResult& hit) noexcept {
    // UE SetPostLandedPhysics: 물 볼륨이면 헤엄, 아니면 땅 모드로 바꾸고 착지한 body를 민다.
    if (CharacterOwner().IsNull()) {
        return;
    }

    if (CanEverSwim() && IsInWater()) {
        SetMovementMode(MovementMode::Swimming);
        return;
    }

    const Vec3d preImpactAccel =
        acceleration_ + (IsFalling() ? -gravityDirection_ * GravityZ() : Vec3d());
    const Vec3d preImpactVelocity = velocity_;
    const MovementMode land = settings_.defaultLandMovementMode;
    if (land == MovementMode::Walking || land == MovementMode::NavWalking ||
        land == MovementMode::Falling) {
        SetMovementMode(groundMovementMode_);
    } else {
        SetDefaultMovementMode();
    }

    ApplyImpactPhysicsForces(hit, preImpactAccel, preImpactVelocity);
}

// --- 날기 ---

void CharacterMovementComponent::PhysFlying(double deltaSeconds, int32) noexcept {
    // UE PhysFlying(치트 비행 제외). 유체 마찰은 지금 물리 볼륨 값이다(35.14절).
    if (deltaSeconds < MinTickTime) {
        return;
    }

    const double friction = FluidFrictionScale * PhysicsVolumeValues().fluidFriction;
    CalcVelocity(deltaSeconds, friction, true, MaxBrakingDeceleration());
    ApplyRootMotionToVelocity();
    justTeleported_ = false;
    Vec3d oldLocation = UpdatedLocation();
    const Vec3d adjusted = velocity_ * deltaSeconds;
    HitResult hit;
    (void)SafeMoveUpdatedComponent(adjusted, UpdatedRotation(), true, hit, TeleportMode::None);
    if (hit.time < 1.0) {
        const Vec3d velocityDir = component_checks::SafeNormal(velocity_);
        const double upDown = Dot(velocityDir, gravityDirection_);
        bool steppedUp = false;
        if (math::Abs(GravitySpaceZ(hit.impactNormal)) < FlyingStepNormalZ &&
            upDown < FlyingStepMaxUpDown && upDown > FlyingStepMinUpDown && CanStepUp(hit)) {
            const double stepZ = GravitySpaceZ(UpdatedLocation());
            steppedUp = StepUp(gravityDirection_, adjusted * (1.0 - hit.time), hit, nullptr);
            if (steppedUp) {
                // 오른 높이를 속도에 넣지 않게 옛 위치를 같이 올린다.
                const double locationZ =
                    GravitySpaceZ(UpdatedLocation()) + (GravitySpaceZ(oldLocation) - stepZ);
                SetGravitySpaceZ(oldLocation, locationZ);
            }
        }

        if (!steppedUp) {
            HandleImpact(hit, deltaSeconds, adjusted);
            (void)SlideAlongSurface(adjusted, 1.0 - hit.time, hit.normal, hit, true);
        }
    }

    if (!justTeleported_ && !hasRootMotion_) {
        velocity_ = (UpdatedLocation() - oldLocation) * (1.0 / deltaSeconds);
    }
}

} // namespace rocks
