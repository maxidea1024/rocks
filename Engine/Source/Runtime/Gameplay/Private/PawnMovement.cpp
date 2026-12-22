#include <Base/Compiler.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Gameplay/Components/FloatingPawnMovement.generated.h>
#include <Gameplay/Components/FloatingPawnMovement.h>
#include <Gameplay/Components/PawnMovementComponent.generated.h>
#include <Gameplay/Components/PawnMovementComponent.h>
#include <Gameplay/Components/SpectatorPawnMovement.generated.h>
#include <Gameplay/Components/SpectatorPawnMovement.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Controller.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/NavMovementComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// Pawn 이동 입력과 Pawn 이동 컴포넌트다(Docs/Design/EngineRuntime 34.6·34.7절, CM12c — UE
// Pawn.cpp:810–872, PawnMovementComponent.cpp, FloatingPawnMovement.cpp,
// SpectatorPawnMovement.cpp).
namespace rocks {

namespace {

bool FiniteVector(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

Result<void> InvalidMovementValue() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

// --- Pawn 이동 입력 ---

void Pawn::AddMovementInput(const Vec3d& worldDirection, double scale, bool force) noexcept {
    // UE AddMovementInput(Pawn.cpp:820).
    const Vec3d input = worldDirection * scale;
    const ObjectHandle movement = MovementComponentHandle();
    if (!movement.IsNull() && GetWorld().With<PawnMovementComponent>(
                                  movement, [&](PawnMovementComponent& component) noexcept {
                                      component.AddInputVector(input, force);
                                  })) {
        return;
    }

    InternalAddMovementInput(input, force);
}

Vec3d Pawn::ConsumeMovementInputVector() noexcept {
    // UE ConsumeMovementInputVector(:845).
    const ObjectHandle movement = MovementComponentHandle();
    if (!movement.IsNull()) {
        auto consumed = GetWorld().With<PawnMovementComponent>(
            movement, [](PawnMovementComponent& component) noexcept {
                return component.ConsumeInputVector();
            });
        if (consumed) {
            return consumed.Value();
        }
    }

    return InternalConsumeMovementInputVector();
}

bool Pawn::IsMoveInputIgnored() const noexcept {
    // UE IsMoveInputIgnored(:810).
    if (controller_.IsNull() || !HasWorld()) {
        return false;
    }

    auto ignored = GetWorld().With<Controller>(controller_, [](Controller& controller) noexcept {
        return controller.IsMoveInputIgnored();
    });
    return ignored && ignored.Value();
}

ObjectHandle Pawn::MovementComponentHandle() const noexcept {
    // UE GetMovementComponent(:188) — FindComponentByClass<UPawnMovementComponent>.
    if (!HasWorld()) {
        return {};
    }

    World& world = GetWorld();
    for (const ObjectHandle component : Components()) {
        if (world.With<PawnMovementComponent>(component, [](PawnMovementComponent&) noexcept {})) {
            return component;
        }
    }

    return {};
}

void Pawn::TurnOff() noexcept {
    // UE APawn::TurnOff(Pawn.cpp:408-426).
    (void)SetActorEnableCollision(false);
    const ObjectHandle movement = MovementComponentHandle();
    if (!movement.IsNull()) {
        (void)GetWorld().With<PawnMovementComponent>(movement,
                                                     [](PawnMovementComponent& component) noexcept {
                                                         component.StopMovementImmediately();
                                                         (void)component.SetTickEnabled(false);
                                                     });
    }

    DisableComponentsSimulatePhysics();
}

void Pawn::InternalAddMovementInput(const Vec3d& worldAccel, bool force) noexcept {
    // UE Internal_AddMovementInput(:859). 모든 입력 경로(Pawn·이동 컴포넌트·경로 추종)가 지나는
    // 곳이라 여기서 비유한 값을 버린다(UE는 그대로 더한다 — 34.10절).
    if (!FiniteVector(worldAccel)) {
        Log::Warning(LogGameplay, "Ignored non-finite pawn movement input");
        return;
    }

    if (force || !IsMoveInputIgnored()) {
        controlInputVector_ = controlInputVector_ + worldAccel;
    }
}

Vec3d Pawn::InternalConsumeMovementInputVector() noexcept {
    // UE Internal_ConsumeMovementInputVector(:867).
    lastControlInputVector_ = controlInputVector_;
    controlInputVector_ = Vec3d();
    return lastControlInputVector_;
}

// --- Pawn 눈 높이·경로 agent(Docs/Design/EngineRuntime 39.2절) ---

Result<void> Pawn::SetBaseEyeHeight(float height) noexcept {
    if (!math::IsFinite(height)) {
        return InvalidMovementValue();
    }

    baseEyeHeight_ = height;
    return Result<void>::Success();
}

Vec3d Pawn::PawnViewLocation() const noexcept {
    // UE GetPawnViewLocation(Pawn.cpp:355).
    return ActorLocation() + Vec3d(0.0, 0.0, EyeHeight());
}

Vec3d Pawn::NavAgentLocation() const noexcept {
    // UE APawn::GetNavAgentLocation(Pawn.h:336).
    return ActorLocation() - Vec3d(0.0, 0.0, EyeHeight());
}

ObjectHandle Pawn::PathFollowingAgent() const noexcept {
    // UE NavLinkProxy·NavLinkCustomComponent: 자기 경로 추종, 없으면 Controller의 것.
    const ObjectHandle own = Actor::PathFollowingAgent();
    if (!own.IsNull() || controller_.IsNull() || !HasWorld()) {
        return own;
    }

    auto found = GetWorld().With<Controller>(
        controller_, [](Controller& value) noexcept { return value.PathFollowingAgent(); });
    return found ? found.Value() : ObjectHandle();
}

bool Pawn::IsBasedOnActor(ObjectHandle other) const noexcept {
    // UE APawn::IsBasedOnActor(Pawn.cpp:1258): 이동 base의 소유 Actor가 other면 참.
    const ObjectHandle base = MovementBaseComponent();
    if (!base.IsNull() && !other.IsNull() && HasWorld()) {
        auto owner = GetWorld().With<Component>(
            base, [](Component& component) noexcept { return component.GetOwner(); });
        if (owner && owner.Value() == other) {
            return true;
        }
    }

    return Actor::IsBasedOnActor(other);
}

void Pawn::MoveGoalReachTest(ObjectHandle movingActor, const Vec3d& moveOffset, Vec3d& goalOffset,
                             double& goalRadius, double& goalHalfHeight) const noexcept {
    // UE GetMoveGoalReachTest(Pawn.cpp:1203).
    (void)movingActor;
    (void)moveOffset;
    goalOffset = Vec3d();
    SimpleCollisionCylinder(goalRadius, goalHalfHeight);
}

// --- PawnMovementComponent ---

PawnMovementComponent::PawnMovementComponent(Allocator& allocator) noexcept
    : NavMovementComponent(allocator) {
}

Result<void> PawnMovementComponent::SetUpdatedComponent(ObjectHandle component) noexcept {
    // UE SetUpdatedComponent(PawnMovementComponent.cpp:18): Pawn이 소유한 대상만 받는다(ERD87).
    ObjectHandle pawn;
    if (!component.IsNull() && HasWorld()) {
        World& world = GetWorld();
        auto owner = world.With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.GetOwner(); });
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        if (owner.Value().IsNull() || !world.With<Pawn>(owner.Value(), [](Pawn&) noexcept {})) {
            // 자동 대상 등록은 OnRegister·OnAwake·OnStart에서 다시 시도하므로 한 번만 알린다(UE
            // ensure도 한 번).
            if (!warnedNonPawnOwner_) {
                warnedNonPawnOwner_ = true;
                Log::Warning(LogGameplay,
                             "Pawn movement component must update a component owned by a Pawn");
            }

            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        pawn = owner.Value();
    }

    if (auto base = NavMovementComponent::SetUpdatedComponent(component); !base) {
        return base;
    }

    pawnOwner_ = UpdatedComponent().IsNull() ? ObjectHandle{} : pawn;
    return Result<void>::Success();
}

ObjectHandle PawnMovementComponent::ControllerHandle() const noexcept {
    if (pawnOwner_.IsNull() || !HasWorld()) {
        return {};
    }

    auto controller = GetWorld().With<Pawn>(
        pawnOwner_, [](Pawn& pawn) noexcept { return pawn.ControllerHandle(); });
    return controller ? controller.Value() : ObjectHandle{};
}

void PawnMovementComponent::AddInputVector(const Vec3d& worldAccel, bool force) noexcept {
    // UE AddInputVector(:64).
    if (pawnOwner_.IsNull() || !HasWorld()) {
        return;
    }

    (void)GetWorld().With<Pawn>(
        pawnOwner_, [&](Pawn& pawn) noexcept { pawn.InternalAddMovementInput(worldAccel, force); });
}

Vec3d PawnMovementComponent::PendingInputVector() const noexcept {
    if (pawnOwner_.IsNull() || !HasWorld()) {
        return Vec3d();
    }

    auto input = GetWorld().With<Pawn>(
        pawnOwner_, [](Pawn& pawn) noexcept { return pawn.PendingMovementInputVector(); });
    return input ? input.Value() : Vec3d();
}

Vec3d PawnMovementComponent::LastInputVector() const noexcept {
    if (pawnOwner_.IsNull() || !HasWorld()) {
        return Vec3d();
    }

    auto input = GetWorld().With<Pawn>(
        pawnOwner_, [](Pawn& pawn) noexcept { return pawn.LastMovementInputVector(); });
    return input ? input.Value() : Vec3d();
}

Vec3d PawnMovementComponent::ConsumeInputVector() noexcept {
    // UE ConsumeInputVector(:82).
    if (pawnOwner_.IsNull() || !HasWorld()) {
        return Vec3d();
    }

    auto input = GetWorld().With<Pawn>(
        pawnOwner_, [](Pawn& pawn) noexcept { return pawn.InternalConsumeMovementInputVector(); });
    return input ? input.Value() : Vec3d();
}

bool PawnMovementComponent::IsMoveInputIgnored() const noexcept {
    // UE IsMoveInputIgnored(:50): 대상·Pawn이 없으면 움직일 것이 없다.
    if (UpdatedComponent().IsNull() || pawnOwner_.IsNull() || !HasWorld()) {
        return true;
    }

    auto ignored = GetWorld().With<Pawn>(
        pawnOwner_, [](Pawn& pawn) noexcept { return pawn.IsMoveInputIgnored(); });
    return !ignored || ignored.Value();
}

void PawnMovementComponent::RequestPathMove(const Vec3d& moveInput) noexcept {
    // UE RequestPathMove(:87).
    AddInputVector(moveInput, false);
}

// --- FloatingPawnMovement ---

FloatingPawnMovement::FloatingPawnMovement(Allocator& allocator) noexcept
    : PawnMovementComponent(allocator) {
}

Result<void> FloatingPawnMovement::SetMaxSpeed(double speed) noexcept {
    if (!math::IsFinite(speed) || speed < 0.0) {
        return InvalidMovementValue();
    }

    return AssignMaxSpeed(speed);
}

Result<void> FloatingPawnMovement::SetAcceleration(double acceleration) noexcept {
    if (!math::IsFinite(acceleration)) {
        return InvalidMovementValue();
    }

    return AssignAcceleration(acceleration);
}

Result<void> FloatingPawnMovement::SetDeceleration(double deceleration) noexcept {
    if (!math::IsFinite(deceleration)) {
        return InvalidMovementValue();
    }

    return AssignDeceleration(deceleration);
}

Result<void> FloatingPawnMovement::SetTurningBoost(double boost) noexcept {
    if (!math::IsFinite(boost) || boost < 0.0) {
        return InvalidMovementValue();
    }

    return AssignTurningBoost(boost);
}

Result<bool> FloatingPawnMovement::ResolvePenetration(const Vec3d& adjustment, const HitResult& hit,
                                                      const Quatd& rotation) noexcept {
    // UE ResolvePenetrationImpl(FloatingPawnMovement.cpp:147): 모은 값을 돌려준다.
    auto resolved = PawnMovementComponent::ResolvePenetration(adjustment, hit, rotation);
    if (!resolved) {
        return resolved;
    }

    positionCorrected_ = positionCorrected_ || resolved.Value();
    return Result<bool>::Success(positionCorrected_);
}

void FloatingPawnMovement::OnTick(const TickContext& context) noexcept {
    TickFloating(context, context.deltaSeconds);
}

void FloatingPawnMovement::TickFloating(const TickContext& context, double deltaSeconds) noexcept {
    // UE TickComponent(:23–81). 기반 Tick이 먼저 사라진 대상을 푼다(UE는 파괴 대기 대상이
    // ShouldSkipUpdate를 통과해 Super가 푼다 — Rotating과 같은 이유, 26.3절).
    PawnMovementComponent::OnTick(context);
    if (ShouldSkipUpdate() || PawnOwner().IsNull() || UpdatedComponent().IsNull()) {
        return;
    }

    // 로컬 Controller가 조종할 때만 움직인다.
    struct ControllerView {
        bool local = false;
        bool localPlayer = false;
        bool followingPath = false;
    };

    const ObjectHandle controller = ControllerHandle();
    if (controller.IsNull()) {
        return;
    }

    auto view = GetWorld().With<Controller>(controller, [](Controller& value) noexcept {
        ControllerView result;
        result.local = value.IsLocalController();
        result.localPlayer = value.IsLocalPlayerController();
        result.followingPath = value.IsFollowingAPath();
        return result;
    });
    if (!view || !view.Value().local) {
        return;
    }

    // 플레이어와 경로를 따르지 않는 AI는 입력을 적용하고, 경로를 따르는 AI는 최대 속도로 자른다.
    if (view.Value().localPlayer || !view.Value().followingPath ||
        GetNavMovementProperties().useAccelerationForPaths) {
        ApplyControlInputToVelocity(deltaSeconds);
    } else if (IsExceedingMaxSpeed(maxSpeed_)) {
        velocity_ = component_checks::SafeNormal(velocity_) * maxSpeed_;
    }

    // KillZ 아래면 속도 Z를 위로 고친다(UE FPM:52 — 입력 적용 뒤·이동 전).
    (void)LimitWorldBounds();
    positionCorrected_ = false;
    const Vec3d delta = velocity_ * deltaSeconds;
    if (!delta.IsNearlyZero(MinMoveDelta)) {
        const Vec3d oldLocation = UpdatedLocation();
        const Quatd rotation = UpdatedRotation();
        HitResult hit;
        (void)SafeMoveUpdatedComponent(delta, rotation, true, hit, TeleportMode::None);
        if (hit.IsValidBlockingHit()) {
            HandleImpact(hit, deltaSeconds, delta);
            // 남은 거리를 면을 따라 미끄러진다.
            (void)SlideAlongSurface(delta, 1.0 - hit.time, hit.normal, hit, true);
        }

        // 침투 보정 위치 변화로 방향이 크게 뒤집히지 않게, 보정되지 않았을 때만 위치 차로 속도를
        // 구한다.
        if (!positionCorrected_ && deltaSeconds > 0.0 && !UpdatedComponent().IsNull()) {
            velocity_ = (UpdatedLocation() - oldLocation) * (1.0 / deltaSeconds);
        }
    }

    UpdateComponentVelocity();
}

void FloatingPawnMovement::ApplyControlInputToVelocity(double deltaSeconds) noexcept {
    // UE ApplyControlInputToVelocity(:103–145).
    const Vec3d controlAcceleration = math::ClampedToMaxSize(PendingInputVector(), 1.0);
    const double analog =
        controlAcceleration.LengthSquared() > 0.0 ? controlAcceleration.Length() : 0.0;
    const double maxPawnSpeed = MaxSpeed() * analog;
    const bool exceeding = IsExceedingMaxSpeed(maxPawnSpeed);
    if (analog > 0.0 && !exceeding) {
        // 속도 크기를 늘리지 않고 방향을 acceleration보다 빨리 돌린다.
        if (velocity_.LengthSquared() > 0.0) {
            const double timeScale = math::Clamp(deltaSeconds * turningBoost_, 0.0, 1.0);
            velocity_ =
                velocity_ + (controlAcceleration * velocity_.Length() - velocity_) * timeScale;
        }
    } else if (velocity_.LengthSquared() > 0.0) {
        // 감속으로 속도 크기를 줄인다.
        const Vec3d oldVelocity = velocity_;
        const double speed =
            math::Max(velocity_.Length() - math::Abs(deceleration_) * deltaSeconds, 0.0);
        velocity_ = component_checks::SafeNormal(velocity_) * speed;
        // 최대 속도를 넘던 중이면 제동이 최대 속도 아래로 내리지 않는다.
        if (exceeding && velocity_.LengthSquared() < maxPawnSpeed * maxPawnSpeed) {
            velocity_ = component_checks::SafeNormal(oldVelocity) * maxPawnSpeed;
        }
    }

    // 가속을 더하고 속도 크기를 자른다.
    const double newMaxSpeed =
        IsExceedingMaxSpeed(maxPawnSpeed) ? velocity_.Length() : maxPawnSpeed;
    velocity_ = velocity_ + controlAcceleration * (math::Abs(acceleration_) * deltaSeconds);
    velocity_ = math::ClampedToMaxSize(velocity_, newMaxSpeed);
    (void)ConsumeInputVector();
}

// --- SpectatorPawnMovement ---

SpectatorPawnMovement::SpectatorPawnMovement(Allocator& allocator) noexcept
    : FloatingPawnMovement(allocator) {
    deceleration_ = DefaultSpectatorDeceleration;
    // UE ASpectatorPawn 생성자(SpectatorPawn.cpp:25): 관전자는 물리 볼륨을 추적하지 않는다.
    SetComponentShouldUpdatePhysicsVolume(false);
}

bool FloatingPawnMovement::LimitWorldBounds() noexcept {
    // UE LimitWorldBounds(FloatingPawnMovement.cpp:87–103).
    if (UpdatedComponent().IsNull() || !HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    if (!world.AreWorldBoundsChecksEnabled()) {
        return false;
    }

    const double killZ = world.SettingsValues().killZ;
    const double z = UpdatedLocation().z;
    if (z < killZ) {
        velocity_.z = math::Min(MaxSpeed(), killZ - z + 2.0);
        return true;
    }

    return false;
}

void SpectatorPawnMovement::OnTick(const TickContext& context) noexcept {
    // UE TickComponent(SpectatorPawnMovement.cpp:26–37): 시간 배율을 무시하면 unscaled delta. Pawn·
    // 대상 확인은 TickFloating이 기반 Tick(사라진 대상 해제) 뒤에 한다.
    TickFloating(context,
                 ignoreTimeDilation_ ? context.unscaledDeltaSeconds : context.deltaSeconds);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> FloatingPawnMovement::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<FloatingPawnMovement>;
    if (field == Type::NotifyId<&FloatingPawnMovement::maxSpeed_>()) {
        return AssignMaxSpeed(math::Max(maxSpeed_, 0.0));
    }

    if (field == Type::NotifyId<&FloatingPawnMovement::turningBoost_>()) {
        return AssignTurningBoost(math::Max(turningBoost_, 0.0));
    }

    return PawnMovementComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
