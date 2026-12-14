#include "../../AiLog.h"
#include "../../Blackboard/BlackboardKeyRules.h"
#include "../Values/ValueOrBlackboardKeyRules.h"
#include "BtRuntimeMoveTo.h"

#include <Ai/AiSettings.h>
#include <Ai/AiTypes.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMoveDirectlyToward.h>
#include <Ai/BehaviorTree/Tasks/BtTaskMoveTo.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Tasks/AiTaskMoveTo.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Ai/AiController.h>
#include <Gameplay/Ai/AiMoveRequest.h>
#include <Gameplay/Controller.generated.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 이동 task다(UE UBTTask_MoveTo·_MoveDirectlyToward — Docs/Design/AiRuntime 8.12절).
namespace rocks {

namespace {

// 설명의 key 자리 기본 글자다(UE KeyDesc("invalid")).
constexpr StringView BtMoveToInvalidKeyText = "invalid";

// 요청이 목표를 가졌는지다(UE FAIMoveRequest::IsValid — Actor 또는 유효한 위치).
bool IsValidMoveRequest(const AiMoveRequest& request) noexcept {
    if (!request.goalActor.IsNull()) {
        return true;
    }

    return request.goalLocation.HasValue() && IsValidAiLocation(request.goalLocation.Value());
}

// 에셋 값 또는 key를 복사해 푼다.
template <class ValueOrKey>
ValueOrKey ResolvedMoveValue(BtBuildContext& context, const ValueOrKey& source,
                             StringView property) noexcept {
    ValueOrKey copy = source;
    (void)copy.ResolveKey(context, property);
    return copy;
}

} // namespace

// --- BtTaskMoveTo·BtTaskMoveDirectlyToward ---

BtTaskMoveTo::BtTaskMoveTo(Allocator& allocator) noexcept
    : BtTaskBlackboardBase(allocator), filter(allocator) {
    // UE 생성자(BTTask_MoveTo.cpp) — config 값은 AiMoveDefaults 상수다(AID41).
    (void)nodeName.TryAssign("Move To");
    acceptableRadius.defaultValue = static_cast<float>(AiMoveDefaults::AcceptanceRadius);
    observedBlackboardValueTolerance.defaultValue = static_cast<float>(
        AiMoveDefaults::AcceptanceRadius * AiMoveDefaults::ObservedValueToleranceScale);
    reachTestIncludesAgentRadius.defaultValue = AiMoveDefaults::FinishMoveOnGoalOverlap;
    reachTestIncludesGoalRadius.defaultValue = AiMoveDefaults::FinishMoveOnGoalOverlap;
    allowStrafe.defaultValue = AiMoveDefaults::AllowStrafing;
    allowPartialPath.defaultValue = AiMoveDefaults::AcceptPartialPaths;
    trackMovingGoal.defaultValue = true;
    requireNavigableEndLocation.defaultValue = true;
    projectGoalLocation.defaultValue = true;
    startFromPreviousPath.defaultValue = false;
    (void)blackboardKey.AddObjectFilter(TypeIdOf<Actor>());
    (void)blackboardKey.AddVectorFilter();
}

void BtTaskMoveTo::ApplyAiSettings(const AiSettings& settings) noexcept {
    acceptableRadius.defaultValue = static_cast<float>(settings.acceptanceRadius);
    observedBlackboardValueTolerance.defaultValue =
        static_cast<float>(settings.acceptanceRadius * AiMoveDefaults::ObservedValueToleranceScale);
    reachTestIncludesAgentRadius.defaultValue = settings.finishMoveOnGoalOverlap;
    reachTestIncludesGoalRadius.defaultValue = settings.finishMoveOnGoalOverlap;
    allowStrafe.defaultValue = settings.allowStrafing;
    allowPartialPath.defaultValue = settings.acceptPartialPaths;
}

Result<UniquePtr<BtRuntimeNode>>
BtTaskMoveTo::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    auto selected = context.ResolveKeySelector(blackboardKey, resolved);
    if (!selected) {
        return Created::Failure(selected.Error());
    }

    BtMoveToValues values;
    values.acceptableRadius = ResolvedMoveValue(context, acceptableRadius, "acceptableRadius");
    values.observedBlackboardValueTolerance = ResolvedMoveValue(
        context, observedBlackboardValueTolerance, "observedBlackboardValueTolerance");
    values.allowStrafe = ResolvedMoveValue(context, allowStrafe, "allowStrafe");
    values.allowPartialPath = ResolvedMoveValue(context, allowPartialPath, "allowPartialPath");
    values.trackMovingGoal = ResolvedMoveValue(context, trackMovingGoal, "trackMovingGoal");
    values.requireNavigableEndLocation =
        ResolvedMoveValue(context, requireNavigableEndLocation, "requireNavigableEndLocation");
    values.projectGoalLocation =
        ResolvedMoveValue(context, projectGoalLocation, "projectGoalLocation");
    values.reachTestIncludesAgentRadius =
        ResolvedMoveValue(context, reachTestIncludesAgentRadius, "reachTestIncludesAgentRadius");
    values.reachTestIncludesGoalRadius =
        ResolvedMoveValue(context, reachTestIncludesGoalRadius, "reachTestIncludesGoalRadius");
    values.startFromPreviousPath =
        ResolvedMoveValue(context, startFromPreviousPath, "startFromPreviousPath");
    values.key = resolved.SelectedKeyId();
    values.keyKind = resolved.SelectedKeyKind();
    values.overrideFilter = overrideFilter;
    values.observeBlackboardValue = observeBlackboardValue;
    values.usePathfinding = usePathfinding_;

    NavQueryFilter copy(context.NodeAllocator());
    if (overrideFilter) {
        if (auto copied = copy.TryCopyFrom(filter); !copied) {
            return Created::Failure(copied.Error());
        }
    }

    // UE GetStaticDescription: key가 Object·Vector일 때만 key 이름, 아니면 invalid.
    const bool usable = resolved.SelectedKeyId() != InvalidBlackboardKey &&
                        (values.keyKind == BlackboardKeyKind::Object ||
                         values.keyKind == BlackboardKeyKind::Vector);
    String keyName(context.NodeAllocator());
    auto named = usable ? blackboard::AppendNameText(context.Assets().Names(),
                                                     resolved.selectedKeyName, keyName)
                        : keyName.TryAppend(BtMoveToInvalidKeyText);
    if (!named) {
        return Created::Failure(named.Error());
    }

    String description(context.NodeAllocator());
    if (auto described = description.TryAppend(keyName.View()); !described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeMoveTo>(values, Move(copy), Move(keyName), Move(description));
}

BtTaskMoveDirectlyToward::BtTaskMoveDirectlyToward(Allocator& allocator) noexcept
    : BtTaskMoveTo(allocator) {
    (void)nodeName.TryAssign("MoveDirectlyToward");
    usePathfinding_ = false;
}

// --- BtRuntimeMoveTo ---

BtRuntimeMoveTo::BtRuntimeMoveTo(const BtMoveToValues& values, NavQueryFilter filter,
                                 String keyName, String description) noexcept
    : values_(values), filter_(Move(filter)), keyName_(Move(keyName)),
      description_(Move(description)) {
    notifyTaskFinished_ = true;
}

void BtRuntimeMoveTo::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                       BtMemoryInit reason) const noexcept {
    (void)owner;
    BtMoveToMemory& state = BtNodeMemory<BtMoveToMemory>::Initialize(memory, reason);
    if (reason == BtMemoryInit::Initialize) {
        state.previousGoalLocation = AiInvalidLocation;
    }
}

BtNodeResult BtRuntimeMoveTo::ExecuteTask(BehaviorTreeComponent& owner,
                                          uint8* memory) const noexcept {
    // UE ExecuteTask.
    BtMoveToMemory& state = BtNodeMemory<BtMoveToMemory>::Get(memory);
    state.previousGoalLocation = AiInvalidLocation;
    if (owner.AiOwner().IsNull()) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) task ({Node}) failed since AI controller is missing",
                   OwnerTemplate().AssetName(), NodeName());
        return BtNodeResult::Failed;
    }

    const BtNodeResult result = PerformMoveTask(owner, memory);
    if (result != BtNodeResult::InProgress || !values_.observeBlackboardValue) {
        return result;
    }

    auto observed = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        if (state.observer != 0) {
            Log::Warning(LogBehaviorTree,
                         "Behavior tree ({Asset}) task ({Node}) old blackboard observer is still "
                         "registered; removing it",
                         OwnerTemplate().AssetName(), NodeName());
            blackboard.UnregisterObserver(values_.key, state.observer);
            state.observer = 0;
        }

        auto registered = blackboard.RegisterObserver(
            values_.key, this,
            BlackboardObserver::CreateRaw(this, &BtRuntimeMoveTo::HandleBlackboardChange));
        if (!registered) {
            Log::Error(LogBehaviorTree,
                       "Behavior tree ({Asset}) task ({Node}) could not observe blackboard key "
                       "({Key}): {Error}",
                       OwnerTemplate().AssetName(), NodeName(), keyName_.View(),
                       ErrorCodeName(registered.Error()));
            return;
        }

        state.observer = registered.Value();
    });
    if (!observed) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) task ({Node}) could not observe blackboard key "
                   "({Key}): {Error}",
                   OwnerTemplate().AssetName(), NodeName(), keyName_.View(),
                   ErrorCodeName(observed.Error()));
    }

    return result;
}

BtNodeResult BtRuntimeMoveTo::PerformMoveTask(BehaviorTreeComponent& owner,
                                              uint8* memory) const noexcept {
    // UE PerformMoveTask.
    BtMoveToMemory& state = BtNodeMemory<BtMoveToMemory>::Get(memory);
    const ObjectHandle controller = owner.AiOwner();
    if (controller.IsNull() || !owner.HasWorld()) {
        return BtNodeResult::Failed;
    }

    World& world = owner.GetWorld();
    AiMoveRequest request;
    auto read = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        request.allowPartialPath = values_.allowPartialPath.GetValue(&blackboard);
        request.acceptanceRadius = values_.acceptableRadius.GetValue(&blackboard);
        request.canStrafe = values_.allowStrafe.GetValue(&blackboard);
        request.reachTestIncludesAgentRadius =
            values_.reachTestIncludesAgentRadius.GetValue(&blackboard);
        request.reachTestIncludesGoalRadius =
            values_.reachTestIncludesGoalRadius.GetValue(&blackboard);
        request.requireNavigableEndLocation =
            values_.requireNavigableEndLocation.GetValue(&blackboard);
        request.projectGoalLocation = values_.projectGoalLocation.GetValue(&blackboard);
        request.usePathfinding = values_.usePathfinding;
        request.startFromPreviousPath = values_.startFromPreviousPath.GetValue(&blackboard);
        if (values_.keyKind == BlackboardKeyKind::Object) {
            const ObjectHandle target = blackboard.GetValueAsObject(values_.key);
            auto location = world.With<Actor>(
                target, [](Actor& actor) noexcept { return actor.ActorLocation(); });
            if (location) {
                if (values_.trackMovingGoal.GetValue(&blackboard)) {
                    request.goalActor = target;
                } else {
                    request.goalLocation = location.Value();
                }
            } else {
                Log::Warning(LogBehaviorTree,
                             "Behavior tree ({Asset}) task ({Node}) tried to go to actor while "
                             "blackboard key ({Key}) was empty",
                             OwnerTemplate().AssetName(), NodeName(), keyName_.View());
            }
        } else if (values_.keyKind == BlackboardKeyKind::Vector) {
            const Vec3d target = blackboard.GetValueAsVector(values_.key);
            request.goalLocation = target;
            state.previousGoalLocation = target;
        }
    });
    if (!read || !IsValidMoveRequest(request)) {
        return BtNodeResult::Failed;
    }

    SharedPtr<GameplayTask> existing = owner.FindGameplayTask(state.task);
    SharedPtr<AiTaskMoveTo> task;
    if (existing && !existing->IsFinished()) {
        // 표의 task는 이 노드가 만든 AiTaskMoveTo다(8.10절).
        task = SharedPtr<AiTaskMoveTo>(existing, static_cast<AiTaskMoveTo*>(existing.Get()));
    }

    const bool reuse = static_cast<bool>(task);
    if (!reuse) {
        auto made = NewBtAiTask<AiTaskMoveTo>(owner, memory);
        if (!made) {
            return BtNodeResult::Failed;
        }

        task = Move(made.Value());
    }

    // filter: 노드 filter, 아니면 controller 기본(UE FilterClass None — AID42). controller 기본
    // filter는 빌린 동안만 살아 있어 그 안에서 SetUp이 사본을 둔다.
    state.observerCanFinishTask = false;
    Result<void> setUp = Result<void>::Success();
    if (values_.overrideFilter) {
        request.filter = &filter_;
        setUp = task->SetUp(controller, request);
    } else {
        setUp =
            world.With<rocks::AiController>(controller, [&](rocks::AiController& value) noexcept {
                request.filter = value.DefaultNavigationFilter();
                return task->SetUp(controller, request);
            });
    }

    if (!setUp) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) task ({Node}) could not set up its move: {Error}",
                   OwnerTemplate().AssetName(), NodeName(), ErrorCodeName(setUp.Error()));
        if (!reuse) {
            task->EndTask();
        }

        return BtNodeResult::Failed;
    }

    if (reuse) {
        // UE: Active면 다시 움직이고, 아니면(멈춤) task 장치가 Resume에서 움직인다.
        if (task->IsActive()) {
            task->ConditionalPerformMove();
        }
    } else {
        state.task = task->Id();
        task->ReadyForActivation();
    }

    state.observerCanFinishTask = true;
    if (!task->IsFinished()) {
        return BtNodeResult::InProgress;
    }

    return task->WasMoveSuccessful() ? BtNodeResult::Succeeded : BtNodeResult::Failed;
}

BlackboardNotificationResult
BtRuntimeMoveTo::HandleBlackboardChange(const BlackboardComponent& blackboard,
                                        BlackboardKey changed) const noexcept {
    // UE OnBlackboardValueChange.
    (void)changed;
    const ObjectHandle brain = blackboard.Brain();
    if (brain.IsNull() || !blackboard.HasWorld()) {
        return BlackboardNotificationResult::RemoveObserver;
    }

    auto handled = blackboard.GetWorld().With<BehaviorTreeComponent>(
        brain, [&](BehaviorTreeComponent& owner) noexcept {
            const int32 instance = owner.FindInstanceContainingNode(*this);
            uint8* memory = owner.NodeMemory(*this, instance);
            if (memory == nullptr) {
                return BlackboardNotificationResult::RemoveObserver;
            }

            BtMoveToMemory& state = BtNodeMemory<BtMoveToMemory>::Get(memory);
            if (owner.TaskStatus(*this) != BtTaskStatus::Active) {
                Log::Error(LogBehaviorTree,
                           "Behavior tree ({Asset}) task ({Node}) is observing blackboard while "
                           "no longer active",
                           OwnerTemplate().AssetName(), NodeName());
                state.observer = 0;
                return BlackboardNotificationResult::RemoveObserver;
            }

            if (owner.AiOwner().IsNull()) {
                return BlackboardNotificationResult::ContinueObserving;
            }

            // 새 위치가 앞 목표와 거의 같으면 그대로 간다.
            bool update = true;
            if (values_.keyKind == BlackboardKeyKind::Vector) {
                const Vec3d target = blackboard.GetValueAsVector(values_.key);
                const double tolerance =
                    values_.observedBlackboardValueTolerance.GetValue(&blackboard);
                update =
                    DistanceSquared(target, state.previousGoalLocation) > tolerance * tolerance;
            }

            if (update) {
                Log::Info(LogBehaviorTree,
                          "Behavior tree ({Asset}) task ({Node}) blackboard value for goal has "
                          "changed; moving again",
                          OwnerTemplate().AssetName(), NodeName());
                const BtNodeResult result = PerformMoveTask(owner, memory);
                if (result != BtNodeResult::InProgress) {
                    FinishLatentTask(owner, result);
                }
            }

            return BlackboardNotificationResult::ContinueObserving;
        });
    return handled ? handled.Value() : BlackboardNotificationResult::RemoveObserver;
}

void BtRuntimeMoveTo::StopObserving(BehaviorTreeComponent& owner,
                                    BtMoveToMemory& state) const noexcept {
    if (state.observer == 0) {
        return;
    }

    const BlackboardObserverHandle handle = state.observer;
    state.observer = 0;
    (void)owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        blackboard.UnregisterObserver(values_.key, handle);
    });
}

BtNodeResult BtRuntimeMoveTo::AbortTask(BehaviorTreeComponent& owner,
                                        uint8* memory) const noexcept {
    // UE AbortTask(task 갈래).
    BtMoveToMemory& state = BtNodeMemory<BtMoveToMemory>::Get(memory);
    state.observerCanFinishTask = false;
    if (const SharedPtr<GameplayTask> task = owner.FindGameplayTask(state.task); task) {
        task->ExternalCancel();
    }

    return BtNodeResult::Aborted;
}

void BtRuntimeMoveTo::OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                                     BtNodeResult result) const noexcept {
    (void)result;
    BtMoveToMemory& state = BtNodeMemory<BtMoveToMemory>::Get(memory);
    state.task = InvalidGameplayTaskId;
    StopObserving(owner, state);
}

void BtRuntimeMoveTo::OnGameplayTaskDeactivated(BehaviorTreeComponent& owner, uint8* memory,
                                                GameplayTask& task) const noexcept {
    // UE OnGameplayTaskDeactivated. 표의 task는 이 노드가 만든 AiTaskMoveTo다(8.10절).
    const BtMoveToMemory& state = BtNodeMemory<BtMoveToMemory>::Get(memory);
    if (task.IsPaused() || !state.observerCanFinishTask || task.Id() != state.task) {
        return;
    }

    const bool success = static_cast<const AiTaskMoveTo&>(task).WasMoveSuccessful();
    FinishLatentTask(owner, success ? BtNodeResult::Succeeded : BtNodeResult::Failed);
}

Result<void> BtRuntimeMoveTo::StaticDescription(String& out) const noexcept {
    auto base = BtRuntimeNode::StaticDescription(out);
    if (!base) {
        return base;
    }

    auto separated = out.TryAppend(": ");
    if (!separated) {
        return separated;
    }

    return out.TryAppend(description_.View());
}

Result<void> BtRuntimeMoveTo::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                    const uint8* memory,
                                                    String& out) const noexcept {
    // UE "move target: {값}{ (task)}".
    const BtMoveToMemory& state = BtNodeMemory<BtMoveToMemory>::Get(memory);
    Result<void> described = Result<void>::Success();
    auto read = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        described = out.TryAppend("move target: ");
        if (described) {
            described =
                blackboard.DescribeKeyValue(values_.key, BlackboardDescription::OnlyValue, out);
        }

        if (described && state.task != InvalidGameplayTaskId) {
            described = out.TryAppend("(task)");
        }
    });
    (void)read;
    return described;
}

} // namespace rocks
