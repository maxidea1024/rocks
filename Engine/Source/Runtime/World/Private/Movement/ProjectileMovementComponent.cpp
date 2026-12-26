#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <World/ScopedMovementUpdate.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Movement/ProjectileMovementComponent.generated.h>
#include <World/Movement/ProjectileMovementComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>
#include <World/ComponentValueChecks.h>
#include <World/WorldLog.h>

// 발사체 이동이다(Docs/Design/EngineRuntime 26.5절 D4, 34.3절 CM12 충돌·bounce·미끄러짐).
namespace rocks {

ProjectileMovementComponent::ProjectileMovementComponent(Allocator& allocator) noexcept
    : MovementComponent(allocator), projectileStopped(allocator), projectileBounced(allocator) {
    // UE 생성자(ProjectileMovementComponent.cpp:18): Velocity = (1, 0, 0).
    velocity_ = Vec3d(1.0, 0.0, 0.0);
}

Result<void> ProjectileMovementComponent::SetInitialSpeed(double speed) noexcept {
    if (!math::IsFinite(speed) || speed < 0.0) {
        return component_checks::Invalid();
    }

    return AssignInitialSpeed(speed);
}

Result<void> ProjectileMovementComponent::SetMaxSpeed(double speed) noexcept {
    if (!math::IsFinite(speed) || speed < 0.0) {
        return component_checks::Invalid();
    }

    return AssignMaxSpeed(speed);
}

Result<void> ProjectileMovementComponent::SetProjectileGravityScale(double scale) noexcept {
    if (!math::IsFinite(scale)) {
        return component_checks::Invalid();
    }

    return AssignProjectileGravityScale(scale);
}

Result<void>
ProjectileMovementComponent::SetHomingAccelerationMagnitude(double magnitude) noexcept {
    if (!math::IsFinite(magnitude) || magnitude < 0.0) {
        return component_checks::Invalid();
    }

    return AssignHomingAccelerationMagnitude(magnitude);
}

Result<void> ProjectileMovementComponent::SetMaxSimulationTimeStep(double seconds) noexcept {
    if (!math::IsFinite(seconds) || seconds < MinSimulationTimeStep ||
        seconds > MaxSimulationTimeStepLimit) {
        return component_checks::Invalid();
    }

    return AssignMaxSimulationTimeStep(seconds);
}

Result<void> ProjectileMovementComponent::SetMaxSimulationIterations(int32 iterations) noexcept {
    if (iterations < 1 || iterations > MaxSimulationIterationsLimit) {
        return component_checks::Invalid();
    }

    return AssignMaxSimulationIterations(iterations);
}

Result<void> ProjectileMovementComponent::SetBounciness(double bounciness) noexcept {
    if (!math::IsFinite(bounciness) || bounciness < 0.0) {
        return component_checks::Invalid();
    }

    return AssignBounciness(bounciness);
}

Result<void> ProjectileMovementComponent::SetFriction(double friction) noexcept {
    if (!math::IsFinite(friction) || friction < 0.0) {
        return component_checks::Invalid();
    }

    return AssignFriction(friction);
}

Result<void>
ProjectileMovementComponent::SetBounceVelocityStopSimulatingThreshold(double speed) noexcept {
    if (!math::IsFinite(speed) || speed < 0.0) {
        return component_checks::Invalid();
    }

    return AssignBounceVelocityStopSimulatingThreshold(speed);
}

Result<void> ProjectileMovementComponent::SetMinFrictionFraction(double fraction) noexcept {
    if (!math::IsFinite(fraction) || fraction < 0.0 || fraction > 1.0) {
        return component_checks::Invalid();
    }

    return AssignMinFrictionFraction(fraction);
}

Result<void> ProjectileMovementComponent::SetBounceAdditionalIterations(int32 iterations) noexcept {
    if (iterations < 0 || iterations > MaxBounceAdditionalIterations) {
        return component_checks::Invalid();
    }

    return AssignBounceAdditionalIterations(iterations);
}

double ProjectileMovementComponent::GravityZ() const noexcept {
    // UE GetGravityZ(ProjectileMovementComponent.cpp:533).
    return projectileGravityScale_ != 0.0 ? MovementComponent::GravityZ() * projectileGravityScale_
                                          : 0.0;
}

void ProjectileMovementComponent::AddForce(const Vec3d& force) noexcept {
    if (component_checks::FiniteVector(force)) {
        pendingForce_ = pendingForce_ + force;
    }
}

void ProjectileMovementComponent::ClearPendingForce(bool clearImmediateForce) noexcept {
    pendingForce_ = Vec3d();
    if (clearImmediateForce) {
        pendingForceThisUpdate_ = Vec3d();
    }
}

Vec3d ProjectileMovementComponent::ComputeAcceleration(const Vec3d&) const noexcept {
    // UE ComputeAcceleration(:495): 중력 + 이번 갱신 힘 + homing.
    Vec3d acceleration(0.0, 0.0, GravityZ());
    acceleration = acceleration + pendingForceThisUpdate_;
    if (homing_ && !homingTarget_.IsNull() && HasWorld()) {
        auto target = GetWorld().With<SceneComponent>(
            homingTarget_, [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
        if (target) {
            acceleration =
                acceleration + component_checks::SafeNormal(target.Value() - UpdatedLocation()) *
                                   homingAccelerationMagnitude_;
        }
    }

    return acceleration;
}

Vec3d ProjectileMovementComponent::ComputeVelocity(const Vec3d& initialVelocity,
                                                   double deltaSeconds) const noexcept {
    // UE ComputeVelocity(:459).
    return LimitVelocity(initialVelocity + ComputeAcceleration(initialVelocity) * deltaSeconds);
}

Vec3d ProjectileMovementComponent::LimitVelocity(const Vec3d& velocity) const noexcept {
    // UE LimitVelocity(:469).
    Vec3d limited = velocity;
    if (MaxSpeed() > 0.0) {
        limited = math::ClampedToMaxSize(limited, MaxSpeed());
    }

    return ConstrainDirectionToPlane(limited);
}

bool ProjectileMovementComponent::IsVelocityUnderSimulationThreshold() const noexcept {
    return velocity_.LengthSquared() <
           bounceVelocityStopSimulatingThreshold_ * bounceVelocityStopSimulatingThreshold_;
}

Vec3d ProjectileMovementComponent::ComputeMoveDelta(const Vec3d& initialVelocity,
                                                    double deltaSeconds) const noexcept {
    // UE ComputeMoveDelta(:480): velocity Verlet.
    const Vec3d newVelocity = ComputeVelocity(initialVelocity, deltaSeconds);
    return initialVelocity * deltaSeconds + (newVelocity - initialVelocity) * (0.5 * deltaSeconds);
}

double ProjectileMovementComponent::SimulationTimeStep(double remainingSeconds,
                                                       int32 iteration) const noexcept {
    // UE GetSimulationTimeStep(:693): 최대 단계보다 길면 마지막 반복 전까지 반으로(최대 단계 이하).
    if (remainingSeconds > maxSimulationTimeStep_ && iteration < maxSimulationIterations_) {
        remainingSeconds = math::Min(maxSimulationTimeStep_, remainingSeconds * 0.5);
    }

    return math::Max(MinTickTime, remainingSeconds);
}

bool ProjectileMovementComponent::ShouldUseSubStepping() const noexcept {
    // UE HomingTargetComponent.IsValid(): 사라진 대상은 없는 것으로 본다.
    const bool target =
        homing_ && !homingTarget_.IsNull() && HasWorld() &&
        GetWorld().With<SceneComponent>(homingTarget_, [](SceneComponent&) noexcept {}).IsOk();
    return forceSubStepping_ || GravityZ() != 0.0 || target;
}

bool ProjectileMovementComponent::HasStoppedSimulation() const noexcept {
    return UpdatedComponent().IsNull() || !IsEnabled();
}

void ProjectileMovementComponent::StopSimulating(const HitResult& hit) noexcept {
    // UE StopSimulating(:540). 미끄러짐 상태도 처음으로 돌린다(UE는 남긴다 — 34.10절).
    velocity_ = Vec3d();
    pendingForce_ = Vec3d();
    pendingForceThisUpdate_ = Vec3d();
    sliding_ = false;
    previousHitTime_ = 1.0;
    previousHitNormal_ = Vec3d(0.0, 0.0, 1.0);
    UpdateComponentVelocity();
    (void)SetUpdatedComponent({});
    OnProjectileStop(hit);
    if (HasWorld()) {
        World& world = GetWorld();
        projectileStopped.Broadcast({world.Objects(), world.Access(), Handle()}, hit);
    }
}

bool ProjectileMovementComponent::CheckStillInWorld() noexcept {
    // UE CheckStillInWorld(:636–680).
    switch (UpdatedInWorld(true)) {
    case UpdatedWorldPresence::Inside:
        return true;
    case UpdatedWorldPresence::OutsideBounds:
        StopSimulating(HitResult{});
        return false;
    case UpdatedWorldPresence::Gone:
    case UpdatedWorldPresence::FellOut:
        break;
    }

    return false;
}

ProjectileHitHandling
ProjectileMovementComponent::HandleBlockingHit(const HitResult& hit, double timeTick,
                                               const Vec3d& moveDelta,
                                               double& subTickRemaining) noexcept {
    // UE HandleBlockingHit(:551).
    if (!CheckStillInWorld() || UpdatedOwner().IsNull()) {
        return ProjectileHitHandling::Abort;
    }

    HandleImpact(hit, timeTick, moveDelta);
    if (HasStoppedSimulation() || UpdatedOwner().IsNull()) {
        return ProjectileHitHandling::Abort;
    }

    if (hit.startPenetrating) {
        Log::Debug(LogWorld, "Projectile movement is stuck inside a blocking component");
        return ProjectileHitHandling::Abort;
    }

    subTickRemaining = timeTick * (1.0 - hit.time);
    return ProjectileHitHandling::Deflect;
}

Vec3d ProjectileMovementComponent::ComputeBounceResult(const HitResult& hit, double,
                                                       const Vec3d&) noexcept {
    // UE ComputeBounceResult(:576).
    Vec3d result = velocity_;
    const Vec3d normal = ConstrainNormalToPlane(hit.normal);
    const double intoSurface = Dot(result, normal);
    // 면으로 들어가거나 면과 평행할 때만 바꾼다.
    if (intoSurface <= 0.0) {
        const Vec3d projectedNormal = normal * -intoSurface;
        // 면에 평행한 성분만 남긴다.
        result = result + projectedNormal;
        // 마찰은 접선 성분에만 준다.
        double scaledFriction = friction_;
        if (bounceAngleAffectsFriction_ || sliding_) {
            const double speed = result.Length();
            // UE는 접선 속도 0이면 −d/0(무한·NaN)을 FMath::Clamp해 1이 된다 — 나누지 않고 1이다.
            const double fraction =
                speed > 0.0 ? math::Clamp(-intoSurface / speed, minFrictionFraction_, 1.0) : 1.0;
            scaledFriction = fraction * friction_;
        }

        result = result * math::Clamp(1.0 - scaledFriction, 0.0, 1.0);
        // 반발 계수는 면에 수직인 성분에만 준다.
        result = result + projectedNormal * math::Max(bounciness_, 0.0);
        result = LimitVelocity(result);
    }

    return result;
}

void ProjectileMovementComponent::HandleImpact(const HitResult& hit, double timeSlice,
                                               const Vec3d& moveDelta) noexcept {
    // UE HandleImpact(:605).
    bool stop = true;
    if (shouldBounce_) {
        const Vec3d oldVelocity = velocity_;
        velocity_ = ComputeBounceResult(hit, timeSlice, moveDelta);
        OnProjectileBounce(hit, oldVelocity);
        if (HasWorld()) {
            World& world = GetWorld();
            projectileBounced.Broadcast({world.Objects(), world.Access(), Handle()}, hit,
                                        oldVelocity);
        }

        // hook·이벤트가 이미 멈췄으면 멈춤을 다시 알리지 않는다(UE는 두 번 — 34.10절).
        if (HasStoppedSimulation()) {
            return;
        }

        // 받는 쪽이 속도나 임계를 바꿨을 수 있다.
        velocity_ = LimitVelocity(velocity_);
        stop = IsVelocityUnderSimulationThreshold();
    }

    if (stop) {
        StopSimulating(hit);
    }
}

bool ProjectileMovementComponent::HandleDeflection(HitResult& hit, const Vec3d& oldVelocity, int32,
                                                   double& subTickRemaining) noexcept {
    // UE HandleDeflection(:336).
    const Vec3d normal = ConstrainNormalToPlane(hit.normal);
    // 아주 짧은 시간에 여러 번 닿았는지다.
    const bool multiHit = previousHitTime_ < 1.0 && hit.time <= HitTimeTolerance;
    // HandleBlockingHit 뒤에도 속도가 벽으로 들어가면 벽을 따라 미끄러진다.
    sliding_ = (multiHit && Dot(previousHitNormal_, normal) >= CoincidentNormalCosine) ||
               Dot(component_checks::SafeNormal(velocity_), normal) <= SlidingDotTolerance;
    if (!sliding_) {
        return true;
    }

    if (multiHit && Dot(previousHitNormal_, normal) <= 0.0) {
        // 90° 이하 모서리: 두 면이 만나는 선을 따라 간다.
        const Vec3d direction = component_checks::SafeNormal(Cross(normal, previousHitNormal_));
        velocity_ = direction * Dot(velocity_, direction);
        if (Dot(oldVelocity, velocity_) < 0.0) {
            velocity_ = velocity_ * -1.0;
        }

        velocity_ = ConstrainDirectionToPlane(velocity_);
    } else {
        // 새 벽을 따라 간다.
        velocity_ = ComputeSlideVector(velocity_, 1.0, normal, hit);
    }

    if (IsVelocityUnderSimulationThreshold()) {
        StopSimulating(hit);
        return false;
    }

    // 속도가 면과 평행하다 — 남은 시간을 미끄러진다.
    if (subTickRemaining > HitTimeTolerance) {
        return HandleSliding(hit, subTickRemaining);
    }

    return true;
}

bool ProjectileMovementComponent::HandleSliding(HitResult& hit, double& subTickRemaining) noexcept {
    // UE HandleSliding(:389).
    const HitResult initialHit = hit;
    const Vec3d oldHitNormal = ConstrainDirectionToPlane(hit.normal);
    // 중력·가속을 다시 더하기 전에 지금 속도로 움직여 같은 면을 계속 치지 않게 한다.
    (void)SafeMoveUpdatedComponent(velocity_ * subTickRemaining, UpdatedRotation(), sweepCollision_,
                                   hit, TeleportMode::None);
    if (HasStoppedSimulation()) {
        return false;
    }

    if (hit.blockingHit) {
        // 두 번째 hit는 다음 반복에서 보통 bounce로 속도를 바꾼다.
        const double timeTick = subTickRemaining;
        subTickRemaining = timeTick * (1.0 - hit.time);
        if (HandleBlockingHit(hit, timeTick, velocity_ * timeTick, subTickRemaining) ==
                ProjectileHitHandling::Abort ||
            HasStoppedSimulation()) {
            return false;
        }

        return true;
    }

    // 남은 시간 뒤 속도다.
    const Vec3d postTickVelocity = ComputeVelocity(velocity_, subTickRemaining);
    // 다시 면 안쪽을 가리키면 면에 투영한 가속과 마찰을 준다.
    const Vec3d force = postTickVelocity - velocity_;
    const double forceDotNormal = Dot(force, oldHitNormal);
    if (forceDotNormal < 0.0) {
        const Vec3d projectedForce = math::VectorPlaneProject(force, oldHitNormal);
        const Vec3d newVelocity = velocity_ + projectedForce;
        const Vec3d frictionForce = component_checks::SafeNormal(newVelocity) *
                                    -math::Min(-forceDotNormal * friction_, newVelocity.Length());
        velocity_ = ConstrainDirectionToPlane(newVelocity + frictionForce);
    } else {
        velocity_ = postTickVelocity;
    }

    if (IsVelocityUnderSimulationThreshold()) {
        StopSimulating(initialHit);
        return false;
    }

    subTickRemaining = 0.0;
    return true;
}

Result<void> ProjectileMovementComponent::OnAwake() noexcept {
    if (auto base = MovementComponent::OnAwake(); !base) {
        return base;
    }

    // UE InitializeComponent(:83–124).
    if (velocity_.LengthSquared() > 0.0) {
        if (initialSpeed_ > 0.0) {
            velocity_ = component_checks::SafeNormal(velocity_) * initialSpeed_;
        }

        if (initialVelocityInLocalSpace_) {
            velocity_ = UpdatedRotation().RotateVector(velocity_);
        }

        if (rotationFollowsVelocity_ && !UpdatedComponent().IsNull() && !IsUpdatedMovedByServer()) {
            Rotator<double> facing = math::ToOrientationRotator(velocity_);
            if (rotationRemainsVertical_) {
                facing = Rotator<double>(0.0, Rotator<double>::NormalizeAxis(facing.yaw), 0.0);
            }

            const Vec3d location = UpdatedLocation();
            (void)GetWorld().With<SceneComponent>(
                UpdatedComponent(), [&](SceneComponent& scene) noexcept {
                    return scene.SetWorldLocationAndRotation(location, facing.ToQuaternion());
                });
        }

        UpdateComponentVelocity();
    }

    return Result<void>::Success();
}

void ProjectileMovementComponent::OnTick(const TickContext& context) noexcept {
    // UE TickComponent(:141–334).
    pendingForceThisUpdate_ = pendingForce_;
    pendingForce_ = Vec3d();
    // 기반 Tick이 먼저 사라진 대상을 푼다(Rotating과 같은 이유).
    MovementComponent::OnTick(context);
    if (HasStoppedSimulation() || ShouldSkipUpdate() || !simulationEnabled_) {
        return;
    }

    // 소유 Actor가 없거나 월드 밖이거나 물리가 대상을 움직이면 끝이다(UE ActorOwner·
    // CheckStillInWorld·IsSimulatingPhysics — :177).
    if (UpdatedOwner().IsNull() || !CheckStillInWorld() || IsUpdatedSimulatingPhysics()) {
        return;
    }

    double remaining = context.deltaSeconds;
    int32 impacts = 0;
    int32 bounces = 0;
    int32 iterations = 0;
    HitResult hit;
    // 시뮬레이션 반복 전체를 묶은 이동 갱신 범위로 감싼다(UE PMC:204 — 끄면 null 범위).
    const ScopedMovementUpdate scopedSimulation(
        GetWorld(), simulationUseScopedMovement_ ? UpdatedComponent() : ObjectHandle{});
    while (simulationEnabled_ && remaining >= MinTickTime &&
           iterations < maxSimulationIterations_ && !HasStoppedSimulation()) {
        ++iterations;
        // 긴 Tick은 포물선을 따라가도록 나눈다.
        const double step =
            ShouldUseSubStepping() ? SimulationTimeStep(remaining, iterations) : remaining;
        remaining -= step;
        hit = HitResult{};
        const Vec3d oldVelocity = velocity_;
        const Vec3d moveDelta = ComputeMoveDelta(oldVelocity, step);
        Quatd newRotation = UpdatedRotation();
        if (rotationFollowsVelocity_ && !oldVelocity.IsNearlyZero(RotationVelocityTolerance)) {
            newRotation = math::ToOrientationQuat(oldVelocity);
        }

        if (rotationFollowsVelocity_ && rotationRemainsVertical_) {
            auto rotator = Rotator<double>::TryFromQuaternion(newRotation);
            const double yaw = rotator ? Rotator<double>::NormalizeAxis(rotator.Value().yaw) : 0.0;
            newRotation = Rotator<double>(0.0, yaw, 0.0).ToQuaternion();
        }

        if (shouldBounce_) {
            // 튈 수 있으면 박힌 데서 빠져나와도 된다.
            (void)SafeMoveUpdatedComponent(moveDelta, newRotation, sweepCollision_, hit,
                                           TeleportMode::None);
        } else {
            // 튈 수 없으면 시작 겹침도 막는 hit다(멈춤 이벤트가 난다).
            MoveOptions options;
            options.neverIgnoreBlockingOverlaps = true;
            (void)MoveUpdatedComponentWith(moveDelta, newRotation, sweepCollision_, &hit, options);
        }

        // trigger가 파괴·정지시켰으면 끝이다.
        if (HasStoppedSimulation() || UpdatedOwner().IsNull()) {
            return;
        }

        if (!hit.blockingHit) {
            previousHitTime_ = 1.0;
            sliding_ = false;
            // 이동 중 이벤트가 속도를 바꾸지 않았을 때만 적분한다.
            if (velocity_ == oldVelocity) {
                velocity_ = ComputeVelocity(velocity_, step);
            }

            continue;
        }

        // hit까지 쓴 시간만큼의 끝 속도다.
        if (velocity_ == oldVelocity) {
            velocity_ = hit.time > HitTimeTolerance ? ComputeVelocity(oldVelocity, step * hit.time)
                                                    : oldVelocity;
        }

        ++impacts;
        double subTickRemaining = step * (1.0 - hit.time);
        const ProjectileHitHandling handling =
            HandleBlockingHit(hit, step, moveDelta, subTickRemaining);
        if (handling == ProjectileHitHandling::Abort || HasStoppedSimulation()) {
            break;
        }

        if (handling == ProjectileHitHandling::Deflect) {
            ++bounces;
            (void)HandleDeflection(hit, oldVelocity, bounces, subTickRemaining);
            previousHitTime_ = hit.time;
            previousHitNormal_ = ConstrainNormalToPlane(hit.normal);
        } else {
            // 이 hit를 무시한다.
            previousHitTime_ = 1.0;
        }

        // 충돌 뒤 남은 시간을 더 돈다. 처음 몇 번은 반복 수도 돌려준다.
        if (subTickRemaining >= MinTickTime) {
            remaining += subTickRemaining;
            if (impacts <= bounceAdditionalIterations_) {
                --iterations;
            }
        }
    }

    UpdateComponentVelocity();
}

uint32 ProjectileMovementComponent::RemapRegenerationHandles(ActorRegenerationRemap remap,
                                                             void* user) noexcept {
    const uint32 changed = RemapRegenerationHandle(homingTarget_, remap, user);
    return changed + MovementComponent::RemapRegenerationHandles(remap, user);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> ProjectileMovementComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<ProjectileMovementComponent>;
    if (field == Type::NotifyId<&ProjectileMovementComponent::initialSpeed_>()) {
        return AssignInitialSpeed(math::Max(initialSpeed_, 0.0));
    }

    if (field == Type::NotifyId<&ProjectileMovementComponent::maxSpeed_>()) {
        return AssignMaxSpeed(math::Max(maxSpeed_, 0.0));
    }

    if (field == Type::NotifyId<&ProjectileMovementComponent::homingAccelerationMagnitude_>()) {
        return AssignHomingAccelerationMagnitude(math::Max(homingAccelerationMagnitude_, 0.0));
    }

    if (field == Type::NotifyId<&ProjectileMovementComponent::bounciness_>()) {
        return AssignBounciness(math::Max(bounciness_, 0.0));
    }

    if (field == Type::NotifyId<&ProjectileMovementComponent::friction_>()) {
        return AssignFriction(math::Max(friction_, 0.0));
    }

    if (field ==
        Type::NotifyId<&ProjectileMovementComponent::bounceVelocityStopSimulatingThreshold_>()) {
        return AssignBounceVelocityStopSimulatingThreshold(
            math::Max(bounceVelocityStopSimulatingThreshold_, 0.0));
    }

    if (field == Type::NotifyId<&ProjectileMovementComponent::maxSimulationTimeStep_>()) {
        return AssignMaxSimulationTimeStep(
            math::Clamp(maxSimulationTimeStep_, MinSimulationTimeStep, MaxSimulationTimeStepLimit));
    }

    if (field == Type::NotifyId<&ProjectileMovementComponent::maxSimulationIterations_>()) {
        return AssignMaxSimulationIterations(
            math::Clamp(maxSimulationIterations_, 1, MaxSimulationIterationsLimit));
    }

    if (field == Type::NotifyId<&ProjectileMovementComponent::minFrictionFraction_>()) {
        return AssignMinFrictionFraction(math::Clamp(minFrictionFraction_, 0.0, 1.0));
    }

    if (field == Type::NotifyId<&ProjectileMovementComponent::bounceAdditionalIterations_>()) {
        return AssignBounceAdditionalIterations(
            math::Clamp(bounceAdditionalIterations_, 0, MaxBounceAdditionalIterations));
    }

    return MovementComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
