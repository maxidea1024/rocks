#pragma once

#include <Core/Memory/Allocator.h>
#include <IgnisCore/Backend/BakeMemoryBudget.h>

namespace rocks::ignis {

// 할당을 BakeMemoryBudget에 세는 할당자다. 할당마다 크기를 앞에 적어 두므로 할당 수가 많아도
// 해제가 느려지지 않는다(Core BudgetAllocator는 기록 목록을 훑는다).
//
// 수명: backing과 budget이 더 오래 살아야 한다. 스레드: backing이 허용하는 만큼 함께 부른다.
//
// 예:
//   BakeBudgetAllocator allocator(SystemAllocator::Get(), budget);
//   auto scene = ReadBakeScene(file, allocator);
class BakeBudgetAllocator final : public Allocator {
public:
    BakeBudgetAllocator(Allocator& backing, BakeMemoryBudget& budget) noexcept
        : backing_(&backing), budget_(&budget) {
    }

    // 상한을 넘으면 OutOfMemory다.
    ROCKS_IGNISCORE_API Result<void*> Allocate(usize bytes, usize alignment,
                                               uint32 tag = 0) noexcept override;
    ROCKS_IGNISCORE_API Result<void> Deallocate(void* address) noexcept override;

    void TrimMemory() noexcept override {
        backing_->TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        backing_->MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        backing_->MarkThreadActive();
    }

private:
    Allocator* backing_;
    BakeMemoryBudget* budget_;
};

} // namespace rocks::ignis
