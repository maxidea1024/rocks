#include <IgnisCore/Backend/BakeMemoryBudget.h>

namespace rocks::ignis {

bool BakeMemoryBudget::TryReserve(uint64 bytes) noexcept {
    uint64 previous = 0;
    if (used_.TryFetchAddBounded<platform::MemoryOrder::Relaxed>(bytes, limit_, previous)) {
        RaisePeak(previous + bytes);
        return true;
    }

    uint32 expected = 0;
    if (refused_.CompareExchangeStrong<platform::MemoryOrder::Relaxed,
                                       platform::MemoryOrder::Relaxed>(expected, 1)) {
        refusedUsed_ = UsedBytes();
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

void BakeMemoryBudget::RaisePeak(uint64 used) noexcept {
    (void)peak_.FetchMax<platform::MemoryOrder::Relaxed>(used);
}

} // namespace rocks::ignis
