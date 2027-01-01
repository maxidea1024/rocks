#include <NetTransport/NetPathValidator.h>

namespace rocks::net {
namespace {

constexpr uint64 PathProbeIntervalNs = 200'000'000;
constexpr uint32 PathProbeCount = 5;

} // namespace

void NetPathValidator::Begin(const NetAddress& address, uint64 nonce, uint64 nowNs,
                             NetWatchedTime watched) noexcept {
    *this = NetPathValidator();
    address_ = address;
    nonce_ = nonce;
    nextNs_ = nowNs;
    begin_ = watched;
    active_ = true;
}

bool NetPathValidator::TakeProbe(uint64 nowNs, usize byteCount) noexcept {
    if (!active_ || nowNs < nextNs_ || probeCount_ == PathProbeCount ||
        !TrySpend(address_, byteCount)) {
        return false;
    }

    ++probeCount_;
    nextNs_ = nowNs + PathProbeIntervalNs;
    return true;
}

bool NetPathValidator::TrySpend(const NetAddress& address, usize byteCount) noexcept {
    if (!IsCandidate(address) || sentBytes_ + byteCount > receivedBytes_) {
        return false;
    }

    sentBytes_ += byteCount;
    return true;
}

bool NetPathValidator::TakeExpired(NetWatchedTime watched) noexcept {
    // 받은 것이 적어 다 보내지 못했어도 시한은 같다.
    if (!active_ || watched.NsSince(begin_) < PathProbeIntervalNs * PathProbeCount) {
        return false;
    }

    active_ = false;
    return true;
}

bool NetPathValidator::Accept(const NetAddress& address, uint64 nonce) noexcept {
    if (!IsCandidate(address) || nonce != nonce_) {
        return false;
    }

    active_ = false;
    return true;
}

} // namespace rocks::net
