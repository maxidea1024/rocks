#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyBool.h>

namespace rocks {

// AI task를 돌리는 task 에셋 기반이다(UE UBTTask_GameplayTaskBase — Docs/Design/AiRuntime 8.12절).
// 파생의 실행 노드는 BtRuntimeGameplayTaskBase를 상속하고, ExecuteTask에서 NewBtAiTask로 task를
// 만들어 StartGameplayTask로 시작한다. AI task에는 성공·실패 결과가 없어 기본 끝 결과는
// Succeeded다(DetermineGameplayTaskResult로 바꾼다).
//
// 사용 예(파생 실행 노드):
//   auto made = NewBtAiTask<MyAiTask>(owner, memory);
//   if (!made) { return BtNodeResult::Failed; }
//   return StartGameplayTask(owner, memory, *made.Value());
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtTaskGameplayTaskBase : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskGameplayTaskBase(Allocator& allocator) noexcept;

    // 참이면 gameplay task가 끝날 때까지 이 task가 기다리고, 거짓이면 시작한 뒤 바로 끝난다(UE
    // bWaitForGameplayTask, 기본 참).
    ROCKS_PROPERTY(Edit, Category = "Task") ValueOrBlackboardKeyBool waitForGameplayTask;
};

} // namespace rocks
