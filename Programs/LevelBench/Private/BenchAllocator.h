#pragma once

#include <Core/Memory/Allocator.h>
#include <Platform/Memory.h>

namespace rocks::level_bench {

// 살아 있는 byte와 그 최대를 세는 측정용 할당자다. 해제는 O(1)이다. 측정은 한 스레드에서만 한다
// (World·본문 해석 모두 이 스레드이고 worker가 없다).
class BenchAllocator final : public Allocator {
public:
    Result<void*> Allocate(usize bytes, usize alignment, uint32) noexcept override {
        if (bytes == 0) {
            return Result<void*>::Success(nullptr);
        }

        // 앞자리에 크기와 앞자리 폭을 둔다.
        const usize header = 2 * sizeof(usize);
        const usize prefix = alignment > header ? alignment : header;
        void* base = platform::AlignedAllocate(bytes + prefix, prefix);
        if (base == nullptr) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        uint8* user = static_cast<uint8*>(base) + prefix;
        reinterpret_cast<usize*>(user)[-1] = prefix;
        reinterpret_cast<usize*>(user)[-2] = bytes;
        ++allocations_;
        live_ += bytes;
        peak_ = live_ > peak_ ? live_ : peak_;
        return Result<void*>::Success(user);
    }

    Result<void> Deallocate(void* address) noexcept override {
        if (address == nullptr) {
            return Result<void>::Success();
        }

        uint8* user = static_cast<uint8*>(address);
        const usize prefix = reinterpret_cast<usize*>(user)[-1];
        live_ -= reinterpret_cast<usize*>(user)[-2];
        --allocations_;
        platform::AlignedFree(user - prefix);
        return Result<void>::Success();
    }

    uint64 Allocations() const noexcept {
        return allocations_;
    }

    uint64 Live() const noexcept {
        return live_;
    }

    // 최대 값을 지금 살아 있는 byte로 되돌린다(구간 측정의 시작).
    void ResetPeak() noexcept {
        peak_ = live_;
    }

    uint64 Peak() const noexcept {
        return peak_;
    }

private:
    uint64 allocations_ = 0;
    uint64 live_ = 0;
    uint64 peak_ = 0;
};

} // namespace rocks::level_bench
