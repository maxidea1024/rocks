#pragma once

#include <Ai/BehaviorTree/Runtime/BtRuntimeTask.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>
#include <Core/Text/String.h>

namespace rocks {

// BtTaskWait·BtTaskWaitBlackboardTime 실행 노드다(UE UBTTask_Wait·_WaitBlackboardTime —
// Docs/Design/AiRuntime 8.5절). 실행하면 waitTime ± randomDeviation 뒤 tick 간격으로 깨어
// Succeeded로 끝난다(UE TickTask의 FinishLatentTask).
class BtRuntimeWait final : public BtRuntimeTask {
public:
    BtRuntimeWait(const ValueOrBlackboardKeyFloat& waitTime,
                  const ValueOrBlackboardKeyFloat& randomDeviation, String description) noexcept;

    BtNodeResult ExecuteTask(BehaviorTreeComponent& owner, uint8* memory) const noexcept override;
    void TickTask(BehaviorTreeComponent& owner, uint8* memory,
                  float deltaSeconds) const noexcept override;
    Result<void> StaticDescription(String& out) const noexcept override;
    Result<void> DescribeRuntimeValues(const BehaviorTreeComponent& owner, const uint8* memory,
                                       String& out) const noexcept override;

private:
    ValueOrBlackboardKeyFloat waitTime_;
    ValueOrBlackboardKeyFloat randomDeviation_;
    String description_;
};

} // namespace rocks
