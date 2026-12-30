#include "MaterialCookAllocator.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>

namespace rocks::detail {

namespace {

// allocator를 정적 저장소에 만들고 소멸자를 부르지 않는다(다른 정적 객체의 소멸자와 다른 스레드가
// 쥔 snapshot이 정적 소멸 순서와 무관하게 끝까지 해제할 수 있게).
struct MaterialCookAllocatorStorage {
    MaterialCookAllocatorStorage() noexcept : allocator(InitializeAt<SystemAllocator>(bytes)) {
    }

    alignas(SystemAllocator) unsigned char bytes[sizeof(SystemAllocator)];
    SystemAllocator* allocator;
};

} // namespace

Allocator& MaterialCookAllocator() noexcept {
    static MaterialCookAllocatorStorage storage;
    return *storage.allocator;
}

} // namespace rocks::detail
