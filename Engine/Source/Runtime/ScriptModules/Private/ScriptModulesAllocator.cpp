#include "ScriptModulesAllocator.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>

namespace rocks::detail {

namespace {

// 모듈 allocator의 정적 저장소다. 소멸자를 부르지 않는다(ScriptModulesAllocator).
struct ScriptModulesAllocatorStorage {
    ScriptModulesAllocatorStorage() noexcept {
        allocator = InitializeAt<SystemAllocator>(bytes);
    }

    alignas(SystemAllocator) unsigned char bytes[sizeof(SystemAllocator)];
    SystemAllocator* allocator = nullptr;
};

} // namespace

Allocator& ScriptModulesAllocator() noexcept {
    static ScriptModulesAllocatorStorage storage;
    return *storage.allocator;
}

} // namespace rocks::detail
