#pragma once

#include <StateTree/Execution/StateTreeActiveStates.h>
#include <StateTree/Execution/StateTreeTransitionResult.h>
#include <StateTree/Runtime/StateTreeRuntimeNode.h>

namespace rocks {

class StateTreeExecutionContext;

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

    // 다시 선택된 상태(Sustained)에서도 상태 변화 event를 받는지다(UE
    // bShouldStateChangeOnReselect).
    bool ShouldStateChangeOnReselect() const noexcept {
        return shouldStateChangeOnReselect_;
    }

    // 평가 범위 버퍼 안 instance 자리 byte offset이다(Docs/Design/StateTree 4.13절 —
    // InstanceDataHandle이 EvaluationScopeInstanceData일 때만 뜻이 있다).
    uint32 EvaluationScopeOffset() const noexcept {
        return evaluationScopeOffset_;
    }

    // 조건 값이다(UE TestCondition — 기본 거짓).
    virtual bool TestCondition(StateTreeExecutionContext& context) const noexcept;

    // 상태 변화 event다(UE EnterState·ExitState·StateCompleted — ShouldCallStateChangeEvents인
    // enter condition만 받는다. 기본 아무것도 하지 않는다).
    virtual void EnterState(StateTreeExecutionContext& context,
                            const StateTreeTransitionResult& transition) const noexcept;

    virtual void ExitState(StateTreeExecutionContext& context,
                           const StateTreeTransitionResult& transition) const noexcept;

    virtual void StateCompleted(StateTreeExecutionContext& context,
                                StateTreeRunStatus completionStatus,
                                const StateTreeActiveStates& completedActiveStates) const noexcept;

protected:
    StateTreeRuntimeCondition() noexcept : StateTreeRuntimeNode(StateTreeNodeKind::Condition) {
    }

    bool shouldCallStateChangeEvents_ = false;
    bool shouldStateChangeOnReselect_ = true;

private:
    friend class StateTreeCompiler;

    StateTreeExpressionOperand operand_ = StateTreeExpressionOperand::Copy;
    int8 deltaIndent_ = 0;
    StateTreeConditionEvaluationMode evaluationMode_ = StateTreeConditionEvaluationMode::Evaluated;
    uint32 evaluationScopeOffset_ = 0;
};

} // namespace rocks
