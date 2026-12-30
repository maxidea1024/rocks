#include "MeshReductionRuntime.h"

#include <Base/NumericLimits.h>
#include <Core/Memory/LibraryHeap.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Fatal.h>

#include <meshoptimizer.h>

namespace rocks::mesh_reduction {

namespace {

// 라이브러리는 할당 실패를 확인하지 않는다. nullptr를 돌려주면 잘못된 주소를 쓰므로 여기서 멈춘다.
void* MESHOPTIMIZER_ALLOC_CALLCONV MeshOptimizerAllocate(size_t size) {
    void* const block = LibraryHeapAllocate(size);
    if (block == nullptr) {
        platform::Fatal("Mesh reduction ran out of memory");
    }

    return block;
}

void MESHOPTIMIZER_ALLOC_CALLCONV MeshOptimizerFree(void* block) {
    LibraryHeapFree(block);
}

bool InstallMeshOptimizerHooks() noexcept {
    meshopt_setAllocator(MeshOptimizerAllocate, MeshOptimizerFree);
    return true;
}

} // namespace

void EnsureMeshOptimizerRuntime() noexcept {
    // 지역 정적 초기화는 스레드 안전하고 한 번만 돈다.
    static const bool installed = InstallMeshOptimizerHooks();
    (void)installed;
}

Allocator& ReductionAllocator() noexcept {
    // 다른 정적 객체의 소멸보다 먼저 없어지지 않게 소멸하지 않는다.
    alignas(SystemAllocator) static unsigned char storage[sizeof(SystemAllocator)];
    static SystemAllocator* const allocator = ::new (static_cast<void*>(storage)) SystemAllocator();
    return *allocator;
}

bool ValidMeshInput(Span<const Vec3> positions, Span<const uint32> indices) noexcept {
    if (indices.Size() % 3 != 0 || positions.Size() > NumericLimits<uint32>::Max() ||
        indices.Size() > NumericLimits<uint32>::Max()) {
        return false;
    }

    for (const Vec3& position : positions) {
        if (!position.IsFinite()) {
            return false;
        }
    }

    for (const uint32 index : indices) {
        if (index >= positions.Size()) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::mesh_reduction
