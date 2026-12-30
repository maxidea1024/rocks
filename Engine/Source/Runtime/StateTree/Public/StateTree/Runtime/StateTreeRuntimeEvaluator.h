#pragma once

#include <StateTree/Runtime/StateTreeRuntimeNode.h>

namespace rocks {

class StateTreeExecutionContext;

// evaluator 실행 노드 기반이다(UE FStateTreeEvaluatorBase의 실행 몫 — Docs/Design/StateTree
// 3.6절). 실행 함수는 실행 문맥을 받는다(4.2절) — 기본 동작은 아무것도 하지 않는다.
class ROCKS_STATETREE_API StateTreeRuntimeEvaluator : public StateTreeRuntimeNode {
public:
    ~StateTreeRuntimeEvaluator() noexcept override;

    // 트리 시작 때다(UE TreeStart).
    virtual void TreeStart(StateTreeExecutionContext& context) const noexcept;

    // 트리 멈춤 때다(UE TreeStop).
    virtual void TreeStop(StateTreeExecutionContext& context) const noexcept;

    // tick이다(UE Tick).
    virtual void Tick(StateTreeExecutionContext& context, float deltaTime) const noexcept;

protected:
    StateTreeRuntimeEvaluator() noexcept : StateTreeRuntimeNode(StateTreeNodeKind::Evaluator) {
    }
};

} // namespace rocks
