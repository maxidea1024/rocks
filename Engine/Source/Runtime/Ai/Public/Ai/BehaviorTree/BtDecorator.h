#pragma once

#include <Ai/BehaviorTree/BehaviorTreeTypes.h>
#include <Ai/BehaviorTree/BtAuxiliaryNode.h>

namespace rocks {

// decorator 에셋 기반이다(UE UBTDecorator — Docs/Design/AiRuntime 3.4절). 가지 끝 노드
// (BtCompositeNode·BtTaskNode)의 decorators가 가리킨다. 실행 노드는 BtRuntimeDecorator 파생이다.
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtDecorator : public BtAuxiliaryNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecorator(Allocator& allocator) noexcept : BtAuxiliaryNode(allocator) {
    }

    const BtDecorator* AsDecorator() const noexcept override {
        return this;
    }

    // 조건 결과를 뒤집는다(UE bInverseCondition).
    ROCKS_PROPERTY(Edit, Category = "Condition") bool inverseCondition = false;
    // 조건이 바뀔 때 중단하는 범위다(UE FlowAbortMode — 부모가 못 하는 값은 만들기가 고친다).
    ROCKS_PROPERTY(Edit, Category = "FlowControl")
    BtFlowAbortMode flowAbortMode = BtFlowAbortMode::None;
};

} // namespace rocks
