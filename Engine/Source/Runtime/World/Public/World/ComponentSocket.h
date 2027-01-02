#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>

namespace rocks {

enum class ComponentSocketType : uint8 {
    // 소켓처럼 붙일 수 있는 본이다.
    Bone,
    Socket
};

// 컴포넌트에서 붙일 수 있는 자리 하나다(UE FComponentSocketDescription).
// SceneComponent::CollectSockets가 채운다.
struct ComponentSocket {
    explicit ComponentSocket(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    ComponentSocketType type = ComponentSocketType::Socket;
};

} // namespace rocks
