#include <NetPrediction/NetRecentMinimum.h>

namespace rocks::net {

NetRecentMinimum::NetRecentMinimum(uint64 windowNs) noexcept
    : periodNs_(windowNs > SlotCount ? windowNs / SlotCount : 1) {
}

void NetRecentMinimum::Add(double value, NetTick tick, uint64 nowNs) noexcept {
    const uint64 period = nowNs / periodNs_;
    Slot& slot = slots_[period % SlotCount];
    if (!slot.used || slot.period != period || value < slot.smallest.value) {
        slot = Slot{.smallest = {.value = value, .tick = tick}, .period = period, .used = true};
    }
}

const NetRecentMinimum::Entry* NetRecentMinimum::Find(uint64 nowNs) const noexcept {
    const uint64 period = nowNs / periodNs_;
    const Entry* smallest = nullptr;
    for (const Slot& slot : slots_) {
        if (slot.used && slot.period + SlotCount > period &&
            (smallest == nullptr || slot.smallest.value < smallest->value)) {
            smallest = &slot.smallest;
        }
    }

    return smallest;
}

void NetRecentMinimum::Clear() noexcept {
    for (Slot& slot : slots_) {
        slot.used = false;
    }
}

} // namespace rocks::net
