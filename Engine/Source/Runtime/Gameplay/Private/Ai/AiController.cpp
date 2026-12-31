#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <GameplayTasks/GameplayTasksComponent.generated.h>
#include <GameplayTasks/GameplayTasksComponent.h>
#include <GameplayTasks/GameplayTasksLog.h>
#include <GameplayTasks/Tasks/GameplayTaskClaimResource.h>
#include <Gameplay/Ai/AiBlackboardBase.generated.h>
#include <Gameplay/Ai/AiBlackboardBase.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/FindAiController.h>
#include <Gameplay/Ai/AiResources.h>
#include <Gameplay/Ai/AiTaskPriority.h>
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
#include <World/Navigation/NavPathResult.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>

// AiController다(UE AAIController — Docs/Design/EngineRuntime 39.3절 CR39b, 39.5절 CR39d).
namespace rocks {

namespace {

// 이동이 쓸 navigation system이다. navigation을 갖지 않는 World는 null이다(Docs/Design/Navigation
// 12.4절).
NavigationSystem* NavigationOf(World& world) noexcept {
    NavigationSystem* const navigation = world.GetNavigationSystem();
    return navigation != nullptr && navigation->HasNavigation() ? navigation : nullptr;
}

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
    : Controller(allocator), moveCompleted(allocator), focus_(allocator),
      moveAllocator_(&allocator), defaultNavigationFilter_(allocator) {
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

bool AiController::ShouldSyncBlackboardWith(
    const AiBlackboardBase& otherBlackboard) const noexcept {
    // UE AAIController::ShouldSyncBlackboardWith(AIC:1153): 두 에셋이 관련됐을 때만.
    if (blackboard_.IsNull() || !HasWorld()) {
        return false;
    }

    auto related =
        GetWorld().With<AiBlackboardBase>(blackboard_, [&](AiBlackboardBase& mine) noexcept {
            return mine.IsBlackboardRelatedTo(otherBlackboard);
        });
    return related && related.Value();
}

// --- perception(Docs/Design/AiRuntime 9.6절) ---

void AiController::SetPerceptionComponent(ObjectHandle component) noexcept {
    // UE SetPerceptionComponent(AIC:300): 이미 있으면 경고하고 바꾼다.
    if (!perceptionComponent_.IsNull() && perceptionComponent_ != component) {
        Log::Warning(LogGameplay, "AI controller #{Slot} already has a perception component",
                     Handle().slot);
    }

    perceptionComponent_ = component;
}

// --- blackboard(Docs/Design/AiRuntime 6.7절) ---

Result<void> AiController::SetBlackboard(ObjectHandle blackboard) noexcept {
    if (blackboard.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto owner = GetWorld().With<AiBlackboardBase>(
        blackboard, [](AiBlackboardBase& value) noexcept { return value.GetOwner(); });
    if (!owner || owner.Value() != Handle()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    blackboard_ = blackboard;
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

    AttachGameplayTasks(PawnHandle());
    if (startAiLogicOnPossess_ && !brain_.IsNull()) {
        auto started = world.With<BrainComponent>(
            brain_, [](BrainComponent& value) noexcept { value.StartLogic(); });
        (void)started;
    }

    return Result<void>::Success();
}

void AiController::OnUnPossess() noexcept {
    // UE OnUnPossess(AIC:541). controller 소유 task는 기반 앞에서 끝낸다(task가 Pawn·controller를
    // 볼 수 있게, brain 잠금이 brain 정리 앞에 풀리게).
    World& world = GetWorld();
    bool cleanupTasks = false;
    if (!gameplayTasks_.IsNull()) {
        auto owner = world.With<Component>(
            gameplayTasks_, [](Component& value) noexcept { return value.GetOwner(); });
        cleanupTasks = owner && owner.Value() == PawnHandle();
    }

    if (cleanupTasks) {
        const ObjectHandle self = Handle();
        auto ended = world.With<GameplayTasksComponent>(
            gameplayTasks_, [self](GameplayTasksComponent& value) noexcept {
                value.EndAllResourceConsumingTasksOwnedBy(self);
            });
        (void)ended;
    }

    Controller::OnUnPossess();
    auto cleaned = world.With<PathFollowingComponent>(
        pathFollowing.Handle(), [](PathFollowingComponent& value) noexcept { value.Cleanup(); });
    (void)cleaned;
    if (stopAiLogicOnUnpossess_) {
        CleanupBrainComponent();
    }

    if (cleanupTasks) {
        DetachGameplayTasks();
    }
}

// --- gameplay task ---

void AiController::AttachGameplayTasks(ObjectHandle pawn) noexcept {
    World& world = GetWorld();
    if (gameplayTasks_.IsNull()) {
        // UE: AI가 조종하는 Pawn은 GameplayTasksComponent가 있어야 한다 — 없으면 붙인다.
        ObjectHandle found = world.FindComponent<GameplayTasksComponent>(pawn);
        if (found.IsNull()) {
            auto added = world.AddComponent<GameplayTasksComponent>(pawn);
            if (!added) {
                Log::Error(LogGameplay,
                           "AI controller could not add a GameplayTasksComponent to its pawn: "
                           "{Error}",
                           ErrorCodeName(added.Error()));
                return;
            }

            found = added.Value();
        }

        gameplayTasks_ = found;
    }

    if (claimedSubscription_.IsValid()) {
        return;
    }

    const ObjectHandle self = Handle();
    World* const owner = &world;
    auto subscribed = world.With<GameplayTasksComponent>(
        gameplayTasks_, [self, owner](GameplayTasksComponent& value) noexcept {
            return value.claimedResourcesChanged.TryAddLambda(
                [self, owner](GameplayResourceSet claimed, GameplayResourceSet released) noexcept {
                    auto handled =
                        owner->With<AiController>(self, [&](AiController& controller) noexcept {
                            controller.OnGameplayTaskResourcesClaimed(claimed, released);
                        });
                    (void)handled;
                });
        });
    if (!subscribed) {
        Log::Error(LogGameplay,
                   "AI controller could not subscribe to the claimed gameplay task resources: "
                   "{Error}",
                   ErrorCodeName(subscribed.Error()));
        return;
    }

    claimedSubscription_ = subscribed.Value();
}

void AiController::DetachGameplayTasks() noexcept {
    if (claimedSubscription_.IsValid()) {
        const DelegateHandle subscription = claimedSubscription_;
        auto removed = GetWorld().With<GameplayTasksComponent>(
            gameplayTasks_, [subscription](GameplayTasksComponent& value) noexcept {
                (void)value.claimedResourcesChanged.Remove(subscription);
            });
        (void)removed;
        claimedSubscription_ = DelegateHandle();
    }

    gameplayTasks_ = ObjectHandle();
}

void AiController::OnGameplayTaskResourcesClaimed(GameplayResourceSet newlyClaimed,
                                                  GameplayResourceSet freshlyReleased) noexcept {
    // UE OnGameplayTaskResourcesClaimed(AIC:1187).
    if (brain_.IsNull()) {
        return;
    }

    auto locked = GetWorld().With<BrainComponent>(brain_, [&](BrainComponent& value) noexcept {
        if (newlyClaimed.HasId(AiResourceLogic)) {
            value.LockResource(AiRequestPriority::Logic);
        } else if (freshlyReleased.HasId(AiResourceLogic)) {
            value.ClearResourceLock(AiRequestPriority::Logic);
        }
    });
    (void)locked;
}

void AiController::ClaimTaskResource(GameplayTaskResourceId id) noexcept {
    // UE ClaimTaskResource(AIC:1053).
    if (gameplayTasks_.IsNull() || !id.IsValid() || scriptClaimedResources_.HasId(id)) {
        return;
    }

    scriptClaimedResources_.AddId(id);
    Log::Info(LogGameplayTasks, "ClaimTaskResource {Id}", static_cast<uint32>(id.value));
    World& world = GetWorld();
    auto claimed = GameplayTaskClaimResource::ClaimResource(world, Handle(), id,
                                                            AiTaskPriority::High, rocks::Name());
    if (!claimed) {
        Log::Warning(
            LogGameplayTasks,
            "ClaimTaskResource failed to create GameplayTaskClaimResource instance: {Error}",
            ErrorCodeName(claimed.Error()));
        return;
    }

    claimTasks_[id.value] = claimed.Value();
    GameplayTask& task = *claimed.Value();
    auto queued = world.With<GameplayTasksComponent>(
        gameplayTasks_,
        [&task](GameplayTasksComponent& value) noexcept { value.AddTaskReadyForActivation(task); });
    (void)queued;
}

void AiController::UnclaimTaskResource(GameplayTaskResourceId id) noexcept {
    // UE UnclaimTaskResource(AIC:1075).
    if (gameplayTasks_.IsNull() || !id.IsValid() || !scriptClaimedResources_.HasId(id)) {
        return;
    }

    scriptClaimedResources_.RemoveId(id);
    Log::Info(LogGameplayTasks, "UnclaimTaskResource {Id}", static_cast<uint32>(id.value));
    SharedPtr<GameplayTask> task = claimTasks_[id.value].Lock();
    claimTasks_[id.value] = WeakPtr<GameplayTask>();
    if (!task || task->IsFinished()) {
        Log::Warning(LogGameplayTasks,
                     "UnclaimTaskResource failed to find GameplayTaskClaimResource instance");
        return;
    }

    task->EndTask();
}

void AiController::OnNewPawn(ObjectHandle pawn) noexcept {
    auto noted = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(),
        [pawn](PathFollowingComponent& value) noexcept { value.OnNewPawn(pawn); });
    (void)noted;

    // UE SetPawn: 에셋이 있는 blackboard의 SelfActor를 새 Pawn(없으면 null)으로 한다.
    if (!blackboard_.IsNull()) {
        auto updated = GetWorld().With<AiBlackboardBase>(blackboard_,
                                                         [pawn](AiBlackboardBase& value) noexcept {
                                                             if (value.HasBlackboardAsset()) {
                                                                 value.SetSelfActor(pawn);
                                                             }
                                                         });
        (void)updated;
    }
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

// --- 이동 요청(39.5절) ---

Result<void> AiController::SetDefaultNavigationFilter(const NavQueryFilter* filter) noexcept {
    if (filter == nullptr) {
        hasDefaultNavigationFilter_ = false;
        defaultNavigationFilter_.areas.Clear();
        return Result<void>::Success();
    }

    if (filter == &defaultNavigationFilter_) {
        return Result<void>::Success();
    }

    // 앞 값을 지키려고 사본을 먼저 만든다.
    NavQueryFilter copy(*moveAllocator_);
    if (auto copied = copy.TryCopyFrom(*filter); !copied) {
        return copied;
    }

    defaultNavigationFilter_ = Move(copy);
    hasDefaultNavigationFilter_ = true;
    return Result<void>::Success();
}

Vec3d AiController::MoveAgentLocation() const noexcept {
    // UE AController::GetNavAgentLocation.
    const ObjectHandle pawn = PawnHandle();
    if (!pawn.IsNull() && HasWorld()) {
        auto location = GetWorld().With<Pawn>(
            pawn, [](Pawn& value) noexcept { return value.NavAgentLocation(); });
        if (location) {
            return location.Value();
        }
    }

    return ActorLocation();
}

NavAgentProperties AiController::MoveAgentProperties() const noexcept {
    if (pathFollowing.Handle().IsNull() || !HasWorld()) {
        return {};
    }

    auto properties = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(),
        [](PathFollowingComponent& value) noexcept { return value.AgentProperties(); });
    return properties ? properties.Value() : NavAgentProperties{};
}

void AiController::AbortMoveForNewRequest() noexcept {
    // UE MoveToActor·MoveToLocation(AIC:595): 한 요청만 둔다.
    if (pathFollowing.Handle().IsNull() || !HasWorld()) {
        return;
    }

    const ObjectHandle self = Handle();
    auto aborted = GetWorld().With<PathFollowingComponent>(
        pathFollowing.Handle(), [self](PathFollowingComponent& value) noexcept {
            if (value.Status() != PathFollowingStatus::Idle) {
                value.AbortMove(self,
                                PathFollowingResultFlags::ForcedScript |
                                    PathFollowingResultFlags::NewRequest,
                                AiRequestId::Current(), PathFollowingVelocityMode::Keep);
            }
        });
    (void)aborted;
}

PathFollowingRequestResult AiController::MoveToActor(ObjectHandle goal, double acceptanceRadius,
                                                     bool stopOnOverlap, bool usePathfinding,
                                                     bool canStrafe, const NavQueryFilter* filter,
                                                     bool allowPartialPath) noexcept {
    // UE MoveToActor(AIC:592).
    AbortMoveForNewRequest();
    AiMoveRequest request = AiMoveRequest::ToActor(goal);
    request.usePathfinding = usePathfinding;
    request.allowPartialPath = allowPartialPath;
    request.filter = filter != nullptr ? filter : DefaultNavigationFilter();
    request.acceptanceRadius = acceptanceRadius;
    request.reachTestIncludesAgentRadius = stopOnOverlap;
    request.canStrafe = canStrafe;
    return MoveTo(request);
}

PathFollowingRequestResult AiController::MoveToLocation(const Vec3d& dest, double acceptanceRadius,
                                                        bool stopOnOverlap, bool usePathfinding,
                                                        bool projectDestination, bool canStrafe,
                                                        const NavQueryFilter* filter,
                                                        bool allowPartialPath) noexcept {
    // UE MoveToLocation(AIC:612).
    AbortMoveForNewRequest();
    AiMoveRequest request = AiMoveRequest::ToLocation(dest);
    request.usePathfinding = usePathfinding;
    request.allowPartialPath = allowPartialPath;
    request.projectGoalLocation = projectDestination;
    request.filter = filter != nullptr ? filter : DefaultNavigationFilter();
    request.acceptanceRadius = acceptanceRadius;
    request.reachTestIncludesAgentRadius = stopOnOverlap;
    request.canStrafe = canStrafe;
    return MoveTo(request);
}

PathFollowingRequestResult AiController::MoveTo(const AiMoveRequest& request,
                                                NavPath* outPath) noexcept {
    // UE MoveTo(AIC:664).
    PathFollowingRequestResult result;
    if (!HasWorld()) {
        return result;
    }

    World& world = GetWorld();
    const bool goalActorAlive = request.IsMoveToActorRequest() &&
                                !world.IsPendingDestroy(request.goalActor) &&
                                world.With<Actor>(request.goalActor, [](Actor&) noexcept {});
    if (request.IsMoveToActorRequest() ? !goalActorAlive : !request.goalLocation.HasValue()) {
        Log::Error(LogGameplay, "AI move request is not valid: the goal actor no longer exists or "
                                "there is no goal");
        return result;
    }

    const ObjectHandle follower = pathFollowing.Handle();
    if (follower.IsNull()) {
        Log::Error(LogGameplay, "AI move request failed: the controller has no path following");
        return result;
    }

    AiMoveRequest move = request;
    bool canRequest = true;
    if (!move.IsMoveToActorRequest()) {
        if (!FiniteAiVector(move.goalLocation.Value())) {
            Log::Error(LogGameplay, "AI move request destination is not finite");
            canRequest = false;
        }

        // navigation이 없으면 투영하지 않는다(UE와 같다 — 질의 만들기가 실패한다).
        NavigationSystem* const navigation = NavigationOf(world);
        if (canRequest && move.projectGoalLocation && navigation != nullptr) {
            auto projected =
                navigation->ProjectPoint(move.goalLocation.Value(), {}, MoveAgentProperties());
            if (projected) {
                move.goalLocation = projected.Value().location;
            } else {
                Log::Error(LogGameplay, "AI move request could not project the destination to "
                                        "the navmesh");
                canRequest = false;
            }
        }
    }

    auto reached = world.With<PathFollowingComponent>(
        follower, [&](PathFollowingComponent& value) noexcept { return value.HasReached(move); });
    const bool atGoal = canRequest && reached && reached.Value();
    if (atGoal) {
        auto finished = world.With<PathFollowingComponent>(
            follower, [](PathFollowingComponent& value) noexcept {
                return value.RequestMoveWithImmediateFinish(PathFollowingResultCode::Success);
            });
        result.moveId = finished ? finished.Value() : AiRequestId::Invalid();
        result.code = PathFollowingRequestResultCode::AlreadyAtGoal;
        return result;
    }

    Allocator* const allocator = moveAllocator_;
    if (canRequest) {
        Vec3d start = MoveAgentLocation();
        bool merge = false;
        NavPath previous(*allocator);
        int64 previousIndex = 0;
        if (move.startFromPreviousPath) {
            // 지금 경로 사본을 받는다(합치기는 경로 추종 밖에서 한다).
            auto copied = world.With<PathFollowingComponent>(
                follower, [&](PathFollowingComponent& value) noexcept {
                    const NavPath* current = value.Path();
                    previousIndex = value.CurrentPathIndex();
                    return current != nullptr && value.HasValidPath() &&
                           previous.TryCopyFrom(*current).IsOk();
                });
            if (copied && copied.Value()) {
                start = previous.points.Last().location;
                merge = true;
            }
        }

        NavPathQuery query;
        NavPath path(*allocator);
        if (BuildPathfindingQuery(move, start, query) &&
            FindPathForMoveRequest(move, query, path)) {
            if (merge) {
                MergePaths(previous, previousIndex, path);
            }

            NavPath copy(*allocator);
            const bool copyPath = outPath != nullptr && copy.TryCopyFrom(path).IsOk();
            auto requested = world.With<PathFollowingComponent>(
                follower, [&](PathFollowingComponent& value) noexcept {
                    return value.RequestMove(move, Move(path), &query);
                });
            if (requested && requested.Value().IsValid()) {
                allowStrafe_ = move.canStrafe;
                result.moveId = requested.Value();
                result.code = PathFollowingRequestResultCode::RequestSuccessful;
                if (outPath != nullptr) {
                    if (copyPath) {
                        *outPath = Move(copy);
                    } else {
                        Log::Warning(LogGameplay, "AI move request could not copy the path for the "
                                                  "caller (OutOfMemory)");
                    }
                }
            }
        }
    }

    if (result.code == PathFollowingRequestResultCode::Failed) {
        auto finished = world.With<PathFollowingComponent>(
            follower, [](PathFollowingComponent& value) noexcept {
                return value.RequestMoveWithImmediateFinish(PathFollowingResultCode::Invalid);
            });
        result.moveId = finished ? finished.Value() : AiRequestId::Invalid();
    }

    return result;
}

bool AiController::BuildPathfindingQuery(const AiMoveRequest& request, const Vec3d& start,
                                         NavPathQuery& out) const noexcept {
    // UE BuildPathfindingQuery(AIC:841).
    if (!HasWorld()) {
        return false;
    }

    World& world = GetWorld();
    NavigationSystem* const navigation = NavigationOf(world);
    if (navigation == nullptr) {
        Log::Warning(LogGameplay, "AI move request needs a navigation system to build its query");
        return false;
    }

    Vec3d goal = request.goalLocation.HasValue() ? request.goalLocation.Value() : Vec3d();
    if (request.IsMoveToActorRequest()) {
        const ObjectHandle self = Handle();
        auto pawnGoal = world.With<Pawn>(request.goalActor, [&](Pawn& pawn) noexcept {
            return pawn.NavAgentLocation() + AiActorRotation(world, request.goalActor)
                                                 .ToQuaternion()
                                                 .RotateVector(pawn.MoveGoalOffset(self));
        });
        if (pawnGoal) {
            goal = pawnGoal.Value();
        } else {
            auto location = world.With<Actor>(
                request.goalActor, [](Actor& actor) noexcept { return actor.ActorLocation(); });
            if (location) {
                goal = location.Value();
            }
        }
    }

    out = NavPathQuery{};
    out.start = start;
    out.end = goal;
    out.filter = request.filter;
    out.allowPartialPaths = request.allowPartialPath;
    out.requireNavigableEndLocation = request.requireNavigableEndLocation;
    if (request.applyCostLimitFromHeuristic) {
        // UE FPathFindingQuery::ComputeCostLimitFromHeuristic(ND:102).
        if (request.costLimitFactor == NumericLimits<double>::Max()) {
            out.costLimit = UnlimitedNavPathCost;
        } else {
            // UE NavFilter->GetHeuristicScale: 요청 filter의 가장 낮은 이동 비용을 곱한 배율.
            auto scale = navigation->HeuristicScale(MoveAgentProperties(), request.filter);
            if (scale) {
                const double estimate = scale.Value() * Distance(start, goal);
                out.costLimit = math::Clamp(request.costLimitFactor * estimate,
                                            request.minimumCostLimit, UnlimitedNavPathCost);
            }
        }
    }

    if (!pathFollowing.Handle().IsNull()) {
        auto hooked = world.With<PathFollowingComponent>(
            pathFollowing.Handle(),
            [&out](PathFollowingComponent& value) noexcept { value.OnPathfindingQuery(out); });
        (void)hooked;
    }

    return true;
}

bool AiController::FindPathForMoveRequest(const AiMoveRequest& request, const NavPathQuery& query,
                                          NavPath& out) const noexcept {
    // UE FindPathForMoveRequest(AIC:899). 직선은 UE AAbstractNavData::FindPathAbstract다.
    if (!request.usePathfinding) {
        out.points.Clear();
        out.corridor.Clear();
        out.partial = false;
        out.cost = Distance(query.start, query.end);
        if (!out.points.TryPushBack(NavPathPoint{query.start}) ||
            !out.points.TryPushBack(NavPathPoint{query.end})) {
            Log::Warning(LogGameplay, "AI move request could not build a straight path "
                                      "(OutOfMemory)");
            return false;
        }

        return true;
    }

    NavigationSystem* const navigation = HasWorld() ? NavigationOf(GetWorld()) : nullptr;
    if (navigation == nullptr) {
        return false;
    }

    NavPathResult found = navigation->FindPath(query, MoveAgentProperties());
    if (found.result == NavQueryResult::Error) {
        Log::Error(LogGameplay, "AI move request path finding resulted in Error");
        return false;
    }

    if (found.result != NavQueryResult::Success || found.path.points.Size() < 2) {
        return false;
    }

    out = Move(found.path);
    return true;
}

void AiController::MergePaths(const NavPath& current, int64 currentPathIndex,
                              NavPath& inOut) const noexcept {
    // UE MergePaths(AIC:633).
    if (current.points.Size() < 2 || inOut.points.Size() < 2) {
        Log::Error(LogGameplay, "AI path merge needs two valid paths");
        return;
    }

    if (!current.points.Last().location.Equals(inOut.points[0].location,
                                               PathFollowingComponent::SamePointTolerance)) {
        Log::Error(LogGameplay, "AI path merge: the last point of the current path and the first "
                                "point of the new path do not match");
        return;
    }

    const usize start = currentPathIndex > 0 ? static_cast<usize>(currentPathIndex) : 0;
    if (start >= current.points.Size()) {
        return;
    }

    // 통로는 지금 구간 시작 다각형부터다(찾지 못하면 통로 전체).
    usize corridorStart = current.corridor.Find(current.points[start].polyRef);
    if (corridorStart == Array<NavPolyRef>::NotFound) {
        corridorStart = 0;
    }

    Array<NavPathPoint> tailPoints = Move(inOut.points);
    Array<NavPolyRef> tailCorridor = Move(inOut.corridor);
    const Span<const NavPathPoint> headPoints =
        current.points.View().Slice(start, current.points.Size() - start - 1);
    Span<const NavPolyRef> headCorridor;
    if (!tailCorridor.IsEmpty() && corridorStart < current.corridor.Size()) {
        headCorridor =
            current.corridor.View().Slice(corridorStart, current.corridor.Size() - corridorStart);
        // 이어지는 다각형 하나는 뺀다.
        if (!headCorridor.IsEmpty() && headCorridor[headCorridor.Size() - 1] == tailCorridor[0]) {
            headCorridor = headCorridor.Slice(0, headCorridor.Size() - 1);
        }
    }

    const bool merged =
        inOut.points.TryReserve(headPoints.Size() + tailPoints.Size()).IsOk() &&
        inOut.points.TryAppend(headPoints).IsOk() &&
        inOut.points.TryAppend(tailPoints.View()).IsOk() &&
        inOut.corridor.TryReserve(headCorridor.Size() + tailCorridor.Size()).IsOk() &&
        inOut.corridor.TryAppend(headCorridor).IsOk() &&
        inOut.corridor.TryAppend(tailCorridor.View()).IsOk();
    if (!merged) {
        Log::Warning(LogGameplay, "AI path merge ran out of memory; the new path is kept as is");
        inOut.points = Move(tailPoints);
        inOut.corridor = Move(tailCorridor);
    }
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

    // UE PostInitializeComponents의 FindComponentByClass<UBlackboardComponent>.
    if (blackboard_.IsNull()) {
        for (const ObjectHandle component : Components()) {
            if (world.With<AiBlackboardBase>(component, [](AiBlackboardBase&) noexcept {})) {
                blackboard_ = component;
                break;
            }
        }
    }

    return Result<void>::Success();
}

void AiController::OnFrameworkEndPlay(EndPlayReason reason) noexcept {
    Controller::OnFrameworkEndPlay(reason);
}

ObjectHandle BrainComponent::AiOwner() const noexcept {
    return HasWorld() ? FindAiController(GetWorld(), GetOwner()) : ObjectHandle{};
}

ObjectHandle FindAiController(World& world, ObjectHandle actor) noexcept {
    if (actor.IsNull()) {
        return {};
    }

    if (world.Resolve<AiController>(actor)) {
        return actor;
    }

    const auto controller =
        world.With<Pawn>(actor, [](Pawn& pawn) noexcept { return pawn.ControllerHandle(); });
    if (!controller || controller.Value().IsNull() ||
        !world.Resolve<AiController>(controller.Value())) {
        return {};
    }

    return controller.Value();
}

} // namespace rocks
