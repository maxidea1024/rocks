#pragma once

#include <StateTree/Runtime/StateTreeRuntimeNode.h>

namespace rocks {

// evaluator 실행 노드 기반이다(UE FStateTreeEvaluatorBase의 실행 몫 — Docs/Design/StateTree
// 3.6절). 실행 함수의 인자는 SR1b가 정한다 — 기본 동작은 아무것도 하지 않는다.
class ROCKS_STATETREE_API StateTreeRuntimeEvaluator : public StateTreeRuntimeNode {
public:
    ~StateTreeRuntimeEvaluator() noexcept override;

    // 트리 시작 때다(UE TreeStart).
    virtual void TreeStart() const noexcept;

    // 트리 멈춤 때다(UE TreeStop).
    virtual void TreeStop() const noexcept;

    // tick이다(UE Tick).
    virtual void Tick() const noexcept;

protected:
    StateTreeRuntimeEvaluator() noexcept : StateTreeRuntimeNode(StateTreeNodeKind::Evaluator) {
    }
};

} // namespace rocks
