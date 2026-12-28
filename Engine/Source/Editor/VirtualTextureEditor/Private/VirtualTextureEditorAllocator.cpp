#include "VirtualTextureEditorAllocator.h"

#include <Base/PlacementNew.h>
#include <Core/Memory/SystemAllocator.h>

namespace rocks::editor {

Allocator& VirtualTextureEditorAllocator() noexcept {
    alignas(SystemAllocator) static unsigned char storage[sizeof(SystemAllocator)];
    static SystemAllocator* allocator = ::new (static_cast<void*>(storage)) SystemAllocator();
    return *allocator;
}

} // namespace rocks::editor
