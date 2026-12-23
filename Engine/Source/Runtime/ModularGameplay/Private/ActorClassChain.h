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

    // 확장 event가 거치는 단계의 수다. classes의 단계들 뒤에 Actor 자신이 하나 더 있다(처리기만 달
    // 수 있다).
    usize LevelCount() const noexcept {
        return classes.Size() + 1;
    }

    TypeId Level(usize index) const noexcept;

    // 이 클래스가 receiverClass 자신이거나 그 파생인지다.
    bool Matches(TypeId receiverClass) const noexcept;

    Array<TypeId> classes;
};

// actorClass의 사슬을 새로 읽는다. 오류: 등록되지 않은 클래스 NotFound, 할당 실패 OutOfMemory.
Result<SharedPtr<ActorClassChain>> ReadActorClassChain(TypeRegistry& types, Allocator& allocator,
                                                       TypeId actorClass) noexcept;

} // namespace detail
} // namespace rocks
