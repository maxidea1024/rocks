#include "NetRpcRates.h"

#include <NetBase/NetMemory.h>

namespace rocks::net {
namespace {

constexpr uint64 SecondNs = 1'000'000'000;
// 연결 전체의 한도는 초당 값의 이 배수까지 한꺼번에 받는다.
constexpr double WholeBurst = 2.0;
// RPC 하나의 한도가 아무리 작아도 한 구간에 이만큼은 넘친 것으로 보지 않는다.
constexpr double FloodFloor = 32.0;

} // namespace

void NetRpcBucket::Fill(uint64 nowNs, double rate, double burst) noexcept {
    if (!started_) {
        started_ = true;
        level_ = burst;
        filledNs_ = nowNs;
        return;
    }

    if (nowNs > filledNs_) {
        level_ += static_cast<double>(nowNs - filledNs_) / static_cast<double>(SecondNs) * rate;
        filledNs_ = nowNs;
    }

    level_ = level_ < burst ? level_ : burst;
}

bool NetRpcFlood::Add(uint64 nowNs, double amount, double limit) noexcept {
    if (!started_ || nowNs - startNs_ >= SecondNs) {
        const bool adjacent = started_ && nowNs - startNs_ < 2 * SecondNs;
        overBefore_ = adjacent && over_;
        // 구간의 경계를 옮기지 않는다. 오래 비었으면 여기서 새로 센다.
        startNs_ = adjacent ? startNs_ + SecondNs : nowNs;
        started_ = true;
        received_ = 0.0;
        over_ = false;
    }

    received_ += amount;
    limit_ = limit;
    over_ = received_ > limit;
    return over_ && overBefore_;
}

NetRpcRates::NetRpcRates(const NetRpcSettings& settings) noexcept
    : settings_(settings), entries_(NetAllocator()), numbers_(NetAllocator()) {
}

Result<uint32> NetRpcRates::Find(const NetRpcSchema& rpc) noexcept {
    if (const uint32* known = numbers_.Find(rpc.function->id)) {
        return Result<uint32>::Success(*known);
    }

    const auto number = static_cast<uint32>(entries_.Size());
    if (auto added =
            entries_.TryPushBack(Entry{.rate = rpc.Net().rateLimit, .burst = rpc.Net().burst});
        !added) {
        return Result<uint32>::Failure(added.Error());
    }

    if (auto added = numbers_.Insert(rpc.function->id, number); !added) {
        (void)entries_.TryPopBack();
        return Result<uint32>::Failure(added.Error());
    }

    return Result<uint32>::Success(number);
}

double NetRpcRates::RateOf(const Entry& entry) const noexcept {
    return entry.rate > 0.0 ? entry.rate : settings_.defaultRate;
}

double NetRpcRates::BurstOf(const Entry& entry) const noexcept {
    if (entry.rate <= 0.0) {
        return settings_.defaultBurst > 0 ? settings_.defaultBurst : 1.0;
    }

    if (entry.burst != 0) {
        return entry.burst;
    }

    const double doubled = entry.rate * 2.0;
    const auto whole = static_cast<double>(static_cast<uint64>(doubled));
    return whole < doubled ? whole + 1.0 : whole;
}

bool NetRpcRates::TryTake(uint32 rpc, uint32 cost, uint64 nowNs) noexcept {
    Entry& entry = entries_[rpc];
    entry.bucket.Fill(nowNs, RateOf(entry), BurstOf(entry));
    count_.Fill(nowNs, settings_.maxPerSecond, settings_.maxPerSecond * WholeBurst);
    bytes_.Fill(nowNs, settings_.maxBytesPerSecond, settings_.maxBytesPerSecond * WholeBurst);
    if (entry.bucket.Level() < 1.0 || count_.Level() < 1.0 || bytes_.Level() <= 0.0) {
        return false;
    }

    entry.bucket.Take(1.0);
    count_.Take(1.0);
    bytes_.Take(cost);
    return true;
}

void NetRpcRates::Return(uint32 rpc, uint32 cost) noexcept {
    entries_[rpc].bucket.Take(-1.0);
    count_.Take(-1.0);
    bytes_.Take(-static_cast<double>(cost));
}

bool NetRpcRates::NoteReceived(uint32 rpc, uint32 cost, uint64 nowNs) noexcept {
    Entry& entry = entries_[rpc];
    const double factor = settings_.floodFactor;
    const double own = RateOf(entry) * factor + BurstOf(entry);
    const double count = settings_.maxPerSecond * (factor + WholeBurst);
    const double bytes = settings_.maxBytesPerSecond * (factor + WholeBurst);
    // 셋을 모두 센다. 앞의 답으로 뒤를 건너뛰면 구간이 어긋난다.
    const bool rpcOver = entry.flood.Add(nowNs, 1.0, own > FloodFloor ? own : FloodFloor);
    const bool countOver = countFlood_.Add(nowNs, 1.0, count);
    const bool byteOver = byteFlood_.Add(nowNs, cost, bytes);
    return rpcOver || countOver || byteOver;
}

void NetRpcRates::ForgetReceived(uint32 rpc, uint32 cost) noexcept {
    entries_[rpc].flood.Undo(1.0);
    countFlood_.Undo(1.0);
    byteFlood_.Undo(cost);
}

} // namespace rocks::net
