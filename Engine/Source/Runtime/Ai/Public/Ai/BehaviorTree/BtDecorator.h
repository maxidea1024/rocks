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

    // 이 decorator가 허용하는 중단 모드다(UE bAllowAbortNone·bAllowAbortLowerPri·
    // bAllowAbortChildNodes — Docs/Design/AiRuntime 8.3절, AID38). template 만들기가 허용되지 않는
    // 모드를 Warning과 함께 고친다.
    bool AllowsAbortNone() const noexcept {
        return allowAbortNone_;
    }

    bool AllowsAbortLowerPriority() const noexcept {
        return allowAbortLowerPriority_;
    }

    bool AllowsAbortChildNodes() const noexcept {
        return allowAbortChildNodes_;
    }

protected:
    // 파생 생성자가 정한다(리플렉션하지 않는 클래스 고정 값).
    ROCKS_NATIVE() bool allowAbortNone_ = true;
    ROCKS_NATIVE() bool allowAbortLowerPriority_ = true;
    ROCKS_NATIVE() bool allowAbortChildNodes_ = true;
};

} // namespace rocks
