#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeNode.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// consideration 에셋 노드 기반이다(UE FStateTreeConsiderationBase의 저장 몫 — Docs/Design/StateTree
// 10.2절). 상태의 considerations에 두면 부모가 utility로 자식을 고를 때 그 상태의 점수를 정한다.
// 실행 노드는 StateTreeRuntimeConsideration 파생이어야 한다.
ROCKS_CLASS(Abstract)
class ROCKS_STATETREE_API StateTreeConsideration : public StateTreeNode {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeConsideration(Allocator& allocator) noexcept : StateTreeNode(allocator) {
    }

    // 식 들여쓰기다(UE ExpressionIndent — 괄호 깊이).
    ROCKS_PROPERTY(Edit, Category = "Consideration") uint8 expressionIndent = 0;
    // 앞 항과의 연산이다(UE ExpressionOperand — And는 작은 값, Or는 큰 값, Multiply는 곱).
    ROCKS_PROPERTY(Edit, Category = "Consideration")
    StateTreeExpressionOperand expressionOperand = StateTreeExpressionOperand::And;
};

} // namespace rocks
