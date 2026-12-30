#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/BehaviorTree/Values/ValueOrBlackboardKeyFloat.h>

namespace rocks {

// 정한 시간을 기다린 뒤 성공하는 task다(UE UBTTask_Wait — Docs/Design/AiRuntime 8.5절). 시간은
// [max(0, waitTime - randomDeviation), waitTime + randomDeviation]의 난수(component 난수 —
// AID20)다.
ROCKS_CLASS()
class ROCKS_AI_API BtTaskWait : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskWait(Allocator& allocator) noexcept;

    Result<UniquePtr<BtRuntimeNode>>
    CreateRuntimeNode(BtBuildContext& context) const noexcept override;

    // 기다리는 시간(초)이다(UE WaitTime, 기본 5).
    ROCKS_PROPERTY(Edit, Category = "Wait") ValueOrBlackboardKeyFloat waitTime;

    // 시간 편차(초, ±)다(UE RandomDeviation, 기본 0).
    ROCKS_PROPERTY(Edit, Category = "Wait") ValueOrBlackboardKeyFloat randomDeviation;
};

} // namespace rocks
