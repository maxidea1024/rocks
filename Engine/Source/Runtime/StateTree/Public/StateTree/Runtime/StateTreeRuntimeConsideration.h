#pragma once

#include <StateTree/Runtime/StateTreeRuntimeNode.h>

namespace rocks {

class StateTreeExecutionContext;

// consideration 실행 노드 기반이다(UE FStateTreeConsiderationBase의 실행 몫 — Docs/Design/StateTree
// 10.3절). utility로 자식을 고르는 상태가 자식마다 이 노드들의 점수를 식으로 합친다. 식
// 칸(Operand·DeltaIndent)은 컴파일이 채운다.
//
// 사용 예:
//   class LowHealthRuntime final : public StateTreeRuntimeConsideration {
//   protected:
//       float Score(StateTreeExecutionContext& context) const noexcept override {
//           return 1.0f - context.InstanceDataAs<LowHealthInstance>(*this)->healthRatio;
//       }
//   };
class ROCKS_STATETREE_API StateTreeRuntimeConsideration : public StateTreeRuntimeNode {
public:
    ~StateTreeRuntimeConsideration() noexcept override;

    // 앞 결과와의 연산이다(첫 항은 Copy).
    StateTreeExpressionOperand Operand() const noexcept {
        return operand_;
    }

    // 다음 항 들여쓰기 − 자기 들여쓰기다(마지막 항은 0까지).
    int8 DeltaIndent() const noexcept {
        return deltaIndent_;
    }

    // Score를 [0, 1]로 자른 값이다(UE GetNormalizedScore). NaN은 그대로다 — 실행기가 Error로
    // 알린다.
    float NormalizedScore(StateTreeExecutionContext& context) const noexcept;

protected:
    StateTreeRuntimeConsideration() noexcept
        : StateTreeRuntimeNode(StateTreeNodeKind::Consideration) {
    }

    // 이 노드의 점수다(UE GetScore — 기본 0). 1에 가까울수록 그 상태를 고르고 싶다는 뜻이다. 이
    // 안에서 전환을 요청하거나 tree를 멈추지 않는다.
    virtual float Score(StateTreeExecutionContext& context) const noexcept;

private:
    friend class StateTreeCompiler;

    StateTreeExpressionOperand operand_ = StateTreeExpressionOperand::Copy;
    int8 deltaIndent_ = 0;
};

} // namespace rocks
