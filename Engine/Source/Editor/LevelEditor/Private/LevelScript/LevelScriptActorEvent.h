#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>

namespace rocks::editor {

// Actor의 타입이 가진 이벤트 하나다.
struct LevelScriptActorEvent {
    explicit LevelScriptActorEvent(Allocator& allocator) noexcept
        : name(allocator), owner(allocator) {
    }

    String name;
    // 이벤트를 가진 클래스의 이름이다.
    String owner;
};

} // namespace rocks::editor
