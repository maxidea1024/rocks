#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <StateTree/StateTreeDelegateListener.h>

namespace rocks {

// 스크립트 task가 듣는 delegate다(UE 스크립트 task의 FStateTreeDelegateListener 변수 —
// Docs/Design/StateTree 13.8절). task instance의 listeners에 두고 listener 멤버를 다른 노드의
// dispatcher에 잇는다. 그 노드가 알리면 스크립트의 ReceiveDelegate(name)를 부른다.
ROCKS_STRUCT()
struct StateTreeScriptListener {
    ROCKS_GENERATED_BODY()

    explicit StateTreeScriptListener(Allocator& allocator) noexcept : name(allocator) {
    }

    // ReceiveDelegate가 받는 이름이다. 한 노드 안에서 겹치지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Event") String name;
    ROCKS_PROPERTY(Edit, Category = "Event") StateTreeDelegateListener listener;
};

} // namespace rocks
