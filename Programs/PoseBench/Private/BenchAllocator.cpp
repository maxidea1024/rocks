#include "BenchAllocator.h"

#include <Core/Error.h>
#include <Platform/Memory.h>

namespace rocks::pose_bench {

Result<void*> BenchAllocator::Allocate(usize bytes, usize alignment, uint32) noexcept {
    if (bytes == 0) {
        return Result<void*>::Success(nullptr);
    }

    // 앞자리에 크기와 앞자리의 폭을 둔다.
    const usize header = 2 * sizeof(usize);
    const usize prefix = alignment > header ? alignment : header;
    void* const base = platform::AlignedAllocate(bytes + prefix, prefix);
    if (base == nullptr) {
        return Result<void*>::Failure(ErrorCode::OutOfMemory);
    }

    uint8* const user = static_cast<uint8*>(base) + prefix;
    reinterpret_cast<usize*>(user)[-1] = prefix;
    reinterpret_cast<usize*>(user)[-2] = bytes;
    ++allocations_;
    live_ += bytes;
    return Result<void*>::Success(user);
}

Result<void> BenchAllocator::Deallocate(void* address) noexcept {
    if (address != nullptr) {
        uint8* const user = static_cast<uint8*>(address);
        const usize prefix = reinterpret_cast<usize*>(user)[-1];
        live_ -= reinterpret_cast<usize*>(user)[-2];
        platform::AlignedFree(user - prefix);
    }

    return Result<void>::Success();
}

} // namespace rocks::pose_bench
