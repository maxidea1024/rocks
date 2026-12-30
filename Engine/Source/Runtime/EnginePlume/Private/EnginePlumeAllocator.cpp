#include "EnginePlumeAllocator.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>

namespace rocks::detail {

namespace {

// 할당자를 정적 저장소에 만들고 소멸자를 부르지 않는다(정적 수명 객체가 정적 소멸 순서와 무관하게
// 끝까지 해제할 수 있게).
struct EnginePlumeAllocatorStorage {
    EnginePlumeAllocatorStorage() noexcept : allocator(InitializeAt<SystemAllocator>(bytes)) {
    }

    alignas(SystemAllocator) unsigned char bytes[sizeof(SystemAllocator)];
    SystemAllocator* allocator;
};

} // namespace

Allocator& EnginePlumeAllocator() noexcept {
    static EnginePlumeAllocatorStorage storage;
    return *storage.allocator;
}

} // namespace rocks::detail
