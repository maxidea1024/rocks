#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>

// task 실행 도우미다(UE UBTTaskNode — Docs/Design/AiRuntime 4.6절).
namespace rocks {

BtNodeResult BtRuntimeTask::WrappedExecuteTask(BehaviorTreeComponent& owner,
                                               uint8* memory) const noexcept {
    const BtNodeResult result = ExecuteTask(owner, memory);

    // WrappedTickTask는 모은 시간 + 이번 delta를 쓰므로 앞서 모은 시간을 새 task에 넘기지 않게
    // 보정한다(UE).
    if (tickIntervals_) {
        const float accumulated = owner.AccumulatedTickDeltaTime();
        BtTickIntervalMemory& tick =
            BtNodeMemory<BtTickIntervalMemory>::Get(SpecialMemoryFrom(memory));
        tick.nextTickRemainingTime += accumulated;
        tick.accumulatedDeltaTime = -accumulated;
    }

    return result;
}

bool BtRuntimeTask::WrappedTickTask(BehaviorTreeComponent& owner, uint8* memory, float deltaSeconds,
                                    float& nextNeeded) const noexcept {
    if (!notifyTick_) {
        return false;
    }

    if (!tickIntervals_) {
        TickTask(owner, memory, deltaSeconds);
        nextNeeded = 0.0f;
        return true;
    }

    BtTickIntervalMemory& tick = BtNodeMemory<BtTickIntervalMemory>::Get(SpecialMemoryFrom(memory));
    tick.nextTickRemainingTime -= deltaSeconds;
    tick.accumulatedDeltaTime += deltaSeconds;

    const bool ticks = tick.nextTickRemainingTime <= 0.0f;
    if (ticks) {
        const float useDeltaTime = tick.accumulatedDeltaTime;
        tick.accumulatedDeltaTime = 0.0f;
        tick.nextTickRemainingTime = 0.0f;
        TickTask(owner, memory, useDeltaTime);
    }

    if (tick.nextTickRemainingTime < nextNeeded) {
        nextNeeded = tick.nextTickRemainingTime;
    }

    return ticks;
}

void BtRuntimeTask::WrappedOnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                                          BtNodeResult result) const noexcept {
    if (notifyTaskFinished_) {
        OnTaskFinished(owner, memory, result);
    }
}

void BtRuntimeTask::FinishLatentTask(BehaviorTreeComponent& owner,
                                     BtNodeResult result) const noexcept {
    owner.OnTaskFinished(*this, result);
}

void BtRuntimeTask::FinishLatentAbort(BehaviorTreeComponent& owner) const noexcept {
    owner.OnTaskFinished(*this, BtNodeResult::Aborted);
}

Result<void> BtRuntimeTask::WaitForMessage(BehaviorTreeComponent& owner, Name message,
                                           AiRequestId requestId) const noexcept {
    return owner.RegisterMessageObserver(*this, message, requestId);
}

void BtRuntimeTask::StopWaitingForMessages(BehaviorTreeComponent& owner) const noexcept {
    owner.UnregisterMessageObserversFrom(*this);
}

void BtRuntimeTask::SetNextTickTime(uint8* memory, float remainingTime) const noexcept {
    if (tickIntervals_) {
        BtNodeMemory<BtTickIntervalMemory>::Get(SpecialMemoryFrom(memory)).nextTickRemainingTime =
            remainingTime;
    }
}

float BtRuntimeTask::NextTickRemainingTime(uint8* memory) const noexcept {
    if (!tickIntervals_) {
        return 0.0f;
    }

    const float remaining =
        BtNodeMemory<BtTickIntervalMemory>::Get(SpecialMemoryFrom(memory)).nextTickRemainingTime;
    return remaining > 0.0f ? remaining : 0.0f;
}

void BtRuntimeTask::OnMessage(BehaviorTreeComponent& owner, uint8* memory, Name message,
                              AiRequestId requestId, bool success) const noexcept {
    (void)memory;
    (void)message;
    (void)requestId;
    const BtTaskStatus status = owner.TaskStatus(*this);
    if (status == BtTaskStatus::Active) {
        FinishLatentTask(owner, success ? BtNodeResult::Succeeded : BtNodeResult::Failed);
    } else if (status == BtTaskStatus::Aborting) {
        FinishLatentAbort(owner);
    }
}

} // namespace rocks
