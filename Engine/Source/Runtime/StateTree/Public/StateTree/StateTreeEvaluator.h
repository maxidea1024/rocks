#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeNode.h>

namespace rocks {

// evaluator 에셋 노드 기반이다(UE FStateTreeEvaluatorBase — Docs/Design/StateTree 3.6절). 실행
// 노드는 StateTreeRuntimeEvaluator 파생이어야 한다.
ROCKS_CLASS(Abstract)
class ROCKS_STATETREE_API StateTreeEvaluator : public StateTreeNode {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeEvaluator(Allocator& allocator) noexcept : StateTreeNode(allocator) {
    }
};

} // namespace rocks
