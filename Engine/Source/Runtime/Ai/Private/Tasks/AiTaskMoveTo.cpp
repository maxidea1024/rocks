#include <Ai/AiMoveDefaults.h>
#include <Ai/Tasks/AiTaskMoveTo.h>
#include <Core/Diagnostics/Log.h>
#include <GameplayTasks/GameplayTasksLog.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiResources.h>
#include <Gameplay/Ai/AiTaskPriority.h>
#include <Gameplay/Ai/PathFollowingComponent.generated.h>
#include <Gameplay/Ai/PathFollowingComponent.h>
#include <Gameplay/Controller.generated.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// AI 이동 task다(UE UAITask_MoveTo — Docs/Design/AiRuntime 7.8절).
namespace rocks {

AiTaskMoveTo::AiTaskMoveTo(Allocator& allocator) noexcept
    : AiTask(allocator), requestFailed(allocator), moveFinished(allocator),
      moveTaskFinished(allocator), filter_(allocator) {
    // UE 생성자(AITask_MoveTo.cpp:14).
    SetPausable(true);
    moveRequest_.acceptanceRadius = AiMoveDefaults::AcceptanceRadius;
    moveRequest_.reachTestIncludesAgentRadius = AiMoveDefaults::FinishMoveOnGoalOverlap;
    moveRequest_.allowPartialPath = AiMoveDefaults::AcceptPartialPaths;
    moveRequest_.usePathfinding = true;
    AddRequiredResource(AiResourceMovement);
    AddClaimedResource(AiResourceMovement);
}

AiTaskMoveTo::~AiTaskMoveTo() noexcept = default;

Result<SharedPtr<AiTaskMoveTo>>
AiTaskMoveTo::AiMoveTo(World& world, ObjectHandle controller, const Vec3d& goalLocation,
                       ObjectHandle goalActor, double acceptanceRadius, AiOptionFlag stopOnOverlap,
                       AiOptionFlag acceptPartialPath, bool usePathfinding, bool lockAiLogic,
                       bool useContinuousGoalTracking, AiOptionFlag projectGoalOnNavigation,
                       AiOptionFlag requireNavigableEndLocation) noexcept {
    // UE AIMoveTo(AITask_MoveTo.cpp:32).
    auto made = NewAiTask<AiTaskMoveTo>(world, controller, ObjectHandle{}, AiTaskPriority::High,
                                        rocks::Name());
    if (!made) {
        return made;
    }

    AiMoveRequest request = goalActor.IsNull() ? AiMoveRequest::ToLocation(goalLocation)
                                               : AiMoveRequest::ToActor(goalActor);
    request.acceptanceRadius = acceptanceRadius;
    request.reachTestIncludesAgentRadius =
        PickAiOption(stopOnOverlap, request.reachTestIncludesAgentRadius);
    request.allowPartialPath = PickAiOption(acceptPartialPath, request.allowPartialPath);
    request.usePathfinding = usePathfinding;
    request.projectGoalLocation =
        PickAiOption(projectGoalOnNavigation, request.projectGoalLocation);
    request.requireNavigableEndLocation =
        PickAiOption(requireNavigableEndLocation, request.requireNavigableEndLocation);
    auto settings =
        world.With<rocks::AiController>(controller, [&](rocks::AiController& value) noexcept {
            request.filter = value.DefaultNavigationFilter();
            request.canStrafe = value.AllowsStrafe();
            return made.Value()->SetUp(controller, request);
        });
    if (!settings) {
        return Result<SharedPtr<AiTaskMoveTo>>::Failure(settings.Error());
    }

    made.Value()->SetContinuousGoalTracking(useContinuousGoalTracking);
    if (lockAiLogic) {
        made.Value()->RequestAiLogicLocking();
    }

    return made;
}

Result<void> AiTaskMoveTo::SetUp(ObjectHandle controller, const AiMoveRequest& request) noexcept {
    // UE SetUp(AITask_MoveTo.cpp:74). filter는 빌린 포인터라 사본을 둔다.
    if (request.filter != nullptr && request.filter != &filter_) {
        NavQueryFilter copy(TaskAllocator());
        if (auto copied = copy.TryCopyFrom(*request.filter); !copied) {
            return copied;
        }

        filter_ = Move(copy);
    }

    hasFilter_ = request.filter != nullptr;
    SetOwnerController(controller);
    moveRequest_ = request;
    moveRequest_.filter = hasFilter_ ? &filter_ : nullptr;
    return Result<void>::Success();
}

void AiTaskMoveTo::SetContinuousGoalTracking(bool enable) noexcept {
    // UE SetContinuousGoalTracking(AITask_MoveTo.cpp:80). 다음 Tick 이동은 task Tick이 하고 Tick
    // 목록 등록은 활성화 때 하므로 활성화 뒤에는 바꾸지 않는다(계약 —
    // Docs/Design/AiRuntime 7.13절).
    if (IsActive()) {
        Log::Error(LogGameplayTasks,
                   "AI move task continuous goal tracking can't change while the task is active");
        return;
    }

    continuousTracking_ = enable;
    SetTickingTask(enable);
}

ObjectHandle AiTaskMoveTo::PathFollowing() const noexcept {
    if (OwnerController().IsNull() || !HasWorld()) {
        return ObjectHandle{};
    }

    auto handle = GetWorld().With<rocks::AiController>(
        OwnerController(),
        [](rocks::AiController& value) noexcept { return value.PathFollowingHandle(); });
    return handle ? handle.Value() : ObjectHandle{};
}

PathFollowingStatus AiTaskMoveTo::PathFollowingStatusNow() const noexcept {
    const ObjectHandle pathFollowing = PathFollowing();
    if (pathFollowing.IsNull()) {
        return PathFollowingStatus::Idle;
    }

    auto status = GetWorld().With<PathFollowingComponent>(
        pathFollowing, [](PathFollowingComponent& value) noexcept { return value.Status(); });
    return status ? status.Value() : PathFollowingStatus::Idle;
}

void AiTaskMoveTo::AbortActiveMove() noexcept {
    if (!moveRequestId_.IsValid()) {
        return;
    }

    const ObjectHandle pathFollowing = PathFollowing();
    if (pathFollowing.IsNull() || PathFollowingStatusNow() == PathFollowingStatus::Idle) {
        return;
    }

    ResetObservers();
    const ObjectHandle instigator = OwnerController();
    const AiRequestId id = moveRequestId_;
    auto aborted = GetWorld().With<PathFollowingComponent>(
        pathFollowing, [&](PathFollowingComponent& value) noexcept {
            value.AbortMove(instigator, PathFollowingResultFlags::OwnerFinished, id);
        });
    (void)aborted;
}

void AiTaskMoveTo::FinishMoveTask(PathFollowingResultCode code) noexcept {
    // UE FinishMoveTask(AITask_MoveTo.cpp:85). 알림 중 task를 놓아도 되게 붙잡는다.
    SharedPtr<GameplayTask> keepAlive = SharedFromThis();
    AbortActiveMove();
    moveResult_ = code;
    EndTask();
    const ObjectHandle controller = OwnerController();
    if (code == PathFollowingResultCode::Invalid) {
        requestFailed.Broadcast();
    } else {
        moveFinished.Broadcast(code, controller);
    }

    moveTaskFinished.Broadcast(code, controller);
}

void AiTaskMoveTo::Activate() noexcept {
    // UE Activate(AITask_MoveTo.cpp:115).
    AiTask::Activate();
    if (continuousTracking_) {
        Log::Info(LogGameplayTasks, "Continuous goal tracking requested, moving to: {Goal}",
                  moveRequest_.IsMoveToActorRequest()
                      ? StringView("actor => looping successful moves!")
                      : StringView("location => will NOT loop"));
    }

    moveRequestId_ = AiRequestId::Invalid();
    PerformMove();
}

void AiTaskMoveTo::TickTask(float deltaSeconds) noexcept {
    (void)deltaSeconds;
    if (moveOnNextTick_) {
        moveOnNextTick_ = false;
        PerformMove();
    }
}

void AiTaskMoveTo::PerformMove() noexcept {
    // UE PerformMove(AITask_MoveTo.cpp:140).
    const ObjectHandle pathFollowing = PathFollowing();
    if (pathFollowing.IsNull()) {
        FinishMoveTask(PathFollowingResultCode::Invalid);
        return;
    }

    ResetObservers();
    moveOnNextTick_ = false;
    World& world = GetWorld();
    auto requested = world.With<rocks::AiController>(
        OwnerController(),
        [&](rocks::AiController& value) noexcept { return value.MoveTo(moveRequest_, nullptr); });
    if (!requested) {
        FinishMoveTask(PathFollowingResultCode::Invalid);
        return;
    }

    const PathFollowingRequestResult result = requested.Value();
    switch (result.code) {
    case PathFollowingRequestResultCode::Failed:
        FinishMoveTask(PathFollowingResultCode::Invalid);
        return;
    case PathFollowingRequestResultCode::AlreadyAtGoal:
        moveRequestId_ = result.moveId;
        OnRequestFinished(result.moveId,
                          PathFollowingResult::FromCode(PathFollowingResultCode::Success,
                                                        PathFollowingResultFlags::AlreadyAtGoal));
        return;
    case PathFollowingRequestResultCode::RequestSuccessful:
        break;
    }

    moveRequestId_ = result.moveId;
    const WeakPtr<GameplayTask> weak = WeakFromThis();
    auto subscribed = world.With<PathFollowingComponent>(
        pathFollowing, [&weak](PathFollowingComponent& value) noexcept {
            return value.requestFinished.TryAddLambda(
                [weak](AiRequestId id, const PathFollowingResult& finished) noexcept {
                    SharedPtr<GameplayTask> task = weak.Lock();
                    if (task) {
                        static_cast<AiTaskMoveTo*>(task.Get())->OnRequestFinished(id, finished);
                    }
                });
        });
    if (!subscribed) {
        // 끝 알림을 받지 못하면 task가 영영 끝나지 않는다 — 이동을 끝내고 실패로 끝낸다.
        Log::Error(LogGameplayTasks, "{Task}> could not observe the move request: {Error}",
                   DebugName(), ErrorCodeName(subscribed.Error()));
        FinishMoveTask(PathFollowingResultCode::Invalid);
        return;
    }

    subscribedPathFollowing_ = pathFollowing;
    finishSubscription_ = subscribed.Value();
    if (IsFinished()) {
        Log::Error(LogGameplayTasks, "{Task}> re-Activating Finished task!", DebugName());
    }
}

void AiTaskMoveTo::Pause() noexcept {
    // UE Pause(AITask_MoveTo.cpp:184).
    if (!OwnerController().IsNull() && moveRequestId_.IsValid()) {
        const AiRequestId id = moveRequestId_;
        auto paused = GetWorld().With<rocks::AiController>(
            OwnerController(), [id](rocks::AiController& value) noexcept { value.PauseMove(id); });
        (void)paused;
    }

    moveOnNextTick_ = false;
    AiTask::Pause();
}

void AiTaskMoveTo::Resume() noexcept {
    // UE Resume(AITask_MoveTo.cpp:195).
    AiTask::Resume();
    bool resumeFailed = !moveRequestId_.IsValid();
    if (!resumeFailed && !OwnerController().IsNull()) {
        const AiRequestId id = moveRequestId_;
        auto resumed = GetWorld().With<rocks::AiController>(
            OwnerController(),
            [id](rocks::AiController& value) noexcept { return value.ResumeMove(id); });
        resumeFailed = resumed && !resumed.Value();
    }

    if (resumeFailed) {
        if (moveRequestId_.IsValid()) {
            Log::Info(LogGameplayTasks, "{Task}> Resume move failed, starting new one.",
                      DebugName());
        }

        PerformMove();
    }
}

void AiTaskMoveTo::ResetObservers() noexcept {
    // UE ResetObservers(AITask_MoveTo.cpp:224) — 경로 관찰은 경로 추종이 한다(7.9절 1).
    if (!finishSubscription_.IsValid()) {
        return;
    }

    const DelegateHandle subscription = finishSubscription_;
    finishSubscription_ = DelegateHandle();
    const ObjectHandle pathFollowing = subscribedPathFollowing_;
    subscribedPathFollowing_ = ObjectHandle{};
    if (!HasWorld()) {
        return;
    }

    auto removed = GetWorld().With<PathFollowingComponent>(
        pathFollowing, [subscription](PathFollowingComponent& value) noexcept {
            (void)value.requestFinished.Remove(subscription);
        });
    (void)removed;
}

void AiTaskMoveTo::OnDestroy(bool ownerFinished) noexcept {
    // UE OnDestroy(AITask_MoveTo.cpp:264).
    AiTask::OnDestroy(ownerFinished);
    ResetObservers();
    moveOnNextTick_ = false;
    AbortActiveMove();
}

void AiTaskMoveTo::OnRequestFinished(AiRequestId id, const PathFollowingResult& result) noexcept {
    // UE OnRequestFinished(AITask_MoveTo.cpp:285).
    if (id.IsValid() && moveRequestId_.IsValid() && id.IsEquivalent(moveRequestId_)) {
        if (result.HasFlag(PathFollowingResultFlags::UserAbort) &&
            result.HasFlag(PathFollowingResultFlags::NewRequest) &&
            !result.HasFlag(PathFollowingResultFlags::ForcedScript)) {
            Log::Info(LogGameplayTasks,
                      "{Task}> ignoring OnRequestFinished, move was aborted by new request",
                      DebugName());
            return;
        }

        // FinishMoveTask가 경로 추종 상태를 바꾸지 않게 id를 비운다.
        moveRequestId_ = AiRequestId::Invalid();
        if (continuousTracking_ && moveRequest_.IsMoveToActorRequest() && result.IsSuccess()) {
            Log::Info(LogGameplayTasks,
                      "{Task}> received OnRequestFinished and goal tracking is active! Moving "
                      "again in next tick",
                      DebugName());
            moveOnNextTick_ = true;
            return;
        }

        FinishMoveTask(result.code);
        return;
    }

    if (IsActive()) {
        Log::Warning(LogGameplayTasks,
                     "{Task}> received OnRequestFinished with not matching RequestID!",
                     DebugName());
    }
}

} // namespace rocks
