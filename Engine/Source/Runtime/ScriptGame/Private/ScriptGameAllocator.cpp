#include "ScriptGameAllocator.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>

namespace rocks::detail {

namespace {

// 모듈 allocator의 정적 저장소다. 소멸자를 부르지 않는다(ScriptGameAllocator).
struct ScriptGameAllocatorStorage {
    ScriptGameAllocatorStorage() noexcept {
        allocator = InitializeAt<SystemAllocator>(bytes);
    }

    alignas(SystemAllocator) unsigned char bytes[sizeof(SystemAllocator)];
    SystemAllocator* allocator = nullptr;
};

} // namespace

Allocator& ScriptGameAllocator() noexcept {
    static ScriptGameAllocatorStorage storage;
    return *storage.allocator;
}

} // namespace rocks::detail
