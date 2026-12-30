#include "GameplayStateTreeLog.h"

#include <Ai/AiSettings.h>
#include <Ai/AiTypes.h>
#include <Ai/Tasks/AiTask.h>
#include <Ai/Tasks/AiTaskMoveTo.h>
#include <GameplayStateTree/StateTreeWorldAccess.h>
#include <GameplayStateTree/Tasks/StateTreeMoveToTask.h>
#include <GameplayStateTree/Tasks/StateTreeMoveToTaskInstanceData.generated.h>
#include <GameplayTasks/IGameplayTaskOwner.generated.h>
#include <GameplayTasks/IGameplayTaskOwner.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiMoveRequest.h>
#include <Gameplay/Ai/AiTaskPriority.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <StateTree/StateTreeBuildContext.h>
#include <StateTree/StateTreeTemplate.h>
#include <World/World.h>

// 이동 task다(UE StateTreeMoveToTask.cpp — Docs/Design/StateTree 12.8절).
namespace rocks {

namespace {

using MoveData = StateTreeMoveToTaskInstanceData;

StateTreeRunStatus FinishedStatus(const AiTaskMoveTo& move) noexcept {
    return move.WasMoveSuccessful() ? StateTreeRunStatus::Succeeded : StateTreeRunStatus::Failed;
}

class MoveToRuntimeTask final : public StateTreeRuntimeTask {
public:
    // tracksDestination이면 Tick마다 destination이 바뀌었는지 본다.
    explicit MoveToRuntimeTask(bool tracksDestination) noexcept {
        shouldCallTick_ = tracksDestination;
        shouldCopyBoundPropertiesOnTick_ = tracksDestination;
        shouldCopyBoundPropertiesOnExitState_ = false;
    }

    StateTreeRunStatus EnterState(StateTreeExecutionContext& context,
                                  const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<MoveData>(*this);
        if (data.aiController.Handle().IsNull()) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) node ({Node}) can't move without an AI controller",
                       context.CurrentTemplate()->AssetName(), NodeName());
            return StateTreeRunStatus::Failed;
        }

        AiMoveRequest request;
        return MakeRequest(context, data, request) ? Start(context, data, request)
                                                   : StateTreeRunStatus::Failed;
    }

    StateTreeRunStatus Tick(StateTreeExecutionContext& context, float) const noexcept override {
        auto& data = *context.InstanceDataAs<MoveData>(*this);
        if (!data.move) {
            return StateTreeRunStatus::Failed;
        }

        if (data.move->IsFinished()) {
            return FinishedStatus(*data.move);
        }

        // 더 급한 task에 밀려 멈춘 동안은 두었다가, 다시 돌 때 견준다.
        if (!data.move->IsActive() || !HasDestinationMoved(data)) {
            return StateTreeRunStatus::Running;
        }

        Log::Info(LogGameplayStateTree,
                  "State Tree ({Asset}) node ({Node}) destination has moved; moving again",
                  context.CurrentTemplate()->AssetName(), NodeName());
        AiMoveRequest request;
        if (!MakeRequest(context, data, request) || !SetUp(context, *data.move, data, request)) {
            return StateTreeRunStatus::Failed;
        }

        // 바로 끝날 수 있으므로 붙잡는다.
        const SharedPtr<AiTaskMoveTo> move = data.move;
        move->ConditionalPerformMove();
        return move->IsFinished() ? FinishedStatus(*move) : StateTreeRunStatus::Running;
    }

    void ExitState(StateTreeExecutionContext& context,
                   const StateTreeTransitionResult&) const noexcept override {
        auto& data = *context.InstanceDataAs<MoveData>(*this);
        const SharedPtr<AiTaskMoveTo> move = Move(data.move);
        data.move.Reset();
        if (move && !move->IsFinished()) {
            move->ExternalCancel();
        }
    }

private:
    static bool HasDestinationMoved(const MoveData& data) noexcept {
        const Optional<Vec3d>& goal = data.move->MoveRequest().goalLocation;
        if (!data.trackMovingGoal || !data.targetActor.Handle().IsNull() || !goal.HasValue()) {
            return false;
        }

        const double tolerance = data.destinationMoveTolerance;
        return DistanceSquared(goal.Value(), data.destination) > tolerance * tolerance;
    }

    // 매개변수로 이동 요청을 만든다. 거짓이면 갈 곳이 없다(Error 뒤).
    bool MakeRequest(StateTreeExecutionContext& context, const MoveData& data,
                     AiMoveRequest& request) const noexcept {
        request.allowPartialPath = data.allowPartialPath;
        request.acceptanceRadius = data.acceptableRadius;
        request.canStrafe = data.allowStrafe;
        request.reachTestIncludesAgentRadius = data.reachTestIncludesAgentRadius;
        request.reachTestIncludesGoalRadius = data.reachTestIncludesGoalRadius;
        request.requireNavigableEndLocation = data.requireNavigableEndLocation;
        request.projectGoalLocation = data.projectGoalLocation;
        const ObjectHandle target = data.targetActor.Handle();
        if (target.IsNull()) {
            request.goalLocation = data.destination;
        } else {
            const StateTreeWorldAccess& access = StateTreeWorldAccess::Of(context);
            if (access.Inspect(target) != StateTreeObjectState::Alive) {
                Log::Error(LogGameplayStateTree,
                           "State Tree ({Asset}) node ({Node}) can't move to an actor that is gone",
                           context.CurrentTemplate()->AssetName(), NodeName());
                return false;
            }

            if (data.trackMovingGoal) {
                request.goalActor = target;
            } else {
                request.goalLocation = access.ActorLocation(target);
            }
        }

        if (request.goalLocation.HasValue() && !IsValidAiLocation(request.goalLocation.Value())) {
            Log::Error(LogGameplayStateTree,
                       "State Tree ({Asset}) node ({Node}) has no valid destination",
                       context.CurrentTemplate()->AssetName(), NodeName());
            return false;
        }

        return true;
    }

    // filter를 정해 move에 요청을 둔다. AI Controller의 기본 filter는 빌린 동안만 살아 있고,
    // SetUp이 사본을 둔다.
    bool SetUp(StateTreeExecutionContext& context, AiTaskMoveTo& move, const MoveData& data,
               AiMoveRequest& request) const noexcept {
        const ObjectHandle controller = data.aiController.Handle();
        const Result<void> made = StateTreeWorldAccess::Of(context).GetWorld().With<AiController>(
            controller, [&](AiController& value) noexcept {
                request.filter =
                    data.overrideFilter ? &data.filter : value.DefaultNavigationFilter();
                return move.SetUp(controller, request);
            });
        if (!made) {
            ReportFailure(context, made.Error());
        }

        return made.IsOk();
    }

    StateTreeRunStatus Start(StateTreeExecutionContext& context, MoveData& data,
                             AiMoveRequest& request) const noexcept {
        World& world = StateTreeWorldAccess::Of(context).GetWorld();
        const ObjectHandle controller = data.aiController.Handle();
        // UE처럼 AI Controller의 컴포넌트 가운데 task owner가 되는 것을 먼저 쓴다. 비면 AI
        // Controller가 owner다.
        const ObjectHandle owner = world.FindComponent(controller, TypeIdOf<IGameplayTaskOwner>());
        auto made =
            AiTask::NewAiTask<AiTaskMoveTo>(world, controller, owner, AiTaskPriority::High, Name());
        if (!made) {
            ReportFailure(context, made.Error());
            return StateTreeRunStatus::Failed;
        }

        const SharedPtr<AiTaskMoveTo> move = Move(made.Value());
        if (!SetUp(context, *move, data, request)) {
            move->EndTask();
            return StateTreeRunStatus::Failed;
        }

        move->ReadyForActivation();
        if (move->IsFinished()) {
            return FinishedStatus(*move);
        }

        // 여기서부터의 끝은 노드 콜백 밖에서 온다.
        auto bound = move->moveTaskFinished.TryAddLambda(
            [weak = context.MakeWeakExecutionContext()](PathFollowingResultCode result,
                                                        ObjectHandle) noexcept {
                static_cast<void>(weak.FinishTask(result == PathFollowingResultCode::Success
                                                      ? StateTreeFinishTaskType::Succeeded
                                                      : StateTreeFinishTaskType::Failed));
            });
        if (!bound) {
            ReportFailure(context, bound.Error());
            move->ExternalCancel();
            return StateTreeRunStatus::Failed;
        }

        data.move = move;
        return StateTreeRunStatus::Running;
    }

    void ReportFailure(const StateTreeExecutionContext& context, ErrorCode error) const noexcept {
        Log::Error(LogGameplayStateTree,
                   "State Tree ({Asset}) node ({Node}) could not start its move: {Error}",
                   context.CurrentTemplate()->AssetName(), NodeName(), ErrorCodeName(error));
    }
};

// 실행 중 destination이 바뀔 수 있는지다(UE Compile의 bSavedShouldCallTick). 아니면 Tick이 필요
// 없다.
Result<bool> TracksDestination(StateTreeBuildContext& context, const MoveData& defaults) noexcept {
    Result<bool> destination = context.HasBinding("destination");
    if (!destination || !destination.Value()) {
        return destination;
    }

    Result<bool> target = context.HasBinding("targetActor");
    if (!target) {
        return target;
    }

    Result<bool> tracking = context.HasBinding("trackMovingGoal");
    if (!tracking) {
        return tracking;
    }

    const bool hasTarget = target.Value() || !defaults.targetActor.Handle().IsNull();
    return Result<bool>::Success(!hasTarget && (defaults.trackMovingGoal || tracking.Value()));
}

} // namespace

Result<UniquePtr<StateTreeRuntimeNode>>
StateTreeMoveToTask::CreateRuntimeNode(StateTreeBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<StateTreeRuntimeNode>>;
    if (auto needed = StateTreeWorldAccess::Require(context); !needed) {
        return Created::Failure(needed.Error());
    }

    const Result<bool> tracks = TracksDestination(context, instance);
    if (!tracks) {
        return Created::Failure(tracks.Error());
    }

    return context.MakeNode<MoveToRuntimeTask>(tracks.Value());
}

StateTreeInstanceDefaults StateTreeMoveToTask::InstanceDefaults() const noexcept {
    return StateTreeInstanceDefaults::Of(instance);
}

void StateTreeMoveToTask::ApplyAiSettings(const AiSettings& settings) noexcept {
    instance.acceptableRadius = static_cast<float>(settings.acceptanceRadius);
    instance.allowStrafe = settings.allowStrafing;
    instance.allowPartialPath = settings.acceptPartialPaths;
    instance.reachTestIncludesAgentRadius = settings.finishMoveOnGoalOverlap;
    instance.reachTestIncludesGoalRadius = settings.finishMoveOnGoalOverlap;
}

} // namespace rocks
