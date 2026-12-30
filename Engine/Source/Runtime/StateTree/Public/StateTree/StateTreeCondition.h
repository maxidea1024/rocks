#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeNode.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// condition 에셋 노드 기반이다(UE FStateTreeConditionBase의 저장 몫 — Docs/Design/StateTree
// 3.6절). 실행 노드는 StateTreeRuntimeCondition 파생이어야 한다. 목록 안 식은 컴파일이 정한다
// (첫 항 Copy·들여쓰기 0, 나머지는 expressionOperand·[0, 4]로 자른 expressionIndent).
ROCKS_CLASS(Abstract)
class ROCKS_STATETREE_API StateTreeCondition : public StateTreeNode {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeCondition(Allocator& allocator) noexcept : StateTreeNode(allocator) {
    }

    // 식 들여쓰기다(UE ExpressionIndent — 괄호 깊이).
    ROCKS_PROPERTY(Edit, Category = "Condition") uint8 expressionIndent = 0;
    // 앞 항과의 연산이다(UE ExpressionOperand — And·Or만 받는다).
    ROCKS_PROPERTY(Edit, Category = "Condition")
    StateTreeExpressionOperand expressionOperand = StateTreeExpressionOperand::And;
    // 평가 방식이다(UE EvaluationMode).
    ROCKS_PROPERTY(Edit, Category = "Condition")
    StateTreeConditionEvaluationMode evaluationMode = StateTreeConditionEvaluationMode::Evaluated;
};

} // namespace rocks
