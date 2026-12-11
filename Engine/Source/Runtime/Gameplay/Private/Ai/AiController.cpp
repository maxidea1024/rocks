#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/BrainComponent.generated.h>
#include <Gameplay/Ai/BrainComponent.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/PathFollowingAgentComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

// AiController다(UE AAIController — Docs/Design/EngineRuntime 39.3절, CR39b).
namespace rocks {

namespace {

bool FiniteAiVector(const Vec3d& value) noexcept {
    return math::IsFinite(value.x) && math::IsFinite(value.y) && math::IsFinite(value.z);
}

bool FiniteAiRotator(const Rotator<double>& value) noexcept {
    return math::IsFinite(value.pitch) && math::IsFinite(value.yaw) && math::IsFinite(value.roll);
}

// actor의 root 회전(root가 없으면 0)이다(UE GetActorRotation).
Rotator<double> AiActorRotation(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return Rotator<double>();
    }

    auto rotation = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldQuaternion(); });
    if (!rotation) {
        return Rotator<double>();
    }

    auto rotator = Rotator<double>::TryFromQuaternion(rotation.Value());
    return rotator ? rotator.Value() : Rotator<double>();
}

} // namespace

AiController::AiController(Allocator& allocator) noexcept
    : Controller(allocator), moveCompleted(allocator), focus_(allocator) {
    // UE AController 생성자 PrimaryActorTick.bCanEverTick(pause 중에는 Tick하지 않는다).
    PrimaryTick().tick = true;
}

AiController::~AiController() noexcept = default;

// --- focus ---

bool AiController::IsLiveActor(ObjectHandle actor) const noexcept {
    if (actor.IsNull() || !HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    return !world.IsPendingDestroy(actor) && world.With<Actor>(actor, [](Actor&) noexcept {});
}

Result<void> AiController::SetFocalPoint(const Vec3d& point, uint8 priority) noexcept {
    // UE SetFocalPoint(AIC:174).
    if (!FiniteAiVector(point)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClearFocus(priority);
    if (priority >= focus_.Size()) {
        if (auto grown = focus_.TryResize(static_cast<usize>(priority) + 1); !grown) {
            return grown;
        }
    }

    focus_[priority].position = point;
    return Result<void>::Success();
}

Result<void> AiController::SetFocus(ObjectHandle actor, uint8 priority) noexcept {
    // UE SetFocus(AIC:270).
    ClearFocus(priority);
    if (actor.IsNull()) {
        return Result<void>::Success();
    }

    if (priority >= focus_.Size()) {
        if (auto grown = focus_.TryResize(static_cast<usize>(priority) + 1); !grown) {
            return grown;
        }
    }

    focus_[priority].actor = actor;
    return Result<void>::Success();
}

void AiController::ClearFocus(uint8 priority) noexcept {
    // UE ClearFocus(AIC:287).
    if (priority < focus_.Size()) {
        focus_[priority].actor = {};
        focus_[priority].position = {};
    }
}

Optional<Vec3d> AiController::FocalPointOnActor(ObjectHandle actor) const noexcept {
    // UE GetFocalPointOnActor(AIC:250).
    if (!IsLiveActor(actor)) {
        return {};
    }

    auto location =
        GetWorld().With<Actor>(actor, [](Actor& value) noexcept { return value.ActorLocation(); });
    if (!location) {
        return {};
    }

    return location.Value();
}

Optional<Vec3d> AiController::FocalPointForPriority(uint8 priority) const noexcept {
    // UE GetFocalPointForPriority(AIC:189).
    if (priority >= focus_.Size()) {
        return {};
    }

    const FocusItem& item = focus_[priority];
    if (IsLiveActor(item.actor)) {
        return FocalPointOnActor(item.actor);
    }

    return item.position;
}

Optional<Vec3d> AiController::FocalPoint() const noexcept {
    // UE GetFocalPoint(AIC:211): 높은 칸부터.
    for (usize index = focus_.Size(); index > 0; --index) {
        const FocusItem& item = focus_[index - 1];
        if (IsLiveActor(item.actor)) {
            return FocalPointOnActor(item.actor);
        }

        if (item.position.HasValue()) {
            return item.position;
        }
    }

    return {};
}

ObjectHandle AiController::FocusActor() const noexcept {
    // UE GetFocusActor(AIC:233): 위치 칸을 먼저 만나면 멈춘다.
    for (usize index = focus_.Size(); index > 0; --index) {
        const FocusItem& item = focus_[index - 1];
        if (IsLiveActor(item.actor)) {
            return item.actor;
        }

        if (item.position.HasValue()) {
            return {};
        }
    }

    return {};
}

ObjectHandle AiController::FocusActorForPriority(uint8 priority) const noexcept {
    if (priority >= focus_.Size() || !IsLiveActor(focus_[priority].actor)) {
        return {};
    }

    return focus_[priority].actor;
}

// --- control rotation ---

void AiController::SetControlRotation(const Rotator<double>& rotation) noexcept {
    // UE AAIController::SetControlRotation(AIC:426).
    if (!FiniteAiRotator(rotation)) {
        Log::Warning(LogGameplay, "Ignored non-finite AI control rotation");
        return;
    }

    if (ControlRotation().Equals(rotation, RotationTolerance)) {
        return;
    }

    Controller::SetControlRotation(rotation);
    const ObjectHandle root = RootComponent();
    if (skipRootComponentUpdate_ || root.IsNull() || !HasWorld()) {
        return;
    }

    auto rotated = GetWorld().With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        if (scene.IsAbsoluteRotation()) {
            (void)scene.SetWorldLocationAndRotation(scene.WorldLocation(), rotation.ToQuaternion());
        }
    });
    (void)rotated;
}

void AiController::UpdateControlRotation(double deltaSeconds, bool updatePawn) noexcept {
    // UE UpdateControlRotation(AIC:445–481).
    const ObjectHandle pawn = PawnHandle();
    if (pawn.IsNull() || !HasWorld()) {
        return;
    }

    World& world = GetWorld();
    Rotator<double> next = ControlRotation();
    const Optional<Vec3d> focal = FocalPoint();
    if (focal.HasValue()) {
        auto view =
            world.With<Pawn>(pawn, [](Pawn& value) noexcept { return value.PawnViewLocation(); });
        if (!view) {
            return;
        }

        next = Rotator<double>::FromDirection(focal.Value() - view.Value());
    } else if (setControlRotationFromPawnOrientation_) {
        next = AiActorRotation(world, pawn);
    }

    // 다른 Pawn을 바라볼 때만 pitch를 둔다.
    if (next.pitch != 0.0) {
        const ObjectHandle focusActor = FocusActor();
        if (focusActor.IsNull() || !world.With<Pawn>(focusActor, [](Pawn&) noexcept {})) {
            next.pitch = 0.0;
        }
    }

    SetControlRotation(next);
    if (!updatePawn) {
        return;
    }

    if (!AiActorRotation(world, pawn).Equals(next, RotationTolerance)) {
        auto faced = world.With<Pawn>(
            pawn, [&](Pawn& value) noexcept { value.FaceRotation(next, deltaSeconds); });
        (void)faced;
    }
}

void AiController::OnTick(const TickContext& context) noexcept {
    // UE Tick(AIC:58): Super Tick 뒤 UpdateControlRotation.
    OnControllerTick(context);
    UpdateControlRotation(context.deltaSeconds, true);
}

// --- brain ---

Result<void> AiController::SetBrain(ObjectHandle brain) noexcept {
    if (brain.IsNull()) {
        brain_ = {};
        return Result<void>::Success();
    }

    auto owner = GetWorld().With<BrainComponent>(
        brain, [](BrainComponent& value) noexcept { return value.GetOwner(); });
    if (!owner || owner.Value() != Handle()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    brain_ = brain;
    return Result<void>::Success();
}

void AiController::CleanupBrainComponent() noexcept {
    // UE CleanupBrainComponent(AIC:575).
    if (brain_.IsNull()) {
        return;
    }

    auto cleaned = GetWorld().With<BrainComponent>(
        brain_, [](BrainComponent& value) noexcept { value.Cleanup(); });
    (void)cleaned;
}

// --- Possess ---

Result<void> AiController::OnPossess(ObjectHandle pawn) noexcept {
    // UE OnPossess(AIC:484). 파괴 대기 Pawn은 Controller::Possess가 이미 거절한다.
    if (auto possessed = Controller::OnPossess(pawn); !possessed) {
        return possessed;
    }

    if (PawnHandle().IsNull()) {
        return Result<void>::Success();
    }

    World& world = GetWorld();
    auto initialized = world.With<PathFollowingComponent>(
        pathFollowing.Handle(), [](PathFollowingComponent& value) noexcept { value.Initialize(); });
    (void)initialized;
    if (wantsPlayerState) {
        SetState(ControllerState::Playing);
    }

    if (startAiLogicOnPossess_ && !brain_.IsNull()) {
        auto started = world.With<BrainComponent>(
            brain_, [](BrainComponent& value) noexcept { value.StartLogic(); });
        (void)started;
    }

    return Result<void>::Success();
}

void AiController::OnUnPossess() noexcept {
    // UE OnUnPossess(AIC:540).
    Controller::OnUnPossess();
    auto cleaned = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(), [](PathFollowingComponent& value) noexcept { value.Cleanup(); });
    (void)cleaned;
    if (stopAiLogicOnUnpossess_) {
        CleanupBrainComponent();
    }
}

void AiController::OnNewPawn(ObjectHandle pawn) noexcept {
    auto noted = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(),
        [pawn](PathFollowingComponent& value) noexcept { value.OnNewPawn(pawn); });
    (void)noted;
}

void AiController::AddPawnTickDependency(ObjectHandle pawn) noexcept {
    // ERD127: 경로 추종이 이번 프레임 넣은 속도·입력을 같은 프레임 이동이 쓴다.
    Controller::AddPawnTickDependency(pawn);
    if (pathFollowing.Handle().IsNull()) {
        return;
    }

    World& world = GetWorld();
    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    if (movement && !movement.Value().IsNull()) {
        auto added =
            world.AddTickPrerequisite(TickPoint{movement.Value()},
                                      TickPoint{pathFollowing.Handle()}, TickEdgeSource::Framework);
        (void)added;
    }
}

void AiController::RemovePawnTickDependency(ObjectHandle pawn) noexcept {
    Controller::RemovePawnTickDependency(pawn);
    if (pathFollowing.Handle().IsNull()) {
        return;
    }

    World& world = GetWorld();
    auto movement = world.With<Pawn>(
        pawn, [](Pawn& value) noexcept { return value.MovementComponentHandle(); });
    if (movement && !movement.Value().IsNull()) {
        auto removed = world.RemoveTickPrerequisite(TickPoint{movement.Value()},
                                                    TickPoint{pathFollowing.Handle()},
                                                    TickEdgeSource::Framework);
        (void)removed;
    }
}

// --- 이동 ---

void AiController::StopMovement() noexcept {
    // UE StopMovement(AIC:817).
    const ObjectHandle self = Handle();
    auto stopped = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(), [self](PathFollowingComponent& value) noexcept {
            value.AbortMove(self, PathFollowingResultFlags::MovementStop |
                                      PathFollowingResultFlags::ForcedScript);
        });
    (void)stopped;
}

PathFollowingStatus AiController::MoveStatus() const noexcept {
    if (pathFollowing.Handle().IsNull() || !HasWorld()) {
        return PathFollowingStatus::Idle;
    }

    auto status = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(),
        [](PathFollowingComponent& value) noexcept { return value.Status(); });
    return status ? status.Value() : PathFollowingStatus::Idle;
}

bool AiController::IsFollowingAPath() const noexcept {
    // UE IsFollowingAPath(AIC:962).
    return MoveStatus() != PathFollowingStatus::Idle;
}

AiRequestId AiController::CurrentMoveRequestId() const noexcept {
    if (pathFollowing.Handle().IsNull() || !HasWorld()) {
        return AiRequestId::Invalid();
    }

    auto id = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(),
        [](PathFollowingComponent& value) noexcept { return value.CurrentRequestId(); });
    return id ? id.Value() : AiRequestId::Invalid();
}

bool AiController::PauseMove(AiRequestId id) noexcept {
    // UE PauseMove(AIC:797).
    if (pathFollowing.Handle().IsNull() || !HasWorld()) {
        return false;
    }

    auto paused = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(), [id](PathFollowingComponent& value) noexcept {
            if (!id.IsEquivalent(value.CurrentRequestId())) {
                return false;
            }

            value.PauseMove(id, PathFollowingVelocityMode::Reset);
            return true;
        });
    return paused && paused.Value();
}

bool AiController::ResumeMove(AiRequestId id) noexcept {
    // UE ResumeMove(AIC:807).
    if (pathFollowing.Handle().IsNull() || !HasWorld()) {
        return false;
    }

    auto resumed = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(), [id](PathFollowingComponent& value) noexcept {
            if (!id.IsEquivalent(value.CurrentRequestId())) {
                return false;
            }

            value.ResumeMove(id);
            return true;
        });
    return resumed && resumed.Value();
}

bool AiController::HasPartialPath() const noexcept {
    // UE HasPartialPath(AIC:957).
    if (pathFollowing.Handle().IsNull() || !HasWorld()) {
        return false;
    }

    auto partial = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(),
        [](PathFollowingComponent& value) noexcept { return value.HasPartialPath(); });
    return partial && partial.Value();
}

Optional<Vec3d> AiController::ImmediateMoveDestination() const noexcept {
    // UE GetImmediateMoveDestination(AIC:972).
    if (pathFollowing.Handle().IsNull() || !HasWorld()) {
        return {};
    }

    auto destination = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(),
        [](PathFollowingComponent& value) noexcept { return value.CurrentTargetLocation(); });
    return destination ? destination.Value() : Optional<Vec3d>();
}

void AiController::SetMoveBlockDetection(bool enable) noexcept {
    // UE SetMoveBlockDetection(AIC:977).
    if (pathFollowing.Handle().IsNull() || !HasWorld()) {
        return;
    }

    auto set = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(),
        [enable](PathFollowingComponent& value) noexcept { value.SetBlockDetectionState(enable); });
    (void)set;
}

void AiController::HandleMoveFinished(AiRequestId requestId,
                                      const PathFollowingResult& result) noexcept {
    // UE OnMoveCompleted 구독(AIC:985–989): 이벤트 → hook.
    World& world = GetWorld();
    moveCompleted.Broadcast({world.Objects(), world.Access(), Handle()}, requestId, result.code);
    OnMoveCompleted(requestId, result);
}

// --- 수명 ---

Result<void> AiController::OnFrameworkPostAwake() noexcept {
    if (auto base = Controller::OnFrameworkPostAwake(); !base) {
        return base;
    }

    World& world = GetWorld();
    if (!pathFollowing.Handle().IsNull()) {
        // 경로 추종은 이 Controller의 subobject라 수명이 같다 — handle로 다시 찾는다.
        const ObjectHandle self = Handle();
        World* const owner = &world;
        auto subscribed = world.With<PathFollowingComponent>(
            pathFollowing.Handle(), [self, owner](PathFollowingComponent& value) noexcept {
                return value.requestFinished.TryAddLambda(
                    [self, owner](AiRequestId id, const PathFollowingResult& result) noexcept {
                        auto handled =
                            owner->With<AiController>(self, [&](AiController& controller) noexcept {
                                controller.HandleMoveFinished(id, result);
                            });
                        (void)handled;
                    });
            });
        if (!subscribed) {
            return Result<void>::Failure(subscribed.Error());
        }
    }

    // UE PostInitializeComponents의 FindComponentByClass<UBrainComponent>.
    if (brain_.IsNull()) {
        for (const ObjectHandle component : Components()) {
            if (world.With<BrainComponent>(component, [](BrainComponent&) noexcept {})) {
                brain_ = component;
                break;
            }
        }
    }

    return Result<void>::Success();
}

void AiController::OnFrameworkEndPlay(EndPlayReason reason) noexcept {
    Controller::OnFrameworkEndPlay(reason);
}

} // namespace rocks
