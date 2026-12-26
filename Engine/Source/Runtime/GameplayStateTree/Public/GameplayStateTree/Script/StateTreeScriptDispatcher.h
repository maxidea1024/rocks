#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeDelegateDispatcher.h>

namespace rocks {

// 스크립트 task가 이름으로 알리는 delegate다(UE 스크립트 task의 FStateTreeDelegateDispatcher 변수 —
// Docs/Design/StateTree 13.8절). task instance의 dispatchers에 둔다. 다른 노드의 listener나 전환이
// dispatcher 멤버를 듣는다.
//
// 사용 예(Sparks): BroadcastDelegate("Arrived");
ROCKS_STRUCT()
struct StateTreeScriptDispatcher {
    ROCKS_GENERATED_BODY()

    explicit StateTreeScriptDispatcher(Allocator& allocator) noexcept : name(allocator) {
    }

    // 스크립트가 부르는 이름이다. 한 노드 안에서 겹치지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Event") String name;
    ROCKS_PROPERTY(Edit, Category = "Event") StateTreeDelegateDispatcher dispatcher;
};

} // namespace rocks
