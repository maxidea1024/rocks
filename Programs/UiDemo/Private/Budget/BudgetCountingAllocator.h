#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks::ui::budget {

// 할당 횟수를 세는 Allocator다(Docs/Design/UiToolkit 50.2절 "VirtualList" — 장면 allocator를
// 감싼다). 장면 Element를 만들고 부수는 게임 lane에서만 쓴다(세기는 원자가 아니다). inner는 이
// 객체보다 오래 살아야 한다.
//
// 사용 예:
//   BudgetCountingAllocator counted(allocator);
//   const uint64 before = counted.Allocations();
//   ...                                          // 측정 프레임
//   const uint64 during = counted.Allocations() - before;
class BudgetCountingAllocator final : public Allocator {
public:
    explicit BudgetCountingAllocator(Allocator& inner) noexcept : inner_(inner) {
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        auto allocated = inner_.Allocate(bytes, alignment, tag);
        if (allocated && allocated.Value() != nullptr) {
            ++allocations_;
        }

        return allocated;
    }

    Result<void> Deallocate(void* address) noexcept override {
        return inner_.Deallocate(address);
    }

    void TrimMemory() noexcept override {
        inner_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        inner_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        inner_.MarkThreadActive();
    }

    // 만든 뒤 성공한(0 byte가 아닌) 할당 수다.
    uint64 Allocations() const noexcept {
        return allocations_;
    }

private:
    Allocator& inner_;
    uint64 allocations_ = 0;
};

} // namespace rocks::ui::budget
