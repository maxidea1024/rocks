#include "ScriptStreamingAllocator.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>

namespace rocks::detail {

namespace {

// 할당자를 정적 저장소에 만들고 소멸자를 부르지 않는다(다른 정적 객체의 기술자가 정적 소멸 순서와
// 무관하게 끝까지 해제할 수 있게).
struct ScriptStreamingAllocatorStorage {
    ScriptStreamingAllocatorStorage() noexcept : allocator(InitializeAt<SystemAllocator>(bytes)) {
    }

    alignas(SystemAllocator) unsigned char bytes[sizeof(SystemAllocator)];
    SystemAllocator* allocator;
};

} // namespace

Allocator& ScriptStreamingAllocator() noexcept {
    static ScriptStreamingAllocatorStorage storage;
    return *storage.allocator;
}

} // namespace rocks::detail
