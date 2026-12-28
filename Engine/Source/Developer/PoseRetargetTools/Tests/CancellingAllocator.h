#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::clip_retarget_test {

// 정한 차례(cancelAt, 1부터)의 할당에서 취소한다. 할당은 실패하지 않는다.
//
//   CancellingAllocator cancelling(memory, source);
//   cancelling.cancelAt = 100;
//   RunClipRetarget(context, plan, cancelling);   // 100번째 할당에서 source.Cancel()
class CancellingAllocator final : public Allocator {
public:
    CancellingAllocator(Allocator& allocator, CancelSource& source) noexcept
        : allocator_(allocator), source_(source) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        if (++attempts == cancelAt) {
            source_.Cancel();
        }

        return allocator_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return allocator_.Deallocate(address);
    }

    uint64 attempts = 0;
    uint64 cancelAt = 0;

private:
    Allocator& allocator_;
    CancelSource& source_;
};

} // namespace rocks::clip_retarget_test
