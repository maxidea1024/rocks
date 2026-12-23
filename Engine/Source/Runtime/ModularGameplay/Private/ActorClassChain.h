#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/TypeSchema.h>

namespace rocks {

class TypeRegistry;

namespace detail {

// Actor 클래스부터 Actor 바로 아래까지의 클래스다(파생 먼저). 도는 쪽이 함께 쥔다.
struct ActorClassChain {
    explicit ActorClassChain(Allocator& allocator) noexcept : classes(allocator) {
    }

    Array<TypeId> classes;
};

// actorClass의 사슬을 새로 읽는다. 오류: 등록되지 않은 클래스 NotFound, 할당 실패 OutOfMemory.
Result<SharedPtr<ActorClassChain>> ReadActorClassChain(TypeRegistry& types, Allocator& allocator,
                                                       TypeId actorClass) noexcept;

} // namespace detail
} // namespace rocks
