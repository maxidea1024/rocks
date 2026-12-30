#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::net {

// 네트워크 모듈의 할당기다(Docs/Design/GameNetworking 2.1절). 네트워크 모듈의 공개 API는 할당기
// 인자를 받지 않고 이것을 쓴다. 기본은 프로세스 수명의 thread-safe 할당기이고, 이 스레드에
// ScopedNetAllocatorOverride가 있으면 그 할당기다. 할당 실패는 Result로 돌아온다(서버는 새 연결을
// 거절하는 식으로 다룬다).
//
// 만들 때의 할당기를 객체가 기억하므로, override 범위가 끝난 뒤에 써도 된다. 반환 참조는 그
// override 범위가 끝날 때까지(기본은 프로세스 끝까지) 유효하다.
//
// 사용 예:
//   Array<uint8> bytes(NetAllocator());
ROCKS_NETBASE_API Allocator& NetAllocator() noexcept;

// 기본 네트워크 할당기의 통계다. 프로세스 전체의 것이고, override로 바꾼 할당기의 것은 들지 않는다.
// 스레드마다의 수를 모으느라 수 µs가 걸리므로 tick에 몇 번만 부른다.
ROCKS_NETBASE_API AllocationStats NetAllocationStats() noexcept;

// 이 범위 동안 호출 스레드의 네트워크 할당기를 바꾼다. 할당 실패를 넣는 시험이 쓴다. 범위 안에서
// 만든 객체는 allocator가 파괴되기 전에 모두 없앤다. 중첩할 수 있고 다른 스레드로 넘기지 않는다.
//
// 사용 예:
//   NFailAllocator failing(system);
//   failing.FailOnAttempt(1);
//   ScopedNetAllocatorOverride scope(failing);
//   CHECK(NetSocket::TryOpen(desc).Error() == ErrorCode::OutOfMemory);
class ROCKS_NETBASE_API ScopedNetAllocatorOverride {
public:
    explicit ScopedNetAllocatorOverride(Allocator& allocator) noexcept;
    ~ScopedNetAllocatorOverride() noexcept;

    ScopedNetAllocatorOverride(const ScopedNetAllocatorOverride&) = delete;
    ScopedNetAllocatorOverride& operator=(const ScopedNetAllocatorOverride&) = delete;

private:
    Allocator* previous_ = nullptr;
};

} // namespace rocks::net
