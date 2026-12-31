#include <IgnisCore/Backend/BakeMemoryBudget.h>

#include <Platform/VirtualMemory.h>

namespace rocks::ignis {

uint64 ResolveBakeMemoryBudget(uint64 requested) noexcept {
    // 물리 메모리 크기를 알 수 없을 때의 상한이다.
    constexpr uint64 FallbackBytes = uint64{8} << 30;
    if (requested > 0) {
        return requested;
    }

    uint64 physical = 0;
    return platform::QueryPhysicalMemory(physical) && physical > 0 ? physical / 2 : FallbackBytes;
}

bool BakeMemoryBudget::TryReserve(uint64 bytes) noexcept {
    uint64 used = UsedBytes();
    while (used <= limit_ && bytes <= limit_ - used) {
        if (used_.CompareExchangeWeak<platform::MemoryOrder::Relaxed,
                                      platform::MemoryOrder::Relaxed>(used, used + bytes)) {
            RaisePeak(used + bytes);
            return true;
        }
    }

    uint32 expected = 0;
    if (refused_.CompareExchangeStrong<platform::MemoryOrder::Relaxed,
                                       platform::MemoryOrder::Relaxed>(expected, 1)) {
        // 거절을 정한 바로 그 값이다. 다시 읽으면 그 사이 다른 스레드가 놓은 만큼 줄어, 상한을 넘지
        // 않는 진단이 나올 수 있다.
        refusedUsed_ = used;
        refusedRequest_ = bytes;
    }

    return false;
}

void BakeMemoryBudget::Count(uint64 bytes) noexcept {
    RaisePeak(used_.FetchAdd<platform::MemoryOrder::Relaxed>(bytes) + bytes);
}

void BakeMemoryBudget::Release(uint64 bytes) noexcept {
    (void)used_.FetchSub<platform::MemoryOrder::Relaxed>(bytes);
}

uint64 BakeMemoryBudget::UsedBytes() const noexcept {
    return used_.Load<platform::MemoryOrder::Relaxed>();
}

uint64 BakeMemoryBudget::PeakBytes() const noexcept {
    return peak_.Load<platform::MemoryOrder::Relaxed>();
}

bool BakeMemoryBudget::WasRefused() const noexcept {
    return refused_.Load<platform::MemoryOrder::Relaxed>() != 0;
}

void BakeMemoryBudget::ForgetRefusal() noexcept {
    refusedUsed_ = 0;
    refusedRequest_ = 0;
    refused_.Store<platform::MemoryOrder::Relaxed>(0);
}

void BakeMemoryBudget::RaisePeak(uint64 used) noexcept {
    (void)peak_.FetchMax<platform::MemoryOrder::Relaxed>(used);
}

} // namespace rocks::ignis
