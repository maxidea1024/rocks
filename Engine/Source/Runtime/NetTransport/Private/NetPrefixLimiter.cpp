#include <NetTransport/NetPrefixLimiter.h>

#include <Crypto/Random.h>
#include <NetBase/NetMemory.h>
#include <Platform/Memory.h>

namespace rocks::net {
namespace {

constexpr double BucketNanosecondsPerSecond = 1e9;
constexpr usize Ipv6PrefixBytes = 8;

// fe80::/10이다.
bool IsLinkLocal(Span<const uint8> address) noexcept {
    return address[0] == 0xFE && (address[1] & 0xC0) == 0x80;
}

} // namespace

bool NetTokenBucket::Take(uint64 nowNs, uint32 perSecond, uint32 burst) noexcept {
    const float limit = static_cast<float>(burst);
    if (updatedNs_ == 0) {
        tokens_ = limit;
        updatedNs_ = nowNs;
    } else if (nowNs > updatedNs_) {
        const float earned = static_cast<float>(static_cast<double>(nowNs - updatedNs_) *
                                                perSecond / BucketNanosecondsPerSecond);
        tokens_ = tokens_ + earned < limit ? tokens_ + earned : limit;
        updatedNs_ = nowNs;
    }

    if (tokens_ < 1.0F) {
        return false;
    }

    tokens_ -= 1.0F;
    return true;
}

NetPrefixLimiter::NetPrefixLimiter() noexcept : slots_(NetAllocator()) {
}

Result<void> NetPrefixLimiter::TryInitialize(uint32 perSecond, uint32 burst) noexcept {
    if (perSecond == 0 || burst == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint8 seed[sizeof(HashSeed)];
    if (auto filled = crypto::TryFillRandom(Span<uint8>(seed)); !filled) {
        return filled;
    }

    platform::MemoryCopy(&seed_, seed, sizeof(seed_));
    perSecond_ = perSecond;
    burst_ = burst;
    return slots_.TryResize(SlotCount);
}

bool NetPrefixLimiter::Take(const NetAddress& address, uint64 nowNs) noexcept {
    Span<const uint8> prefix = address.Bytes();
    // 메모리 노드는 주소 byte가 없으므로 번호까지 섞는다. IPv6의 번호는 망(scope)이다.
    uint32 number = address.Number();
    if (address.Kind() == NetAddressKind::Ipv6 && !IsLinkLocal(prefix)) {
        prefix = prefix.Left(Ipv6PrefixBytes);
        number = 0;
    }

    const HashSeed seed{seed_.k0 ^ number, seed_.k1};
    const uint64 hash = SipHash24(seed, prefix.Data(), prefix.Size());
    return slots_[hash % slots_.Size()].Take(nowNs, perSecond_, burst_);
}

} // namespace rocks::net
