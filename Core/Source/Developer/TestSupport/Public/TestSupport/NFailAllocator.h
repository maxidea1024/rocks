#pragma once

#include <Core/Memory/Allocator.h>
#include <Platform/Atomics.h>

namespace rocks::test {

// 할당은 여러 스레드가 함께 청해도 된다. 실패를 정하는 함수는 아무도 청하지 않는 동안 부른다.
class NFailAllocator final : public Allocator {
public:
    explicit NFailAllocator(Allocator& allocator) noexcept : allocator_(allocator) {
    }

    NFailAllocator(const NFailAllocator&) = delete;
    NFailAllocator& operator=(const NFailAllocator&) = delete;

    // oneBasedAttempt번째 할당 하나만 실패한다.
    void FailOnAttempt(uint64 oneBasedAttempt) noexcept {
        attempts_ = 0;
        failureAttempt_ = oneBasedAttempt;
        persistent_ = false;
    }

    // oneBasedAttempt번째부터 DisableFailure까지 모든 할당이 실패한다(계속되는 메모리 부족 — 실패
    // 뒤 정리 경로의 할당도 실패시킬 때).
    void FailFromAttempt(uint64 oneBasedAttempt) noexcept {
        attempts_ = 0;
        failureAttempt_ = oneBasedAttempt;
        persistent_ = true;
    }

    void DisableFailure() noexcept {
        attempts_ = 0;
        failureAttempt_ = 0;
        persistent_ = false;
    }

    uint64 Attempts() const noexcept {
        return platform::AtomicLoad(&attempts_);
    }

    Result<void*> Allocate(usize bytes, usize alignment, uint32 tag = 0) noexcept override {
        const uint64 attempt = platform::AtomicFetchAdd(&attempts_, uint64{1}) + 1;

        if (failureAttempt_ != 0 &&
            (attempt == failureAttempt_ || (persistent_ && attempt > failureAttempt_))) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        return allocator_.Allocate(bytes, alignment, tag);
    }

    Result<void> Deallocate(void* address) noexcept override {
        return allocator_.Deallocate(address);
    }

    // 상위 allocator에 그대로 넘긴다(Allocator.h).
    void TrimMemory() noexcept override {
        allocator_.TrimMemory();
    }

    void MarkThreadIdle() noexcept override {
        allocator_.MarkThreadIdle();
    }

    void MarkThreadActive() noexcept override {
        allocator_.MarkThreadActive();
    }

private:
    Allocator& allocator_;
    uint64 attempts_ = 0;
    uint64 failureAttempt_ = 0;
    bool persistent_ = false;
};

} // namespace rocks::test
