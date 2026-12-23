#include <IgnisCore/Backend/BakeBudgetAllocator.h>

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Platform/Memory.h>

namespace rocks::ignis {

namespace BakeBudgetAllocator_cpp {

// 돌려준 주소 바로 앞에 놓는 기록이다.
struct Header {
    // backing이 준 주소와 센 크기다.
    void* base = nullptr;
    uint64 countedBytes = 0;
};

} // namespace BakeBudgetAllocator_cpp

Result<void*> BakeBudgetAllocator::Allocate(usize bytes, usize alignment, uint32 tag) noexcept {
    using namespace BakeBudgetAllocator_cpp;
    if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
        return Result<void*>::Failure(ErrorCode::InvalidArgument);
    }

    if (bytes == 0) {
        return Result<void*>::Success(nullptr);
    }

    // 앞쪽 여백이 정렬의 배수라 돌려주는 주소도 정렬이 맞고, 기록이 그 여백의 끝에 들어간다.
    const usize actualAlignment = math::Max(alignment, alignof(Header));
    const usize padding = math::Max(actualAlignment, sizeof(Header));
    if (bytes > NumericLimits<usize>::Max() - padding) {
        return Result<void*>::Failure(ErrorCode::OutOfMemory);
    }

    const usize total = bytes + padding;
    if (!budget_->TryReserve(total)) {
        return Result<void*>::Failure(ErrorCode::OutOfMemory);
    }

    auto allocated = backing_->Allocate(total, actualAlignment, tag);
    if (!allocated) {
        budget_->Release(total);
        return allocated;
    }

    const Header header{allocated.Value(), total};
    uint8* address = static_cast<uint8*>(allocated.Value()) + padding;
    platform::MemoryCopy(address - sizeof(Header), &header, sizeof(Header));
    return Result<void*>::Success(address);
}

Result<void> BakeBudgetAllocator::Deallocate(void* address) noexcept {
    using namespace BakeBudgetAllocator_cpp;
    if (address == nullptr) {
        return Result<void>::Success();
    }

    Header header;
    platform::MemoryCopy(&header, static_cast<const uint8*>(address) - sizeof(Header),
                         sizeof(Header));
    auto freed = backing_->Deallocate(header.base);
    if (freed) {
        budget_->Release(header.countedBytes);
    }

    return freed;
}

} // namespace rocks::ignis
