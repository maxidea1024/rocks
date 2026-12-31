#include "NetRpcRates.h"

#include <NetBase/NetMemory.h>
#include <NetTransport/NetPacketWriter.h>

namespace rocks::net {
namespace {

constexpr uint64 SecondNs = 1'000'000'000;
// 연결 전체의 한도는 초당 값의 이 배수까지 한꺼번에 받는다.
constexpr double WholeBurst = 2.0;
// RPC 하나의 한도가 아무리 작아도 한 구간에 이만큼은 넘친 것으로 보지 않는다.
constexpr double FloodFloor = 32.0;
// 두 쪽의 시계가 조금 다르게 가도 정상 상대를 의심하지 않는다.
constexpr double AllowedMargin = 1.25;
// 오래 조용하던 상대가 한꺼번에 보내도 되는 양의 상한이다. 가장 긴 로딩보다 길게 둔다.
constexpr double AllowedSeconds = 120.0;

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

bool NetRpcFlood::Add(uint64 nowNs, uint64 startNs, double amount, const Limits& limits) noexcept {
    if (!allowed_.IsStarted()) {
        allowed_.Start(startNs, limits.burst);
    }

    allowed_.Fill(nowNs, limits.rate * AllowedMargin, limits.burst + limits.rate * AllowedSeconds);
    allowed_.Take(amount);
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
    limit_ = limits.limit;
    over_ = received_ > limit_;
    return over_ && overBefore_ && allowed_.Level() < 0.0;
}

NetRpcRates::NetRpcRates(const NetRpcSettings& settings, uint64 startNs) noexcept
    : settings_(settings), startNs_(startNs), entries_(NetAllocator()), numbers_(NetAllocator()) {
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

double NetRpcRates::UsedOf(uint32 rpc) const noexcept {
    const Entry& entry = entries_[rpc];
    const double burst = BurstOf(entry);
    return entry.bucket.Level() < 1.0 ? 1.0 : (burst - entry.bucket.Level()) / burst;
}

void NetRpcRates::Return(uint32 rpc, uint32 cost) noexcept {
    entries_[rpc].bucket.Take(-1.0);
    count_.Take(-1.0);
    bytes_.Take(-static_cast<double>(cost));
}

bool NetRpcRates::NoteItem(uint32 cost, uint64 nowNs) noexcept {
    const double factor = settings_.floodFactor + WholeBurst;
    const double count = settings_.maxPerSecond;
    const double bytes = settings_.maxBytesPerSecond;
    // 둘을 모두 센다. 앞의 답으로 뒤를 건너뛰면 구간이 어긋난다.
    const bool countOver =
        countFlood_.Add(nowNs, startNs_, 1.0,
                        {.limit = count * factor, .rate = count, .burst = count * WholeBurst});
    // byte는 하나까지 넘겨 쓸 수 있다. 회선이 멈춘 동안 넘겨 쓴 것 둘이 이어 와도 된다.
    const bool byteOver =
        byteFlood_.Add(nowNs, startNs_, cost,
                       {.limit = bytes * factor,
                        .rate = bytes,
                        .burst = bytes * WholeBurst + static_cast<double>(NetRpcMaxLargeBytes)});
    return countOver || byteOver;
}

bool NetRpcRates::NoteCall(uint32 rpc, uint64 nowNs) noexcept {
    Entry& entry = entries_[rpc];
    const double own = RateOf(entry) * settings_.floodFactor + BurstOf(entry);
    return entry.flood.Add(nowNs, startNs_, 1.0,
                           {.limit = own > FloodFloor ? own : FloodFloor,
                            .rate = RateOf(entry),
                            .burst = BurstOf(entry)});
}

void NetRpcRates::ForgetItem(uint32 cost) noexcept {
    countFlood_.Undo(1.0);
    byteFlood_.Undo(cost);
}

void NetRpcRates::ForgetCall(uint32 rpc) noexcept {
    entries_[rpc].flood.Undo(1.0);
}

} // namespace rocks::net
