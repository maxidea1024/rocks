#include "PlumeMousePositionAllocator.h"

#include <Base/PlacementNew.h>
#include <Core/Memory/SystemAllocator.h>

namespace rocks::detail {

namespace {

// 할당자를 정적 저장소에 만들고 소멸자를 부르지 않는다(정적 수명 객체가 정적 소멸 순서와 무관하게
// 끝까지 해제할 수 있게 — EnginePlumeAllocator와 같다).
struct PlumeMousePositionAllocatorStorage {
    PlumeMousePositionAllocatorStorage() noexcept
        : allocator(InitializeAt<SystemAllocator>(bytes)) {
    }

    alignas(SystemAllocator) unsigned char bytes[sizeof(SystemAllocator)];
    SystemAllocator* allocator;
};

} // namespace

Allocator& PlumeMousePositionAllocator() noexcept {
    static PlumeMousePositionAllocatorStorage storage;
    return *storage.allocator;
}

} // namespace rocks::detail
