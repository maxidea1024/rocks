#include "MaterialNodePreviewAllocator.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>

namespace rocks::editor {

namespace {

// 정적 저장소에 만들고 소멸자를 부르지 않는다(MaterialCookAllocator와 같은 방식).
struct MaterialNodePreviewAllocatorStorage {
    MaterialNodePreviewAllocatorStorage() noexcept
        : allocator(InitializeAt<SystemAllocator>(bytes)) {
    }

    alignas(SystemAllocator) unsigned char bytes[sizeof(SystemAllocator)];
    SystemAllocator* allocator;
};

} // namespace

Allocator& MaterialNodePreviewAllocator() noexcept {
    static MaterialNodePreviewAllocatorStorage storage;
    return *storage.allocator;
}

} // namespace rocks::editor
