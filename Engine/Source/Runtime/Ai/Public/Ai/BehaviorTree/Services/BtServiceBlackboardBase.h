#pragma once

#include <Ai/BehaviorTree/BtService.h>
#include <Ai/Blackboard/BlackboardKeySelector.h>

namespace rocks {

// blackboard key 하나를 쓰는 service 에셋 기반이다(UE UBTService_BlackboardBase —
// Docs/Design/AiRuntime 8.13절). 선택자는 filter가 없어 모든 key를 받는다. 실행 노드는 만들 때
// 선택자 사본을 트리 blackboard로 푼다(BtBuildContext::ResolveKeySelector).
ROCKS_CLASS(Abstract)
class ROCKS_AI_API BtServiceBlackboardBase : public BtService {
    ROCKS_GENERATED_BODY()

public:
    explicit BtServiceBlackboardBase(Allocator& allocator) noexcept
        : BtService(allocator), blackboardKey(allocator) {
        (void)nodeName.TryAssign("BlackboardBase");
    }

    // 쓰는 key다(UE BlackboardKey).
    ROCKS_PROPERTY(Edit, Category = "Blackboard") BlackboardKeySelector blackboardKey;
};

} // namespace rocks
