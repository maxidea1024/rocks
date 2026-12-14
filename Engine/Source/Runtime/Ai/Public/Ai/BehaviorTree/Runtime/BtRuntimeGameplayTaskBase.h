#pragma once

#include <Ai/BehaviorTree/Runtime/BtNodeMemory.h>
#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>
#include <GameplayTasks/GameplayTaskTypes.h>

namespace rocks {

class AiTask;

// BtRuntimeGameplayTaskBase의 node memory다(UE FBTGameplayTaskMemory — task는 id로 쥔다, AID40).
// 파생이 memory를 늘리면 이 struct를 첫 칸으로 둔다.
struct BtGameplayTaskMemory {
    GameplayTaskId task = InvalidGameplayTaskId;
    // 참이면 task 비활성 알림이 이 task를 끝낸다(UE bObserverCanFinishTask).
    bool observerCanFinishTask = false;
};

// AI task를 돌리는 task 실행 노드 기반이다(UE UBTTask_GameplayTaskBase — Docs/Design/AiRuntime
// 8.12절). 파생은 ExecuteTask에서 NewBtAiTask로 task를 만들고 StartGameplayTask를 돌려준다.
// 중단하면 기다리는 중이면 task를 ExternalCancel, 아니면 MarkOwnerFinished한다.
class ROCKS_AI_API BtRuntimeGameplayTaskBase : public BtRuntimeTask {
public:
    usize InstanceMemorySize() const noexcept override {
        return BtNodeMemory<BtGameplayTaskMemory>::Size;
    }

    usize InstanceMemoryAlignment() const noexcept override {
        return BtNodeMemory<BtGameplayTaskMemory>::Alignment;
    }

    void InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                          BtMemoryInit reason) const noexcept override;
    BtNodeResult AbortTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void OnTaskFinished(BehaviorTreeComponent& owner, uint8* memory,
                        BtNodeResult result) const noexcept override;
    // task가 Paused가 아니고, 기다리는 중이고, memory의 task면 DetermineGameplayTaskResult로
    // 끝낸다(UE).
    void OnGameplayTaskDeactivated(BehaviorTreeComponent& owner, uint8* memory,
                                   GameplayTask& task) const noexcept override;

protected:
    // waitForGameplayTask는 만들 때 푼 사본이다.
    explicit BtRuntimeGameplayTaskBase(
        const ValueOrBlackboardKeyBool& waitForGameplayTask) noexcept;

    // task를 memory에 두고 ReadyForActivation한 뒤 결과를 돌려준다(UE StartGameplayTask): 끝나지
    // 않았으면 InProgress, 끝났으면 DetermineGameplayTaskResult. waitForGameplayTask가 거짓이면
    // 알림으로 끝나지 않는다(Info 로그가 어느 쪽인지 남긴다).
    BtNodeResult StartGameplayTask(BehaviorTreeComponent& owner, uint8* memory,
                                   AiTask& task) const noexcept;
    // 끝난 task의 결과다(UE DetermineGameplayTaskResult — 기본 Succeeded).
    virtual BtNodeResult DetermineGameplayTaskResult(const AiTask& task) const noexcept;

private:
    ValueOrBlackboardKeyBool waitForGameplayTask_;
};

} // namespace rocks
