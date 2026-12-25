#include "CharacterMovementInternal.h"

#include <Base/Compiler.h>
#include <Collision/CollisionTypes.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/ScopeExit.h>
#include <Gameplay/Character.generated.h>
#include <Gameplay/Components/CharacterMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <World/ScopedMovementUpdate.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/Navigation/AvoidanceManager.h>
#include <World/Navigation/IRvoAvoidance.generated.h>
#include <World/Navigation/NavAvoidanceMask.generated.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/CapsuleComponent.generated.h>
#include <World/Primitives/CapsuleComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>

// CharacterMovementComponent 핵심이다(Docs/Design/EngineRuntime 35.3–35.5절 — UE
// CharacterMovementComponent.cpp): 설정, 중력, 모드 상태 머신, Tick 흐름, 속도·제동, 회전, 힘.
namespace rocks {

using character_movement::CallCharacter;
using character_movement::WithCharacter;

namespace {

// 끼인 자리 탈출 난수의 고정 seed다(UE FApp::bUseFixedSeed 동작 — 결정성, 35.7절).
constexpr uint64 CharacterMovementRandomSeed = 0x43484152'4d4f5645ull;

bool FiniteVec(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

bool NonNegative(double value) noexcept {
    return math::IsFinite(value) && value >= 0.0;
}

// UE GetAxisDeltaRotation(CMC:6596): 음수 회전 속도는 즉시(360).
double AxisDeltaRotation(double rate, double deltaSeconds) noexcept {
    return rate >= 0.0 ? math::Min(rate * deltaSeconds, 360.0) : 360.0;
}

} // namespace

CharacterMovementComponent::CharacterMovementComponent(Allocator& allocator) noexcept
    : PawnMovementComponent(allocator), movementUpdated(allocator), waterLineHits_(allocator),
      random_(CharacterMovementRandomSeed), repulsionOverlaps_(allocator),
      capsuleQueryIgnoreActors_(allocator), baseTickPrerequisites_(allocator) {
}

// --- 설정 ---

#if ROCKS_WITH_EDITOR_DATA
namespace {

// SetSettings가 거부하는 유한한 값을 가까운 끝으로 옮긴다.
void ClampSettings(CharacterMovementSettings& s) noexcept {
    double* const nonNegative[] = {&s.maxAcceleration,
                                   &s.brakingFrictionFactor,
                                   &s.brakingFriction,
                                   &s.mass,
                                   &s.maxStepHeight,
                                   &s.groundFriction,
                                   &s.maxWalkSpeed,
                                   &s.maxWalkSpeedCrouched,
                                   &s.minAnalogWalkSpeed,
                                   &s.brakingDecelerationWalking,
                                   &s.perchRadiusThreshold,
                                   &s.perchAdditionalHeight,
                                   &s.ledgeCheckThreshold,
                                   &s.crouchedHalfHeight,
                                   &s.jumpZVelocity,
                                   &s.jumpOffJumpZFactor,
                                   &s.brakingDecelerationFalling,
                                   &s.airControl,
                                   &s.airControlBoostMultiplier,
                                   &s.airControlBoostVelocityThreshold,
                                   &s.fallingLateralFriction,
                                   &s.maxSwimSpeed,
                                   &s.brakingDecelerationSwimming,
                                   &s.maxOutOfWaterStepHeight,
                                   &s.outOfWaterZ,
                                   &s.maxFlySpeed,
                                   &s.brakingDecelerationFlying,
                                   &s.maxCustomMovementSpeed,
                                   &s.maxDepenetrationWithGeometry,
                                   &s.maxDepenetrationWithPawn,
                                   &s.standingDownwardForceScale,
                                   &s.initialPushForceFactor,
                                   &s.pushForceFactor,
                                   &s.touchForceFactor,
                                   &s.repulsionForce};
    for (double* const value : nonNegative) {
        *value = math::Max(*value, 0.0);
    }

    using Movement = CharacterMovementComponent;
    s.brakingSubStepTime = math::Clamp(s.brakingSubStepTime, Movement::MinBrakingSubStepSetting,
                                       Movement::MaxBrakingSubStepSetting);
    s.walkableFloorZ = math::Clamp(s.walkableFloorZ, 0.0, 1.0);
    s.maxSimulationTimeStep = math::Clamp(s.maxSimulationTimeStep, Movement::MinSimulationTimeStep,
                                          Movement::MaxSimulationTimeStepLimit);
    s.maxSimulationIterations =
        math::Clamp(s.maxSimulationIterations, 1, Movement::MaxSimulationIterationsLimit);
    s.maxJumpApexAttemptsPerSimulation =
        math::Clamp(s.maxJumpApexAttemptsPerSimulation, 1, Movement::MaxJumpApexAttemptsLimit);
    s.avoidanceConsiderationRadius = math::Max(s.avoidanceConsiderationRadius, 0.0f);
}

} // namespace
#endif

Result<void>
CharacterMovementComponent::SetSettings(const CharacterMovementSettings& settings) noexcept {
    const CharacterMovementSettings& s = settings;
    const bool valid =
        math::IsFinite(s.gravityScale) && NonNegative(s.maxAcceleration) &&
        NonNegative(s.brakingFrictionFactor) && NonNegative(s.brakingFriction) &&
        math::IsFinite(s.brakingSubStepTime) && s.brakingSubStepTime >= MinBrakingSubStepSetting &&
        s.brakingSubStepTime <= MaxBrakingSubStepSetting && NonNegative(s.mass) &&
        NonNegative(s.maxStepHeight) && math::IsFinite(s.walkableFloorZ) &&
        s.walkableFloorZ >= 0.0 && s.walkableFloorZ <= 1.0 && NonNegative(s.groundFriction) &&
        NonNegative(s.maxWalkSpeed) && NonNegative(s.maxWalkSpeedCrouched) &&
        NonNegative(s.minAnalogWalkSpeed) && NonNegative(s.brakingDecelerationWalking) &&
        NonNegative(s.perchRadiusThreshold) && NonNegative(s.perchAdditionalHeight) &&
        NonNegative(s.ledgeCheckThreshold) && NonNegative(s.crouchedHalfHeight) &&
        NonNegative(s.jumpZVelocity) && NonNegative(s.jumpOffJumpZFactor) &&
        NonNegative(s.brakingDecelerationFalling) && NonNegative(s.airControl) &&
        NonNegative(s.airControlBoostMultiplier) &&
        NonNegative(s.airControlBoostVelocityThreshold) && NonNegative(s.fallingLateralFriction) &&
        NonNegative(s.maxSwimSpeed) && NonNegative(s.brakingDecelerationSwimming) &&
        math::IsFinite(s.buoyancy) && NonNegative(s.maxOutOfWaterStepHeight) &&
        NonNegative(s.outOfWaterZ) && math::IsFinite(s.jumpOutOfWaterPitch) &&
        NonNegative(s.maxFlySpeed) && NonNegative(s.brakingDecelerationFlying) &&
        NonNegative(s.maxCustomMovementSpeed) && math::IsFinite(s.maxSimulationTimeStep) &&
        s.maxSimulationTimeStep >= MinSimulationTimeStep &&
        s.maxSimulationTimeStep <= MaxSimulationTimeStepLimit && s.maxSimulationIterations >= 1 &&
        s.maxSimulationIterations <= MaxSimulationIterationsLimit &&
        s.maxJumpApexAttemptsPerSimulation >= 1 &&
        s.maxJumpApexAttemptsPerSimulation <= MaxJumpApexAttemptsLimit &&
        NonNegative(s.maxDepenetrationWithGeometry) && NonNegative(s.maxDepenetrationWithPawn) &&
        math::IsFinite(s.rotationRate.pitch) && math::IsFinite(s.rotationRate.yaw) &&
        math::IsFinite(s.rotationRate.roll) && NonNegative(s.standingDownwardForceScale) &&
        NonNegative(s.initialPushForceFactor) && NonNegative(s.pushForceFactor) &&
        math::IsFinite(s.pushForcePointZOffsetFactor) && NonNegative(s.touchForceFactor) &&
        math::IsFinite(s.minTouchForce) && math::IsFinite(s.maxTouchForce) &&
        NonNegative(s.repulsionForce) && math::IsFinite(s.avoidanceConsiderationRadius) &&
        s.avoidanceConsiderationRadius >= 0.0f && math::IsFinite(s.avoidanceWeight) &&
        static_cast<uint8>(s.defaultLandMovementMode) <= static_cast<uint8>(MovementMode::Custom) &&
        static_cast<uint8>(s.defaultWaterMovementMode) <= static_cast<uint8>(MovementMode::Custom);
    if (!valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    // 회피 켬 바뀜은 등록·해제를 거친다(ApplyAvoidanceEnabled).
    const bool avoidance = settings_.useRvoAvoidance;
    ChangeFieldNow(EditEffect::Rebuild, &CharacterMovementComponent::AssignSettings, settings);
    if (settings_.useRvoAvoidance != avoidance) {
        ApplyAvoidanceEnabled();
    }

    return Result<void>::Success();
}

Result<void> CharacterMovementComponent::SetMaxWalkSpeed(double speed) noexcept {
    if (!NonNegative(speed)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return StoreSetting(&CharacterMovementSettings::maxWalkSpeed, speed);
}

Result<void> CharacterMovementComponent::SetJumpZVelocity(double velocity) noexcept {
    if (!NonNegative(velocity)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return StoreSetting(&CharacterMovementSettings::jumpZVelocity, velocity);
}

double CharacterMovementComponent::WalkableFloorAngle() const noexcept {
    // UE SetWalkableFloorZ: 각도 = acos(Z).
    return math::RadiansToDegrees(math::Acos(math::Clamp(settings_.walkableFloorZ, 0.0, 1.0)));
}

Result<void> CharacterMovementComponent::SetWalkableFloorAngle(double degrees) noexcept {
    // UE SetWalkableFloorAngle(CMC:7026): [0, 90]로 자르고 Z = cos.
    if (!math::IsFinite(degrees)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double angle = math::Clamp(degrees, 0.0, 90.0);
    return StoreSetting(&CharacterMovementSettings::walkableFloorZ,
                        math::Cos(math::DegreesToRadians(angle)));
}

// --- 중력(UE CharacterMovementComponent.h:1728–1743, CMC:4859) ---

Result<void> CharacterMovementComponent::SetGravityDirection(const Vec3d& direction) noexcept {
    if (!FiniteVec(direction)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Vec3d normalized = component_checks::SafeNormal(direction);
    if (normalized.IsNearlyZero(KindaSmallNumber)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (normalized.Equals(gravityDirection_, KindaSmallNumber)) {
        return Result<void>::Success();
    }

    gravityDirection_ = normalized;
    RefreshGravityTransforms();
    return Result<void>::Success();
}

void CharacterMovementComponent::RefreshGravityTransforms() noexcept {
    // UE SetGravityDirection의 변환 계산이다. 저장·편집으로 gravityDirection_만 들어온 경우에도
    // OnRegister가 부른다(로드 값이 0·비유한이면 기본 −Z로 두고 알린다).
    Vec3d direction = gravityDirection_;
    if (!FiniteVec(direction) ||
        component_checks::SafeNormal(direction).IsNearlyZero(KindaSmallNumber)) {
        Log::Warning(LogGameplay, "Character movement gravity direction is invalid; using -Z");
        direction = Vec3d(0.0, 0.0, -1.0);
    }

    gravityDirection_ = component_checks::SafeNormal(direction);
    worldToGravity_ = math::FindBetweenNormals(Vec3d(0.0, 0.0, 1.0), -gravityDirection_);
    gravityToWorld_ = worldToGravity_.Conjugate();
    hasCustomGravity_ = !gravityDirection_.Equals(Vec3d(0.0, 0.0, -1.0), KindaSmallNumber);
}

double CharacterMovementComponent::GravityZ() const noexcept {
    // UE GetGravityZ: 기반(World 중력) × gravityScale.
    return PawnMovementComponent::GravityZ() * settings_.gravityScale;
}

Vec3d CharacterMovementComponent::ProjectToGravityFloor(const Vec3d& vector) const noexcept {
    return math::VectorPlaneProject(vector, gravityDirection_);
}

double CharacterMovementComponent::GravitySpaceZ(const Vec3d& vector) const noexcept {
    return Dot(vector, -gravityDirection_);
}

Vec3d CharacterMovementComponent::GravitySpaceComponentZ(const Vec3d& vector) const noexcept {
    return gravityDirection_ * Dot(vector, gravityDirection_);
}

void CharacterMovementComponent::SetGravitySpaceZ(Vec3d& vector, double z) const noexcept {
    vector = ProjectToGravityFloor(vector) - gravityDirection_ * z;
}

Vec3d CharacterMovementComponent::RotateGravityToWorld(const Vec3d& vector) const noexcept {
    // UE RotateGravityToWorld는 WorldToGravityTransform으로 돈다(이름과 반대 — UE 그대로).
    return worldToGravity_.RotateVector(vector);
}

Vec3d CharacterMovementComponent::RotateWorldToGravity(const Vec3d& vector) const noexcept {
    return gravityToWorld_.RotateVector(vector);
}

// --- 유효성·도우미 ---

bool CharacterMovementComponent::HasValidData() const noexcept {
    // UE HasValidData: 대상·Character가 있고 대상이 살아 있다.
    return !UpdatedComponent().IsNull() && !CharacterOwner().IsNull() && HasWorld() &&
           !UpdatedOwner().IsNull();
}

bool CharacterMovementComponent::CapsuleSize(double& radius, double& halfHeight) const noexcept {
    if (UpdatedComponent().IsNull() || !HasWorld()) {
        return false;
    }

    auto size = GetWorld().With<CapsuleComponent>(
        UpdatedComponent(), [&](CapsuleComponent& capsule) noexcept {
            radius = static_cast<double>(capsule.ScaledCapsuleRadius());
            halfHeight = static_cast<double>(capsule.ScaledCapsuleHalfHeight());
        });
    return static_cast<bool>(size);
}

CollisionShape CharacterMovementComponent::PawnCapsuleShape() const noexcept {
    double radius = 0.0;
    double halfHeight = 0.0;
    (void)CapsuleSize(radius, halfHeight);
    return CollisionShape::Capsule(radius, halfHeight);
}

bool CharacterMovementComponent::IsUpdatedQueryCollisionEnabled() const noexcept {
    if (UpdatedComponent().IsNull() || !HasWorld()) {
        return false;
    }

    auto enabled = GetWorld().With<PrimitiveComponent>(
        UpdatedComponent(), [](PrimitiveComponent& primitive) noexcept {
            auto collision = primitive.TryResolveCollision();
            return collision && CollisionEnabledHasQuery(collision.Value().collisionEnabled);
        });
    return enabled && enabled.Value();
}

bool CharacterMovementComponent::SweepCapsule(const Vec3d& start, const Vec3d& end,
                                              const Quatd& rotation, const CollisionShape& shape,
                                              HitResult& outHit) const noexcept {
    // UE SweepSingleByChannel(대상 object type·응답, 소유 Actor 무시 — InitCollisionParams).
    outHit = HitResult{};
    if (UpdatedComponent().IsNull() || !HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    bool blocked = false;
    (void)world.With<PrimitiveComponent>(
        UpdatedComponent(), [&](PrimitiveComponent& primitive) noexcept {
            auto collision = primitive.TryResolveCollision();
            if (!collision) {
                return;
            }

            const ObjectHandle owner = primitive.GetOwner();
            QueryParams params;
            params.ignoreActors = Span<const ObjectHandle>(&owner, 1);
            params.ignoreComponents = primitive.MoveIgnoreComponents();
            blocked = ShapeTraceFirst(
                world, start, end, rotation, shape,
                QueryFilter::ByChannel(collision.Value().objectType, collision.Value().responses),
                params, outHit);
        });
    return blocked;
}

bool CharacterMovementComponent::LineTraceFloor(const Vec3d& start, const Vec3d& end,
                                                HitResult& outHit) const noexcept {
    // UE LineTraceSingleByChannel(바닥 line — 같은 조건).
    outHit = HitResult{};
    if (UpdatedComponent().IsNull() || !HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    bool blocked = false;
    (void)world.With<PrimitiveComponent>(
        UpdatedComponent(), [&](PrimitiveComponent& primitive) noexcept {
            auto collision = primitive.TryResolveCollision();
            if (!collision) {
                return;
            }

            const ObjectHandle owner = primitive.GetOwner();
            QueryParams params;
            params.ignoreActors = Span<const ObjectHandle>(&owner, 1);
            params.ignoreComponents = primitive.MoveIgnoreComponents();
            blocked = LineTraceFirst(
                world, start, end,
                QueryFilter::ByChannel(collision.Value().objectType, collision.Value().responses),
                params, outHit);
        });
    return blocked;
}

bool CharacterMovementComponent::HasController() const noexcept {
    if (CharacterOwner().IsNull() || !HasWorld()) {
        return false;
    }

    return WithCharacter(GetWorld(), CharacterOwner(), false, [](Character& character) noexcept {
        return !character.ControllerHandle().IsNull();
    });
}

bool CharacterMovementComponent::IsLocallyControlled() const noexcept {
    // UE IsLocallyControlled: Controller가 있고 그 Controller가 로컬이다.
    const ObjectHandle controller = ControllerHandle();
    if (controller.IsNull() || !HasWorld()) {
        return false;
    }

    auto local = GetWorld().With<Controller>(
        controller, [](Controller& value) noexcept { return value.IsLocalController(); });
    return local && local.Value();
}

Result<void> CharacterMovementComponent::SetUpdatedComponent(ObjectHandle component) noexcept {
    // UE SetUpdatedComponent(CMC:988): Character의 capsule만, 이동 중이면 끝에 바꾼다.
    if (!component.IsNull() && HasWorld()) {
        World& world = GetWorld();
        auto owner = world.With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (owner.Value().IsNull() ||
            !world.With<Character>(owner.Value(), [](Character&) noexcept {}) ||
            !world.With<CapsuleComponent>(component, [](CapsuleComponent&) noexcept {})) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    if (movementInProgress_) {
        deferUpdateMoveComponent_ = true;
        deferredUpdatedComponent_ = component;
        return Result<void>::Success();
    }

    deferUpdateMoveComponent_ = false;
    deferredUpdatedComponent_ = {};
    const ObjectHandle old = UpdatedComponent();
    if (auto base = PawnMovementComponent::SetUpdatedComponent(component); !base) {
        return base;
    }

    if (!(UpdatedComponent() == old)) {
        ClearAccumulatedForces();
        // 닿음 구독을 새 대상으로 옮긴다(UE SetUpdatedComponent의 OnComponentBeginOverlap).
        SubscribeCapsuleTouch();
    }

    // 회피가 켜져 있으면 다시 등록한다(UE SetUpdatedComponent CMC:1050 — 옛 id는 지워 유령 자료를
    // 남기지 않는다, 10.13절).
    if (settings_.useRvoAvoidance && !UpdatedComponent().IsNull() && HasWorld()) {
        AvoidanceManager* avoidance = GetWorld().GetSubsystem<AvoidanceManager>();
        if (avoidance != nullptr && avoidanceRegistered_) {
            avoidance->RemoveAvoidanceObject(avoidanceUid_);
            avoidanceRegistered_ = false;
        }

        (void)RegisteredAvoidance();
    }

    if (UpdatedComponent().IsNull()) {
        // UE StopActiveMovement.
        acceleration_ = Vec3d();
        velocity_ = Vec3d();
        hasRequestedVelocity_ = false;
    }

    return Result<void>::Success();
}

Result<void> CharacterMovementComponent::OnRegister() noexcept {
    // 저장·편집으로 들어온 값을 검사하고 중력 변환을 다시 만든다(setter를 거치지 않았다). 기반이
    // 소유 root(capsule)를 갱신 대상으로 잡은 뒤 위치를 기록한다.
    if (!SetSettings(settings_)) {
        Log::Warning(LogGameplay, "Character movement settings are out of range; using defaults");
        settings_ = CharacterMovementSettings{};
    }

    RefreshGravityTransforms();
    if (auto base = PawnMovementComponent::OnRegister(); !base) {
        return base;
    }

    lastUpdateLocation_ = UpdatedLocation();
    // 닿은 시뮬레이션 상대를 미는 구독이다(UE CapsuleTouched — 35.12절).
    SubscribeCapsuleTouch();
    return Result<void>::Success();
}

void CharacterMovementComponent::OnUnregister() noexcept {
    // 구독과 Tick 간선을 뗀다.
    UnsubscribeCapsuleTouch();
    SetRootMotionProvider({});
    SetBase({});
    PawnMovementComponent::OnUnregister();
}

// --- 이동 모드(UE CMC:1319–1450) ---

void CharacterMovementComponent::SetMovementMode(MovementMode mode, uint8 customMode) noexcept {
    if (mode != MovementMode::Custom) {
        customMode = 0;
    }

    // 내비게이션 데이터가 없으면 NavWalking 대신 Walking이다(UE GetNavData — CR30 전에는 늘).
    if (mode == MovementMode::NavWalking) {
        mode = MovementMode::Walking;
    }

    if (movementMode_ == mode &&
        (mode != MovementMode::Custom || customMode == customMovementMode_)) {
        return;
    }

    const MovementMode previous = movementMode_;
    const uint8 previousCustom = customMovementMode_;
    movementMode_ = mode;
    customMovementMode_ = customMode;
    // 대상이 생기기 전에도 모드는 정할 수 있다.
    if (!HasValidData()) {
        return;
    }

    OnMovementModeChanged(previous, previousCustom);
}

void CharacterMovementComponent::OnMovementModeChanged(MovementMode previousMode,
                                                       uint8 previousCustomMode) noexcept {
    // UE OnMovementModeChanged(CMC:1407 — NavWalking 분기 제외).
    if (!HasValidData()) {
        return;
    }

    if (movementMode_ == MovementMode::Walking) {
        // 걷기는 바닥 평면 속도만, 걸을 수 있는 바닥과 base가 있어야 한다.
        velocity_ = math::VectorPlaneProject(velocity_, -gravityDirection_);
        crouchMaintainsBaseLocation_ = true;
        groundMovementMode_ = movementMode_;
        FindFloor(UpdatedLocation(), currentFloor_, false);
        AdjustFloorHeight();
        SetBaseFromFloor(currentFloor_);
    } else {
        currentFloor_.Clear();
        crouchMaintainsBaseLocation_ = false;
        if (movementMode_ == MovementMode::Falling) {
            // base 속도를 물려받는다(공중에서도 base에 머물면 떠날 때 — 35.12절).
            if (!settings_.stayBasedInAir) {
                ApplyImpartedMovementBaseVelocity();
            }

            CallCharacter(GetWorld(), CharacterOwner(),
                          [](Character& character) noexcept { character.NotifyFalling(); });
        }

        if (!IsFalling() || !settings_.stayBasedInAir) {
            SetBase({});
        }

        if (movementMode_ == MovementMode::None) {
            // 속도와 대기 이벤트를 버린다(UE
            // StopMovementKeepPathing·ResetJumpState·ClearAccumulatedForces).
            velocity_ = Vec3d();
            acceleration_ = Vec3d();
            UpdateComponentVelocity();
            CallCharacter(GetWorld(), CharacterOwner(),
                          [](Character& character) noexcept { character.ResetJumpState(); });
            ClearAccumulatedForces();
        }
    }

    // 경로 추종에 떨어짐 시작을 알린다(UE CMC:1483 — Character 알림 전).
    if (movementMode_ == MovementMode::Falling && previousMode != MovementMode::Falling) {
        NotifyPathFollowingStartedFalling();
    }

    CallCharacter(GetWorld(), CharacterOwner(), [&](Character& character) noexcept {
        character.NotifyMovementModeChanged(previousMode, previousCustomMode);
    });
}

void CharacterMovementComponent::SetDefaultMovementMode() noexcept {
    // UE SetDefaultMovementMode(CMC:1319): 물 볼륨 안이면 기본 물 모드다(35.14절).
    if (CanEverSwim() && IsInWater()) {
        SetMovementMode(settings_.defaultWaterMovementMode);
    } else if (CharacterOwner().IsNull() || movementMode_ != settings_.defaultLandMovementMode) {
        const double savedVelocityZ = GravitySpaceZ(velocity_);
        SetMovementMode(settings_.defaultLandMovementMode);
        // 걷기가 이 자리에서 실패하면(바닥 없음) 한 프레임 늦지 않게 바로 떨어진다.
        if (movementMode_ == MovementMode::Walking && movementBase_.IsNull()) {
            SetGravitySpaceZ(velocity_, savedVelocityZ);
            SetMovementMode(MovementMode::Falling);
        }
    }
}

bool CharacterMovementComponent::IsMovingOnGround() const noexcept {
    return (movementMode_ == MovementMode::Walking || movementMode_ == MovementMode::NavWalking) &&
           !UpdatedComponent().IsNull();
}

bool CharacterMovementComponent::IsFalling() const noexcept {
    return movementMode_ == MovementMode::Falling && !UpdatedComponent().IsNull();
}

bool CharacterMovementComponent::IsSwimming() const noexcept {
    return movementMode_ == MovementMode::Swimming && !UpdatedComponent().IsNull();
}

bool CharacterMovementComponent::IsFlying() const noexcept {
    return movementMode_ == MovementMode::Flying && !UpdatedComponent().IsNull();
}

bool CharacterMovementComponent::IsCrouching() const noexcept {
    if (CharacterOwner().IsNull() || !HasWorld()) {
        return false;
    }

    return WithCharacter(GetWorld(), CharacterOwner(), false,
                         [](Character& character) noexcept { return character.IsCrouched(); });
}

// --- 속도·가속(UE CMC:3587–3620·4351·8121–8155) ---

double CharacterMovementComponent::MaxSpeed() const noexcept {
    switch (movementMode_) {
    case MovementMode::Walking:
    case MovementMode::NavWalking:
        return IsCrouching() ? settings_.maxWalkSpeedCrouched : settings_.maxWalkSpeed;
    case MovementMode::Falling:
        return settings_.maxWalkSpeed;
    case MovementMode::Swimming:
        return settings_.maxSwimSpeed;
    case MovementMode::Flying:
        return settings_.maxFlySpeed;
    case MovementMode::Custom:
        return settings_.maxCustomMovementSpeed;
    case MovementMode::None:
    default:
        return 0.0;
    }
}

double CharacterMovementComponent::MinAnalogSpeed() const noexcept {
    switch (movementMode_) {
    case MovementMode::Walking:
    case MovementMode::NavWalking:
    case MovementMode::Falling:
        return settings_.minAnalogWalkSpeed;
    default:
        return 0.0;
    }
}

double CharacterMovementComponent::MaxBrakingDeceleration() const noexcept {
    switch (movementMode_) {
    case MovementMode::Walking:
    case MovementMode::NavWalking:
        return settings_.brakingDecelerationWalking;
    case MovementMode::Falling:
        return settings_.brakingDecelerationFalling;
    case MovementMode::Swimming:
        return settings_.brakingDecelerationSwimming;
    case MovementMode::Flying:
        return settings_.brakingDecelerationFlying;
    case MovementMode::Custom:
    case MovementMode::None:
    default:
        return 0.0;
    }
}

Vec3d CharacterMovementComponent::ConstrainInputAcceleration(
    const Vec3d& inputAcceleration) const noexcept {
    // 걷기·낙하는 중력 축 입력을 버린다.
    const double alongUp = Dot(inputAcceleration, -gravityDirection_);
    if (math::Abs(alongUp) > SmallNumber && (IsMovingOnGround() || IsFalling())) {
        return math::VectorPlaneProject(inputAcceleration, -gravityDirection_);
    }

    return inputAcceleration;
}

Vec3d CharacterMovementComponent::ScaleInputAcceleration(
    const Vec3d& inputAcceleration) const noexcept {
    return math::ClampedToMaxSize(inputAcceleration, 1.0) * MaxAcceleration();
}

double CharacterMovementComponent::ComputeAnalogInputModifier() const noexcept {
    const double maxAccel = MaxAcceleration();
    if (acceleration_.LengthSquared() > 0.0 && maxAccel > SmallNumber) {
        return math::Clamp(acceleration_.Length() / maxAccel, 0.0, 1.0);
    }

    return 0.0;
}

void CharacterMovementComponent::CalcVelocity(double deltaSeconds, double friction, bool fluid,
                                              double brakingDeceleration) noexcept {
    // UE CalcVelocity(CMC:3863). root motion이 속도를 정하면 아무것도 하지 않는다.
    if (!HasValidData() || hasRootMotion_ || deltaSeconds < MinTickTime) {
        return;
    }

    friction = math::Max(0.0, friction);
    const double maxAccel = MaxAcceleration();
    double maxSpeed = MaxSpeed();
    // 경로 추종 요청.
    bool zeroRequestedAcceleration = true;
    Vec3d requestedAcceleration;
    double requestedSpeed = 0.0;
    if (ApplyRequestedMove(deltaSeconds, maxAccel, maxSpeed, friction, brakingDeceleration,
                           requestedAcceleration, requestedSpeed)) {
        zeroRequestedAcceleration = false;
    }

    if (settings_.forceMaxAccel) {
        // 가속 방향 → 속도 방향 → 앞쪽 순서로 최대 가속을 준다.
        if (acceleration_.LengthSquared() > SmallNumber) {
            acceleration_ = component_checks::SafeNormal(acceleration_) * maxAccel;
        } else {
            const Vec3d forward = UpdatedRotation().RotateVector(Vec3d(1.0, 0.0, 0.0));
            acceleration_ = (velocity_.LengthSquared() < SmallNumber
                                 ? forward
                                 : component_checks::SafeNormal(velocity_)) *
                            maxAccel;
        }

        analogInputModifier_ = 1.0;
    }

    const double maxInputSpeed = math::Max(maxSpeed * analogInputModifier_, MinAnalogSpeed());
    maxSpeed = math::Max(requestedSpeed, maxInputSpeed);
    // 가속이 없거나 최대를 넘을 때만 제동한다.
    const bool zeroAcceleration = acceleration_.LengthSquared() == 0.0;
    const bool velocityOverMax = IsExceedingMaxSpeed(maxSpeed);
    if ((zeroAcceleration && zeroRequestedAcceleration) || velocityOverMax) {
        const Vec3d oldVelocity = velocity_;
        const double brakingFriction =
            settings_.useSeparateBrakingFriction ? settings_.brakingFriction : friction;
        ApplyVelocityBraking(deltaSeconds, brakingFriction, brakingDeceleration);
        // 최대 위에서 시작했으면 제동이 최대 아래로 내리지 않는다.
        if (velocityOverMax && velocity_.LengthSquared() < maxSpeed * maxSpeed &&
            Dot(acceleration_, oldVelocity) > 0.0) {
            velocity_ = component_checks::SafeNormal(oldVelocity) * maxSpeed;
        }
    } else if (!zeroAcceleration) {
        // 마찰이 방향 전환 능력을 정한다(입력 가속만).
        const Vec3d accelDir = component_checks::SafeNormal(acceleration_);
        const double speed = velocity_.Length();
        velocity_ =
            velocity_ - (velocity_ - accelDir * speed) * math::Min(deltaSeconds * friction, 1.0);
    }

    if (fluid) {
        velocity_ = velocity_ * (1.0 - math::Min(friction * deltaSeconds, 1.0));
    }

    if (!zeroAcceleration) {
        const double newMaxInputSpeed =
            IsExceedingMaxSpeed(maxInputSpeed) ? velocity_.Length() : maxInputSpeed;
        velocity_ = velocity_ + acceleration_ * deltaSeconds;
        velocity_ = math::ClampedToMaxSize(velocity_, newMaxInputSpeed);
    }

    if (!zeroRequestedAcceleration) {
        const double newMaxRequestedSpeed =
            IsExceedingMaxSpeed(requestedSpeed) ? velocity_.Length() : requestedSpeed;
        velocity_ = velocity_ + requestedAcceleration * deltaSeconds;
        velocity_ = math::ClampedToMaxSize(velocity_, newMaxRequestedSpeed);
    }

    // RVO 회피(UE CMC:3953).
    if (settings_.useRvoAvoidance) {
        CalcAvoidanceVelocity(deltaSeconds);
    }
}

void CharacterMovementComponent::ApplyVelocityBraking(double deltaSeconds, double friction,
                                                      double brakingDeceleration) noexcept {
    // UE ApplyVelocityBraking(CMC:4377).
    if (velocity_.LengthSquared() == 0.0 || !HasValidData() || hasRootMotion_ ||
        deltaSeconds < MinTickTime) {
        return;
    }

    const double frictionFactor = math::Max(0.0, settings_.brakingFrictionFactor);
    friction = math::Max(0.0, friction * frictionFactor);
    brakingDeceleration = math::Max(0.0, brakingDeceleration);
    const bool zeroFriction = friction == 0.0;
    const bool zeroBraking = brakingDeceleration == 0.0;
    if (zeroFriction && zeroBraking) {
        return;
    }

    const Vec3d oldVelocity = velocity_;
    // 낮은 frame rate에서도 비슷하게 나누어 제동한다.
    double remaining = deltaSeconds;
    const double maxTimeStep =
        math::Clamp(settings_.brakingSubStepTime, MinBrakingSubStepTime, MaxBrakingSubStepTime);
    const Vec3d reverseAccel =
        zeroBraking ? Vec3d() : component_checks::SafeNormal(velocity_) * -brakingDeceleration;
    while (remaining >= MinTickTime) {
        // 마찰이 없으면 감속이 일정해 나눌 필요가 없다.
        const double dt = (remaining > maxTimeStep && !zeroFriction)
                              ? math::Min(maxTimeStep, remaining * 0.5)
                              : remaining;
        remaining -= dt;
        velocity_ = velocity_ + (velocity_ * -friction + reverseAccel) * dt;
        // 방향을 뒤집지 않는다.
        if (Dot(velocity_, oldVelocity) <= 0.0) {
            velocity_ = Vec3d();
            return;
        }
    }

    // 거의 0이거나 제동 중 정지 문턱 아래면 0이다.
    const double speedSquared = velocity_.LengthSquared();
    if (speedSquared <= KindaSmallNumber ||
        (!zeroBraking && speedSquared <= BrakeToStopVelocity * BrakeToStopVelocity)) {
        velocity_ = Vec3d();
    }
}

bool CharacterMovementComponent::ApplyRequestedMove(double deltaSeconds, double maxAccel,
                                                    double maxSpeed, double friction, double,
                                                    Vec3d& outAcceleration,
                                                    double& outRequestedSpeed) noexcept {
    // UE ApplyRequestedMove(CMC:3965).
    if (!hasRequestedVelocity_) {
        return false;
    }

    const double requestedSpeedSquared = requestedVelocity_.LengthSquared();
    if (requestedSpeedSquared < KindaSmallNumber) {
        return false;
    }

    double requestedSpeed = math::Sqrt(requestedSpeedSquared);
    const Vec3d moveDir = requestedVelocity_ * (1.0 / requestedSpeed);
    requestedSpeed = requestedMoveWithMaxSpeed_ ? maxSpeed : math::Min(maxSpeed, requestedSpeed);
    const Vec3d moveVelocity = moveDir * requestedSpeed;
    Vec3d newAcceleration;
    const double currentSpeedSquared = velocity_.LengthSquared();
    // 요청 속도까지 가속으로 간다(1% 여유).
    if (settings_.requestedMoveUseAcceleration &&
        currentSpeedSquared < (requestedSpeed * 1.01) * (requestedSpeed * 1.01)) {
        const double speed = math::Sqrt(currentSpeedSquared);
        velocity_ =
            velocity_ - (velocity_ - moveDir * speed) * math::Min(deltaSeconds * friction, 1.0);
        newAcceleration =
            math::ClampedToMaxSize((moveVelocity - velocity_) * (1.0 / deltaSeconds), maxAccel);
    } else {
        // 감속은 바로 해 목적지를 지나치지 않는다.
        velocity_ = moveVelocity;
    }

    outRequestedSpeed = requestedSpeed;
    outAcceleration = newAcceleration;
    return true;
}

void CharacterMovementComponent::StopActiveMovement() noexcept {
    // UE StopActiveMovement(CMC:6363): 기반 뒤 가속·요청 속도를 지운다.
    NavMovementComponent::StopActiveMovement();
    acceleration_ = Vec3d();
    hasRequestedVelocity_ = false;
    requestedVelocity_ = Vec3d();
}

void CharacterMovementComponent::RequestDirectMove(const Vec3d& moveVelocity,
                                                   bool forceMaxSpeed) noexcept {
    // UE RequestDirectMove(CMC:4030 — 떨어지는 중 경로 공중 조작은 CR30).
    if (!FiniteVec(moveVelocity) || moveVelocity.LengthSquared() < KindaSmallNumber) {
        return;
    }

    if (IsFalling()) {
        return;
    }

    requestedVelocity_ = moveVelocity;
    hasRequestedVelocity_ = true;
    requestedMoveWithMaxSpeed_ = forceMaxSpeed;
    if (IsMovingOnGround()) {
        requestedVelocity_ = ProjectToGravityFloor(requestedVelocity_);
    }
}

Optional<Vec3d> CharacterMovementComponent::FeetLocation() const noexcept {
    // UE GetActorFeetLocation(CMC:4012): Character capsule, 없으면 대상이 capsule일 때.
    if (UpdatedComponent().IsNull() || !HasWorld()) {
        return NavMovementComponent::FeetLocation();
    }

    World& world = GetWorld();
    ObjectHandle capsuleHandle = UpdatedComponent();
    if (!CharacterOwner().IsNull()) {
        auto owned = world.With<Character>(CharacterOwner(), [](Character& character) noexcept {
            return character.CapsuleComponentHandle();
        });
        if (owned) {
            capsuleHandle = owned.Value();
        }
    }

    auto halfHeight =
        world.With<CapsuleComponent>(capsuleHandle, [](CapsuleComponent& capsule) noexcept {
            return static_cast<double>(capsule.ScaledCapsuleHalfHeight());
        });
    if (!halfHeight) {
        return NavMovementComponent::FeetLocation();
    }

    return UpdatedLocation() + gravityDirection_ * halfHeight.Value();
}

double CharacterMovementComponent::PathFollowingBrakingDistance(double maxSpeed) const noexcept {
    // UE GetPathFollowingBrakingDistance(CMC:4091): 감속이 거의 0이면 멈출 수 없으니 maxSpeed.
    const NavMovementProperties& properties = GetNavMovementProperties();
    if (properties.useFixedBrakingDistanceForPaths) {
        return static_cast<double>(properties.fixedPathBrakingDistance);
    }

    const double deceleration = math::Abs(MaxBrakingDeceleration());
    return deceleration < SmallNumber ? maxSpeed : (maxSpeed * maxSpeed) / (2.0 * deceleration);
}

void CharacterMovementComponent::RequestPathMove(const Vec3d& moveInput) noexcept {
    // UE RequestPathMove: 걷기·낙하 중 위아래 성분이 있으면 크기를 지켜 수평으로.
    Vec3d adjusted = moveInput;
    if (moveInput.z != 0.0 && (IsMovingOnGround() || IsFalling())) {
        const double magnitude = moveInput.Length();
        adjusted = component_checks::SafeNormal(Vec3d(moveInput.x, moveInput.y, 0.0)) * magnitude;
    }

    PawnMovementComponent::RequestPathMove(adjusted);
}

// --- 힘(UE CMC:1229·6862–6898·11899–11924) ---

void CharacterMovementComponent::AddImpulse(const Vec3d& impulse, bool velocityChange) noexcept {
    if (!FiniteVec(impulse) || impulse.LengthSquared() == 0.0 ||
        movementMode_ == MovementMode::None || !IsEnabled() || !HasValidData()) {
        return;
    }

    Vec3d finalImpulse = impulse;
    if (!velocityChange) {
        if (settings_.mass > SmallNumber) {
            finalImpulse = finalImpulse * (1.0 / settings_.mass);
        } else {
            Log::Warning(LogGameplay,
                         "Character movement AddImpulse with zero mass; impulse not scaled");
        }
    }

    pendingImpulseToApply_ = pendingImpulseToApply_ + finalImpulse;
}

namespace {

// 방사 힘·충격량의 방향 × 크기다(UE AddRadialForce·AddRadialImpulse 공통 몫). 반경 밖이면 거짓이다.
bool CharacterRadialPush(const Vec3d& location, const Vec3d& origin, double radius, double strength,
                         RadialFalloff falloff, Vec3d& push) noexcept {
    const Vec3d delta = location - origin;
    const double distance = delta.Length();
    if (!(distance <= radius)) {
        return false;
    }

    double magnitude = strength;
    if (falloff == RadialFalloff::Linear && radius > 0.0) {
        magnitude *= 1.0 - distance / radius;
    }

    push = component_checks::SafeNormal(delta) * magnitude;
    return true;
}

} // namespace

void CharacterMovementComponent::AddRadialForce(const Vec3d& origin, double radius, double strength,
                                                RadialFalloff falloff) noexcept {
    Vec3d push;
    if (HasValidData() &&
        CharacterRadialPush(UpdatedLocation(), origin, radius, strength, falloff, push)) {
        AddForce(push);
    }
}

void CharacterMovementComponent::AddRadialImpulse(const Vec3d& origin, double radius,
                                                  double strength, RadialFalloff falloff,
                                                  bool velocityChange) noexcept {
    Vec3d push;
    if (HasValidData() &&
        CharacterRadialPush(UpdatedLocation(), origin, radius, strength, falloff, push)) {
        AddImpulse(push, velocityChange);
    }
}

void CharacterMovementComponent::AddForce(const Vec3d& force) noexcept {
    if (!FiniteVec(force) || force.LengthSquared() == 0.0 || movementMode_ == MovementMode::None ||
        !IsEnabled() || !HasValidData()) {
        return;
    }

    if (settings_.mass > SmallNumber) {
        pendingForceToApply_ = pendingForceToApply_ + force * (1.0 / settings_.mass);
    } else {
        Log::Warning(LogGameplay, "Character movement AddForce with zero mass; force ignored");
    }
}

void CharacterMovementComponent::Launch(const Vec3d& launchVelocity) noexcept {
    if (FiniteVec(launchVelocity) && movementMode_ != MovementMode::None && IsEnabled() &&
        HasValidData()) {
        pendingLaunchVelocity_ = launchVelocity;
    }
}

bool CharacterMovementComponent::HandlePendingLaunch() noexcept {
    if (pendingLaunchVelocity_.LengthSquared() != 0.0 && HasValidData()) {
        velocity_ = pendingLaunchVelocity_;
        SetMovementMode(MovementMode::Falling);
        pendingLaunchVelocity_ = Vec3d();
        forceNextFloorCheck_ = true;
        return true;
    }

    return false;
}

void CharacterMovementComponent::ApplyAccumulatedForces(double deltaSeconds) noexcept {
    const double impulseZ = GravitySpaceZ(pendingImpulseToApply_);
    const double forceZ = GravitySpaceZ(pendingForceToApply_);
    if (impulseZ != 0.0 || forceZ != 0.0) {
        // 위로 미는 힘이 중력을 이기면 바닥을 떠난다.
        if (IsMovingOnGround() &&
            impulseZ + forceZ * deltaSeconds + GravityZ() * deltaSeconds > SmallNumber) {
            SetMovementMode(MovementMode::Falling);
        }
    }

    velocity_ = velocity_ + pendingImpulseToApply_ + pendingForceToApply_ * deltaSeconds;
    // launch에 영향이 없게 ClearAccumulatedForces는 부르지 않는다.
    pendingImpulseToApply_ = Vec3d();
    pendingForceToApply_ = Vec3d();
}

void CharacterMovementComponent::ClearAccumulatedForces() noexcept {
    pendingImpulseToApply_ = Vec3d();
    pendingForceToApply_ = Vec3d();
    pendingLaunchVelocity_ = Vec3d();
}

// --- 회전(UE CMC:6596–6755) ---

Rotator<double> CharacterMovementComponent::GetDeltaRotation(double deltaSeconds) const noexcept {
    const Rotator<double>& rate = settings_.rotationRate;
    return Rotator<double>(AxisDeltaRotation(rate.pitch, deltaSeconds),
                           AxisDeltaRotation(rate.yaw, deltaSeconds),
                           AxisDeltaRotation(rate.roll, deltaSeconds));
}

Rotator<double> CharacterMovementComponent::ComputeOrientToMovementRotation(
    const Rotator<double>& currentRotation, double, Rotator<double>&) const noexcept {
    if (acceleration_.LengthSquared() < KindaSmallNumber) {
        // 경로 추종 요청은 가속처럼 방향을 정한다.
        if (hasRequestedVelocity_ && requestedVelocity_.LengthSquared() > KindaSmallNumber) {
            return math::ToOrientationRotator(component_checks::SafeNormal(requestedVelocity_));
        }

        return currentRotation;
    }

    return math::ToOrientationRotator(component_checks::SafeNormal(acceleration_));
}

bool CharacterMovementComponent::ShouldRemainVertical() const noexcept {
    return IsMovingOnGround() || IsFalling();
}

void CharacterMovementComponent::PhysicsRotation(double deltaSeconds) noexcept {
    // UE PhysicsRotation(CMC:6630).
    if (!(settings_.orientRotationToMovement || settings_.useControllerDesiredRotation)) {
        return;
    }

    if (!HasValidData() || (!HasController() && !settings_.runPhysicsWithNoController)) {
        return;
    }

    auto currentResult = Rotator<double>::TryFromQuaternion(UpdatedRotation());
    const Rotator<double> current = currentResult ? currentResult.Value() : Rotator<double>();
    Rotator<double> deltaRotation = GetDeltaRotation(deltaSeconds);
    Rotator<double> desired = current;
    const ObjectHandle controller = ControllerHandle();
    if (settings_.orientRotationToMovement) {
        desired = ComputeOrientToMovementRotation(current, deltaSeconds, deltaRotation);
    } else if (!controller.IsNull() && settings_.useControllerDesiredRotation) {
        auto wanted = GetWorld().With<Controller>(
            controller, [](Controller& value) noexcept { return value.DesiredRotation(); });
        if (!wanted) {
            return;
        }

        desired = wanted.Value();
    } else {
        // Controller 없이 소유 Controller를 따르는 경로(UE Cast<AController>(GetOwner()))는 소유가
        // Controller일 때다.
        const ObjectHandle ownerController =
            WithCharacter(GetWorld(), CharacterOwner(), ObjectHandle{},
                          [](Character& character) noexcept { return character.Owner(); });
        if (controller.IsNull() && settings_.runPhysicsWithNoController &&
            settings_.useControllerDesiredRotation) {
            // 소유가 Controller가 아니면 지금 회전을 원하는 값으로 둔다(수직 맞춤은 한다 — UE).
            if (!ownerController.IsNull()) {
                auto wanted =
                    GetWorld().With<Controller>(ownerController, [](Controller& value) noexcept {
                        return value.DesiredRotation();
                    });
                if (wanted) {
                    desired = wanted.Value();
                }
            }
        } else {
            return;
        }
    }

    const bool wantsVertical = ShouldRemainVertical();
    if (wantsVertical) {
        if (hasCustomGravity_) {
            auto relative =
                Rotator<double>::TryFromQuaternion(gravityToWorld_ * desired.ToQuaternion());
            Rotator<double> gravityRelative = relative ? relative.Value() : Rotator<double>();
            gravityRelative =
                Rotator<double>(0.0, Rotator<double>::NormalizeAxis(gravityRelative.yaw), 0.0);
            auto back = Rotator<double>::TryFromQuaternion(worldToGravity_ *
                                                           gravityRelative.ToQuaternion());
            desired = back ? back.Value() : desired;
        } else {
            desired = Rotator<double>(0.0, Rotator<double>::NormalizeAxis(desired.yaw), 0.0);
        }
    } else {
        desired = desired.GetNormalized();
    }

    if (current.Equals(desired, RotationAngleTolerance)) {
        return;
    }

    // 세워야 하면 pitch·roll 회전 속도 0이 막지 않게 즉시 세운다(UE CVar
    // bPreventNonVerticalOrientationBlock 기본 1).
    if (wantsVertical) {
        if (math::Abs(deltaRotation.pitch) <= SmallNumber) {
            deltaRotation.pitch = 360.0;
        }

        if (math::Abs(deltaRotation.roll) <= SmallNumber) {
            deltaRotation.roll = 360.0;
        }
    }

    const auto turn = [](double from, double to, double rate) noexcept {
        return math::Abs(Rotator<double>::NormalizeAxis(from - to)) <= RotationAngleTolerance
                   ? to
                   : math::FixedTurn(from, to, rate);
    };
    if (hasCustomGravity_) {
        auto currentRelative =
            Rotator<double>::TryFromQuaternion(gravityToWorld_ * current.ToQuaternion());
        auto desiredRelative =
            Rotator<double>::TryFromQuaternion(gravityToWorld_ * desired.ToQuaternion());
        if (!currentRelative || !desiredRelative) {
            return;
        }

        Rotator<double> next = desiredRelative.Value();
        next.pitch = turn(currentRelative.Value().pitch, next.pitch, deltaRotation.pitch);
        next.yaw = turn(currentRelative.Value().yaw, next.yaw, deltaRotation.yaw);
        next.roll = turn(currentRelative.Value().roll, next.roll, deltaRotation.roll);
        auto back = Rotator<double>::TryFromQuaternion(worldToGravity_ * next.ToQuaternion());
        if (!back) {
            return;
        }

        desired = back.Value();
    } else {
        desired.pitch = turn(current.pitch, desired.pitch, deltaRotation.pitch);
        desired.yaw = turn(current.yaw, desired.yaw, deltaRotation.yaw);
        desired.roll = turn(current.roll, desired.roll, deltaRotation.roll);
    }

    (void)MoveUpdatedComponent(Vec3d(), desired.ToQuaternion(), false, nullptr, TeleportMode::None);
}

// --- Tick 흐름(UE CMC:1650·2772·3531·6441) ---

double CharacterMovementComponent::SimulationTimeStep(double remainingSeconds,
                                                      int32 iterations) const noexcept {
    // UE GetSimulationTimeStep(CMC): 길면 마지막 반복 전까지 반으로(최대 단계 이하).
    if (remainingSeconds > settings_.maxSimulationTimeStep) {
        if (iterations < settings_.maxSimulationIterations) {
            remainingSeconds = math::Min(settings_.maxSimulationTimeStep, remainingSeconds * 0.5);
        } else {
            // 마지막 반복은 남은 시간을 다 쓴다(UE 경고 — Rocks는 Debug).
            Log::Debug(LogGameplay,
                       "Character movement hit max simulation iterations with {Remaining} s left",
                       remainingSeconds);
        }
    }

    return math::Max(MinTickTime, remainingSeconds);
}

void CharacterMovementComponent::OnTick(const TickContext& context) noexcept {
    // UE TickComponent(CMC:1650 — 권한 있는 단독 실행 분기, ERD90).
    const Vec3d inputVector = ConsumeInputVector();
    if (!HasValidData() || ShouldSkipUpdate()) {
        return;
    }

    PawnMovementComponent::OnTick(context);
    // 기반 Tick이 대상·Character를 풀었을 수 있다.
    if (!HasValidData()) {
        return;
    }

    // 월드 밖으로 떨어졌는지 본다(UE CMC:1709–1714 — 치트 비행이 없어 늘 보고, 물리 시뮬레이션
    // 중에도 본다, Docs/Design/WorldSettings 3.4.4절). 거짓이면 정리 중이다.
    auto inWorld = GetWorld().With<Actor>(
        CharacterOwner(), [](Actor& owner) noexcept { return owner.CheckStillInWorld(); });
    if (!inWorld || !inWorld.Value()) {
        return;
    }

    // 물리 시뮬레이션(ragdoll 등) 중이면 움직이지 않는다.
    if (IsUpdatedSimulatingPhysics()) {
        DiscardRootMotion(context.deltaSeconds);
        ClearAccumulatedForces();
        return;
    }

    // 회피 잠금 시간은 이동 전에 준다(UE CMC:1729).
    avoidanceLockTimer_ -= static_cast<float>(context.deltaSeconds);
    const bool controlled =
        IsLocallyControlled() || (!HasController() && (settings_.runPhysicsWithNoController ||
                                                       IsCharacterPlayingRootMotion()));
    if (controlled) {
        ControlledCharacterMove(inputVector, context.deltaSeconds);
    }

    // 이번 frame 회피 자료가 없으면 이동 뒤에 넣는다(UE CMC:1796).
    if (settings_.useRvoAvoidance && HasValidData()) {
        UpdateDefaultAvoidance();
    }

    // 바닥에 무게를 싣고 겹친 body를 민다(UE TickComponent 끝 — 35.12절).
    if (settings_.enablePhysicsInteraction && HasValidData()) {
        ApplyDownwardForce(context.deltaSeconds);
        ApplyRepulsionForce(context.deltaSeconds);
    }
}

void CharacterMovementComponent::ControlledCharacterMove(const Vec3d& inputVector,
                                                         double deltaSeconds) noexcept {
    // UE ControlledCharacterMove(CMC:6441): 점프 입력을 먼저 본다(떨어짐 상태가 가속에 반영되게).
    CallCharacter(GetWorld(), CharacterOwner(), [deltaSeconds](Character& character) noexcept {
        character.CheckJumpInput(deltaSeconds);
    });
    acceleration_ = ScaleInputAcceleration(ConstrainInputAcceleration(inputVector));
    analogInputModifier_ = ComputeAnalogInputModifier();
    PerformMovement(deltaSeconds);
}

void CharacterMovementComponent::PerformMovement(double deltaSeconds) noexcept {
    // UE PerformMovement(CMC:2772 — 네트워크 제외).
    if (!HasValidData()) {
        return;
    }

    const Vec3d startLocation = UpdatedLocation();
    const bool teleportedSinceLastUpdate = !(startLocation == lastUpdateLocation_);
    // 움직일 수 없거나 물리가 움직이면 쌓인 힘과 root motion을 버린다. 애니메이션은 계속 흐른다.
    if (movementMode_ == MovementMode::None || ShouldSkipUpdate() || IsUpdatedSimulatingPhysics()) {
        DiscardRootMotion(deltaSeconds);
        ClearAccumulatedForces();
        return;
    }

    // 걷는 중 밖에서 옮겨졌으면 다음 바닥 검사를 강제한다.
    forceNextFloorCheck_ =
        forceNextFloorCheck_ || (IsMovingOnGround() && teleportedSinceLastUpdate);
    Vec3d oldVelocity;
    Vec3d oldLocation;
    {
        // base 따라가기부터 OnMovementUpdated까지를 묶은 이동 갱신 범위로 감싼다(UE
        // FScopedCapsuleMovementUpdate — CMC:2838-3089, PhysicsModule 11.3.7절): 이동마다의
        // transform 통지·overlap·hit 알림이 범위 끝에 한 번 나온다. 끄면 null 범위다.
        const ScopedMovementUpdate scopedMovement(GetWorld(), settings_.enableScopedMovementUpdates
                                                                  ? UpdatedComponent()
                                                                  : ObjectHandle{});
        // 움직인 base를 먼저 따라간다(35.12절).
        MaybeUpdateBasedMovement(deltaSeconds);
        if (!HasValidData()) {
            return;
        }

        oldVelocity = velocity_;
        oldLocation = UpdatedLocation();
        ApplyAccumulatedForces(deltaSeconds);
        // 이동 전 상태 갱신(웅크림)이다.
        UpdateCharacterStateBeforeMovement(deltaSeconds);
        HandlePendingLaunch();
        ClearAccumulatedForces();
        // 애니메이션의 움직임은 위치를 바꾸기 직전에 뽑아 속도로 바꾼다.
        const auto endRootMotion = MakeScopeExit([this]() noexcept { hasRootMotion_ = false; });
        if (!PrepareRootMotion(deltaSeconds)) {
            return;
        }

        // 점프 입력은 지금 정리해 이동 중 이벤트가 다음 갱신에 점프를 걸 수 있게 한다.
        CallCharacter(GetWorld(), CharacterOwner(), [deltaSeconds](Character& character) noexcept {
            character.ClearJumpInput(deltaSeconds);
        });
        numJumpApexAttempts_ = 0;
        StartNewPhysics(deltaSeconds, 0);
        if (!HasValidData()) {
            return;
        }

        UpdateCharacterStateAfterMovement(deltaSeconds);
        if (settings_.allowPhysicsRotationDuringRootMotion || !hasRootMotion_) {
            PhysicsRotation(deltaSeconds);
        }

        ApplyRootMotionRotation();
        hasRootMotion_ = false;
        // 경로 추종 요청 속도를 소비한다.
        hasRequestedVelocity_ = false;
        OnMovementUpdated(deltaSeconds, oldLocation, oldVelocity);
    }

    UpdateComponentVelocity();
    if (HasWorld()) {
        World& world = GetWorld();
        movementUpdated.Broadcast({world.Objects(), world.Access(), Handle()}, deltaSeconds,
                                  oldLocation, oldVelocity);
    }

    // base 자세를 기억하고(UE p.BasedMovementMode 2), 이벤트가 바꿨을 수 있는 속도를 다시
    // 올린다(UE PerformMovement 끝의 UpdateComponentVelocity).
    SaveBaseLocation();
    UpdateComponentVelocity();

    lastUpdateLocation_ = UpdatedLocation();
    lastUpdateRotation_ = UpdatedRotation();
    lastUpdateVelocity_ = velocity_;
}

void CharacterMovementComponent::OnMovementUpdated(double, const Vec3d&, const Vec3d&) noexcept {
    // UE OnMovementUpdated: 기본은 비었다.
}

void CharacterMovementComponent::StartNewPhysics(double deltaSeconds, int32 iterations) noexcept {
    // UE StartNewPhysics(CMC:3531).
    if (deltaSeconds < MinTickTime || iterations >= settings_.maxSimulationIterations ||
        !HasValidData()) {
        return;
    }

    if (IsUpdatedSimulatingPhysics()) {
        return;
    }

    const bool savedInProgress = movementInProgress_;
    movementInProgress_ = true;
    switch (movementMode_) {
    case MovementMode::None:
        break;
    case MovementMode::Walking:
    case MovementMode::NavWalking:
        PhysWalking(deltaSeconds, iterations);
        break;
    case MovementMode::Falling:
        PhysFalling(deltaSeconds, iterations);
        break;
    case MovementMode::Flying:
        PhysFlying(deltaSeconds, iterations);
        break;
    case MovementMode::Swimming:
        PhysSwimming(deltaSeconds, iterations);
        break;
    case MovementMode::Custom:
        PhysCustom(deltaSeconds, iterations);
        break;
    default:
        // 알 수 없는 모드는 멈춘다(UE default 분기).
        Log::Warning(LogGameplay, "Character movement mode {Mode} is not supported",
                     static_cast<uint32>(movementMode_));
        SetMovementMode(MovementMode::None);
        break;
    }

    movementInProgress_ = savedInProgress;
    if (deferUpdateMoveComponent_ && !movementInProgress_) {
        (void)SetUpdatedComponent(deferredUpdatedComponent_);
    }
}

void CharacterMovementComponent::PhysCustom(double, int32) noexcept {
    // UE PhysCustom: 기본은 아무것도 하지 않는다(파생이 정의).
}

void CharacterMovementComponent::OnSettingsAssigned() noexcept {
    DeferEditEffect(EditEffect::Rebuild);
}

void CharacterMovementComponent::ApplyEditEffects(uint16 effects) noexcept {
    PawnMovementComponent::ApplyEditEffects(effects);
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0 &&
        settings_.useRvoAvoidance != avoidanceRegistered_) {
        ApplyAvoidanceEnabled();
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> CharacterMovementComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<CharacterMovementComponent>;
    if (field == Type::NotifyId<&CharacterMovementComponent::settings_>()) {
        CharacterMovementSettings settings = settings_;
        ClampSettings(settings);
        return AssignSettings(settings);
    }

    return PawnMovementComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
