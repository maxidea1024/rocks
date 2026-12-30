#include "../AiLog.h"
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BtTaskNode.generated.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeGameplayTaskBase.h>
#include <Ai/BehaviorTree/Tasks/BtTaskGameplayTaskBase.generated.h>
#include <Ai/BehaviorTree/Tasks/BtTaskGameplayTaskBase.h>
#include <Ai/Tasks/AiTask.h>
#include <Core/Diagnostics/Log.h>
#include <GameplayTasks/GameplayTask.h>

// AI task를 돌리는 task 기반이다(UE UBTTask_GameplayTaskBase — Docs/Design/AiRuntime 8.12절).
namespace rocks {

BtTaskGameplayTaskBase::BtTaskGameplayTaskBase(Allocator& allocator) noexcept
    : BtTaskNode(allocator) {
    (void)nodeName.TryAssign("GameplayTask Base");
    waitForGameplayTask.defaultValue = true;
}

BtRuntimeGameplayTaskBase::BtRuntimeGameplayTaskBase(
    const ValueOrBlackboardKeyBool& waitForGameplayTask) noexcept
    : waitForGameplayTask_(waitForGameplayTask) {
    notifyTaskFinished_ = true;
}

void BtRuntimeGameplayTaskBase::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                                 BtMemoryInit reason) const noexcept {
    (void)owner;
    BtNodeMemory<BtGameplayTaskMemory>::Initialize(memory, reason);
}

BtNodeResult BtRuntimeGameplayTaskBase::StartGameplayTask(BehaviorTreeComponent& owner,
                                                          uint8* memory,
                                                          AiTask& task) const noexcept {
    // UE StartGameplayTask.
    BtGameplayTaskMemory& state = BtNodeMemory<BtGameplayTaskMemory>::Get(memory);
    state.observerCanFinishTask = false;
    state.task = task.Id();
    const bool wait = waitForGameplayTask_.GetValue(owner);
    Log::Info(LogBehaviorTree, "{Node} is ready to execute gameplay task: {Task}, finish {How}",
              NodeName(), task.DebugName(),
              wait ? StringView("with gameplay task") : StringView("instantly"));
    task.ReadyForActivation();
    // 시작하는 동안 트리를 멈췄으면 memory가 없다. 그때 기다리던 task는 이미 끝났다.
    if (task.IsFinished()) {
        return DetermineGameplayTaskResult(task);
    }

    if (wait) {
        state.observerCanFinishTask = true;
    }

    return BtNodeResult::InProgress;
}

BtNodeResult
BtRuntimeGameplayTaskBase::DetermineGameplayTaskResult(const AiTask& task) const noexcept {
    (void)task;
    return BtNodeResult::Succeeded;
}

BtNodeResult BtRuntimeGameplayTaskBase::AbortTask(BehaviorTreeComponent& owner,
                                                  uint8* memory) const noexcept {
    // UE AbortTask: 기다리면 취소, 아니면 owner가 더 보지 않는다고만 알린다.
    BtGameplayTaskMemory& state = BtNodeMemory<BtGameplayTaskMemory>::Get(memory);
    state.observerCanFinishTask = false;
    const SharedPtr<GameplayTask> task = owner.FindGameplayTask(state.task);
    if (task && !task->IsFinished()) {
        if (waitForGameplayTask_.GetValue(owner)) {
            task->ExternalCancel();
        } else {
            task->MarkOwnerFinished();
        }
    }

    return BtNodeResult::Aborted;
}

void BtRuntimeGameplayTaskBase::OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                                               BtNodeResult result) const noexcept {
    (void)owner;
    (void)result;
    BtNodeMemory<BtGameplayTaskMemory>::Get(memory).task = InvalidGameplayTaskId;
}

void BtRuntimeGameplayTaskBase::OnGameplayTaskDeactivated(BehaviorTreeComponent& owner,
                                                          uint8* memory,
                                                          GameplayTask& task) const noexcept {
    // UE OnGameplayTaskDeactivated. 표의 task는 NewBtAiTask가 만든 AiTask다(8.10절).
    const BtGameplayTaskMemory& state = BtNodeMemory<BtGameplayTaskMemory>::Get(memory);
    if (task.IsPaused() || !state.observerCanFinishTask || task.Id() != state.task) {
        return;
    }

    FinishLatentTask(owner, DetermineGameplayTaskResult(static_cast<const AiTask&>(task)));
}

} // namespace rocks
