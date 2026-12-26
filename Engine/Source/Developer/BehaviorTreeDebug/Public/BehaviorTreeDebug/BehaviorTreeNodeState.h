#pragma once

#include <Base/Types.h>

namespace rocks {

// 노드 하나를 그리는 데 쓰는 상태다(UE FBehaviorTreeDebugger::SetNodeFlags — Docs/Design/AiRuntime
// 17.4절).
struct BehaviorTreeNodeState {
    // 활성 노드에서 뿌리까지의 경로에 든다.
    bool isOnActivePath = false;
    // 활성 decorator나 service, 병렬 task다.
    bool isActiveAuxiliary = false;
    // 탐색을 일으킨 요청이다.
    bool isTrigger = false;
    // 버린 요청이다.
    bool isDiscardedTrigger = false;
    // 앞 단계에서 여기까지의 탐색이 이 노드를 거쳤다. 아래 둘은 이것이 참일 때만 뜻이 있다.
    bool wasSearched = false;
    bool hasPassed = false;
    // 탐색에서 몇 번째인지다(0부터). 여러 번 거쳤으면 마지막 것이다.
    usize searchIndex = 0;

    bool IsActive() const noexcept {
        return isOnActivePath || isActiveAuxiliary;
    }
};

} // namespace rocks
