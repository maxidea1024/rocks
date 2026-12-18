#pragma once

#include <StateTree/Runtime/StateTreeRuntimeNode.h>

namespace rocks {

// condition 실행 노드 기반이다(UE FStateTreeConditionBase의 실행 몫 — Docs/Design/StateTree
// 3.6절). 식 칸(Operand·DeltaIndent)과 평가 방식은 컴파일이 채운다. 상태 변화 event를 받는지는
// 파생 생성자가 protected 칸을 바꾼다(UE bHasShouldCallStateChangeEvents).
class ROCKS_STATETREE_API StateTreeRuntimeCondition : public StateTreeRuntimeNode {
public:
    ~StateTreeRuntimeCondition() noexcept override;

    // 앞 결과와의 연산이다(첫 항은 Copy).
    StateTreeExpressionOperand Operand() const noexcept {
        return operand_;
    }

    // 다음 항 들여쓰기 − 자기 들여쓰기다(마지막 항은 0까지).
    int8 DeltaIndent() const noexcept {
        return deltaIndent_;
    }

    StateTreeConditionEvaluationMode EvaluationMode() const noexcept {
        return evaluationMode_;
    }

    // 상태 변화 event를 받는지다(UE bHasShouldCallStateChangeEvents — 상태의
    // hasStateChangeConditions를 정한다).
    bool ShouldCallStateChangeEvents() const noexcept {
        return shouldCallStateChangeEvents_;
    }

    // 조건 값이다(UE TestCondition — 기본 거짓).
    virtual bool TestCondition() const noexcept;

protected:
    StateTreeRuntimeCondition() noexcept : StateTreeRuntimeNode(StateTreeNodeKind::Condition) {
    }

    bool shouldCallStateChangeEvents_ = false;

private:
    friend class StateTreeCompiler;

    StateTreeExpressionOperand operand_ = StateTreeExpressionOperand::Copy;
    int8 deltaIndent_ = 0;
    StateTreeConditionEvaluationMode evaluationMode_ = StateTreeConditionEvaluationMode::Evaluated;
};

} // namespace rocks
