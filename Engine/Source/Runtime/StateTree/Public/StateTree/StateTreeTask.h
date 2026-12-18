#pragma once

#include <Meta/Annotations.h>
#include <StateTree/StateTreeNode.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// task 에셋 노드 기반이다(UE FStateTreeTaskBase의 저장 몫 — Docs/Design/StateTree 3.6절). 실행
// 노드는 StateTreeRuntimeTask 파생이어야 한다(다르면 컴파일 Error).
ROCKS_CLASS(Abstract)
class ROCKS_STATETREE_API StateTreeTask : public StateTreeNode {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeTask(Allocator& allocator) noexcept : StateTreeNode(allocator) {
    }

    // 켜기다(UE bTaskEnabled — 꺼진 task는 완료 mask에 들지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Task") bool taskEnabled = true;
    // 상태 완료에 드는지다(UE bConsideredForCompletion — 컴파일이 완료 mask에만 쓴다).
    ROCKS_PROPERTY(Edit, Category = "Task") bool consideredForCompletion = true;
    // 이 task가 낸 전환의 우선순위다(UE TransitionHandlingPriority).
    ROCKS_PROPERTY(Edit, Category = "Task")
    StateTreeTransitionPriority transitionHandlingPriority = StateTreeTransitionPriority::Normal;
};

} // namespace rocks
