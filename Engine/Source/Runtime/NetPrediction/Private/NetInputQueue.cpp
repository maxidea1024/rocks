#include <NetPrediction/NetInputQueue.h>

namespace rocks::net {

Result<uint8> NetInputQueue::TryAdd(SharedPtr<const NetInputSchema> schema) noexcept {
    // 구성원은 번호의 수보다 훨씬 적다.
    while (group_.Find(nextSlot_) != group_.Count()) {
        ++nextSlot_;
    }

    const uint8 slot = nextSlot_;
    if (auto added = group_.TryAdd(slot, Move(schema)); !added) {
        return Result<uint8>::Failure(added.Error());
    }

    ++nextSlot_;
    return Result<uint8>::Success(slot);
}

void NetInputQueue::Receive(NetTick tick, NetInputArrival arrival, NetTick next,
                            NetBitReader reader, const NetValueContext& context) noexcept {
    if (arrival == NetInputArrival::Waiting) {
        (void)waiting_.Begin(tick).TryRead(reader);
    } else if (arrival == NetInputArrival::Late && late_.TryRead(reader)) {
        group_.AddLate(tick, next, late_, context);
    }
}

void NetInputQueue::Run(NetTick tick, const NetValueContext& context) noexcept {
    group_.Advance(tick, waiting_.Find(tick), context);
}

} // namespace rocks::net
