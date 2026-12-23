#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Platform/Memory.h>

namespace streaming_bench {

// 해제가 O(1)인 측정용 할당자다(SystemAllocator의 해제는 살아 있는 할당 수에 비례한다). 한
// 스레드에서만 쓴다.
class BenchAllocator final : public rocks::Allocator {
public:
    rocks::Result<void*> Allocate(rocks::usize bytes, rocks::usize alignment,
                                  rocks::uint32) noexcept override {
        using namespace rocks;
        if (bytes == 0) {
            return Result<void*>::Success(nullptr);
        }

        // 앞자리에 자기 폭을 적어 해제할 때 원래 주소를 찾는다.
        const usize prefix = alignment > MinPrefix ? alignment : MinPrefix;
        void* base = platform::AlignedAllocate(bytes + prefix, prefix);
        if (base == nullptr) {
            return Result<void*>::Failure(ErrorCode::OutOfMemory);
        }

        uint8* user = static_cast<uint8*>(base) + prefix;
        reinterpret_cast<usize*>(user)[-1] = prefix;
        ++live_;
        return Result<void*>::Success(user);
    }

    rocks::Result<void> Deallocate(void* address) noexcept override {
        using namespace rocks;
        if (address != nullptr) {
            uint8* user = static_cast<uint8*>(address);
            platform::AlignedFree(user - reinterpret_cast<usize*>(user)[-1]);
            --live_;
        }

        return Result<void>::Success();
    }

    rocks::uint64 Live() const noexcept {
        return live_;
    }

private:
    static constexpr rocks::usize MinPrefix = 2 * sizeof(rocks::usize);

    rocks::uint64 live_ = 0;
};

} // namespace streaming_bench
