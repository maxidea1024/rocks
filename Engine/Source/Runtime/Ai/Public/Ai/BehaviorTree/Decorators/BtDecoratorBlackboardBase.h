#pragma once

#include <Ai/BehaviorTree/BtDecorator.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>

namespace rocks {

// blackboard key 하나를 보는 decorator 에셋 기반이다(UE UBTDecorator_BlackboardBase —
// Docs/Design/AiRuntime 8.3절). 실행 노드는 만들 때 선택자 사본을 트리 blackboard로 풀고
// (BtBuildContext::ResolveKeySelector), BtRuntimeBlackboardDecorator 파생으로 key를 관찰한다.
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtDecoratorBlackboardBase : public BtDecorator {
    ROCKS_GENERATED_BODY()

public:
    explicit BtDecoratorBlackboardBase(Allocator& allocator) noexcept
        : BtDecorator(allocator), blackboardKey(allocator) {
    }

    // 보는 key다(UE BlackboardKey).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector blackboardKey;
};

} // namespace rocks
