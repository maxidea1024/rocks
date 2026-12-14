#pragma once

#include <Ai/BehaviorTree/BtTaskNode.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>

namespace rocks {

// blackboard key 하나를 쓰는 task 에셋 기반이다(UE UBTTask_BlackboardBase — Docs/Design/AiRuntime
// 8.3절). 실행 노드는 만들 때 선택자 사본을 트리 blackboard로 푼다
// (BtBuildContext::ResolveKeySelector).
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtTaskBlackboardBase : public BtTaskNode {
    ROCKS_GENERATED_BODY()

public:
    explicit BtTaskBlackboardBase(Allocator& allocator) noexcept
        : BtTaskNode(allocator), blackboardKey(allocator) {
    }

    // 쓰는 key다(UE BlackboardKey).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector blackboardKey;
};

} // namespace rocks
