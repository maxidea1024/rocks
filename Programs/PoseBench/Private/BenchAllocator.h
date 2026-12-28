#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::pose_bench {

// 할당의 수와 살아 있는 byte를 세는 할당기다. 측정은 한 스레드에서 하므로 잠그지 않는다.
class BenchAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag) noexcept override;
    Result<void> Deallocate(void* address) noexcept override;

    // 지금까지 할당한 수다. 해제해도 줄지 않는다.
    uint64 AllocationCount() const noexcept {
        return allocations_;
    }

    uint64 LiveBytes() const noexcept {
        return live_;
    }

private:
    uint64 allocations_ = 0;
    uint64 live_ = 0;
};

} // namespace rocks::pose_bench
