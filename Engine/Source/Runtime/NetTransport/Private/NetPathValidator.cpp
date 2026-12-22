#include <NetTransport/NetPathValidator.h>

namespace rocks::net {
namespace {

constexpr uint64 PathProbeIntervalNs = 200'000'000;
constexpr uint32 PathProbeCount = 5;

} // namespace

void NetPathValidator::Begin(const NetAddress& address, uint64 nonce, uint64 nowNs) noexcept {
    *this = NetPathValidator();
    address_ = address;
    nonce_ = nonce;
    nextNs_ = nowNs;
    active_ = true;
}

bool NetPathValidator::TakeProbe(uint64 nowNs, usize byteCount) noexcept {
    if (!active_ || nowNs < nextNs_ || probeCount_ == PathProbeCount ||
        sentBytes_ + byteCount > receivedBytes_) {
        return false;
    }

    sentBytes_ += byteCount;
    ++probeCount_;
    nextNs_ = nowNs + PathProbeIntervalNs;
    return true;
}

bool NetPathValidator::TakeExpired(uint64 nowNs) noexcept {
    if (!active_ || probeCount_ != PathProbeCount || nowNs < nextNs_) {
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
