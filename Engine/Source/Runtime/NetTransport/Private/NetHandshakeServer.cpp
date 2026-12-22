#include "NetHandshakeServer.h"

#include <Core/Move.h>
#include <Crypto/Bytes.h>
#include <Crypto/Random.h>
#include <NetBase/NetMemory.h>
#include <NetTransport/NetTransportStats.h>

namespace rocks::net {
namespace {

constexpr uint64 HandshakeWindowNs = 1'000'000'000;
constexpr uint64 CookieKeyLifetimeNs = 120'000'000'000;
constexpr double PrefixNanosecondsPerSecond = 1e9;
constexpr usize Ipv6PrefixBytes = 8;

// 쿠키의 입력: 종류 1, 포트 2, 번호 4, 주소 길이 1, 주소 32, e 32.
constexpr usize CookieAddressOffset = 8;
constexpr usize CookieInputBytes =
    CookieAddressOffset + NetAddress::MaxProviderBytes + crypto::ChannelKeyBytes;

bool IsZero(Span<const uint8> bytes) noexcept {
    uint8 bits = 0;
    for (const uint8 value : bytes) {
        bits = static_cast<uint8>(bits | value);
    }

    return bits == 0;
}

usize WriteReject(NetRejectReason reason, Span<const uint8> hello, Span<uint8> reply) noexcept {
    reply[0] = static_cast<uint8>(NetDatagramKind::Reject);
    reply[1] = static_cast<uint8>(reason);
    StoreLittleEndian<uint32>(reply.Data() + NetRejectVersionOffset, NetProtocolVersion);
    platform::MemoryCopy(reply.Data() + NetRejectEchoOffset, hello.Data() + NetHelloMessageOffset,
                         NetHelloEchoBytes);
    return NetRejectBytes;
}

} // namespace

NetHandshakeServer::NetHandshakeServer() noexcept
    : entries_(NetAllocator()), byEphemeral_(NetAllocator()), byIndex_(NetAllocator()),
      prefixes_(NetAllocator()) {
}

Result<void> NetHandshakeServer::TryInitialize(crypto::ChannelServerKey key,
                                               const NetHandshakeLimits& limits,
                                               uint64 nowNs) noexcept {
    if (key.IsEmpty() || limits.maxHalfOpen == 0 || limits.maxPerSecond == 0 ||
        limits.prefixBurst == 0 || limits.halfOpenNs == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint8 seed[sizeof(HashSeed)];
    if (auto filled = crypto::TryFillRandom(Span<uint8>(seed)); !filled) {
        return filled;
    }

    auto cookieKey = crypto::MacKey::TryGenerate(crypto::MacAlgorithm::HmacSha256);
    if (!cookieKey) {
        return Result<void>::Failure(cookieKey.Error());
    }

    if (auto sized = prefixes_.TryResize(PrefixSlotCount); !sized) {
        return sized;
    }

    platform::MemoryCopy(&seed_, seed, sizeof(seed_));
    key_ = Move(key);
    cookieKey_ = Move(cookieKey.Value());
    limits_ = limits;
    cookieKeyNs_ = nowNs;
    windowStartNs_ = nowNs;
    return Result<void>::Success();
}

uint64 NetHandshakeServer::KeyOf(const uint8* ephemeral) const noexcept {
    return SipHash24(seed_, ephemeral, crypto::ChannelKeyBytes);
}

NetHandshakeServer::PrefixSlot& NetHandshakeServer::SlotOf(const NetAddress& address,
                                                           uint64 nowNs) noexcept {
    Span<const uint8> prefix = address.Bytes();
    if (address.Kind() == NetAddressKind::Ipv6) {
        prefix = Span<const uint8>(prefix.Data(), Ipv6PrefixBytes);
    }

    // 메모리 노드는 주소 byte가 없으므로 번호까지 섞는다.
    const uint32 number =
        address.Kind() == NetAddressKind::Memory || address.Kind() == NetAddressKind::Provider
            ? address.Number()
            : 0;
    const HashSeed seed{seed_.k0 ^ number, seed_.k1};
    PrefixSlot& slot = prefixes_[SipHash24(seed, prefix.Data(), prefix.Size()) % prefixes_.Size()];
    const float burst = static_cast<float>(limits_.prefixBurst);
    if (slot.updatedNs == 0) {
        slot.unverified = burst;
        slot.verified = burst;
    } else if (nowNs > slot.updatedNs) {
        const float earned =
            static_cast<float>(static_cast<double>(nowNs - slot.updatedNs) *
                               limits_.prefixPerSecond / PrefixNanosecondsPerSecond);
        slot.unverified = slot.unverified + earned < burst ? slot.unverified + earned : burst;
        slot.verified = slot.verified + earned < burst ? slot.verified + earned : burst;
    }

    slot.updatedNs = nowNs;
    return slot;
}

bool NetHandshakeServer::MakeCookie(const crypto::MacKey& key, const NetAddress& address,
                                    const uint8* ephemeral,
                                    uint8 (&cookie)[NetCookieBytes]) const noexcept {
    uint8 input[CookieInputBytes] = {};
    const Span<const uint8> bytes = address.Bytes();
    input[0] = static_cast<uint8>(address.Kind());
    StoreLittleEndian<uint16>(input + 1, address.Port());
    StoreLittleEndian<uint32>(input + 3, address.Number());
    input[7] = static_cast<uint8>(bytes.Size());
    platform::MemoryCopy(input + CookieAddressOffset, bytes.Data(), bytes.Size());
    platform::MemoryCopy(input + CookieAddressOffset + NetAddress::MaxProviderBytes, ephemeral,
                         crypto::ChannelKeyBytes);
    uint8 tag[crypto::HmacSha256TagBytes];
    if (!crypto::TryMac(key, Span<const uint8>(input), Span<uint8>(tag))) {
        return false;
    }

    platform::MemoryCopy(cookie, tag, NetCookieBytes);
    return true;
}

bool NetHandshakeServer::IsCookieValid(const NetAddress& address,
                                       Span<const uint8> hello) const noexcept {
    const Span<const uint8> given(hello.Data() + NetHelloCookieOffset, NetCookieBytes);
    if (IsZero(given)) {
        return false;
    }

    const uint8* ephemeral = hello.Data() + NetHelloMessageOffset;
    uint8 expected[NetCookieBytes];
    if (MakeCookie(cookieKey_, address, ephemeral, expected) &&
        crypto::ConstantTimeEquals(Span<const uint8>(expected), given)) {
        return true;
    }

    return !previousCookieKey_.IsEmpty() &&
           MakeCookie(previousCookieKey_, address, ephemeral, expected) &&
           crypto::ConstantTimeEquals(Span<const uint8>(expected), given);
}

usize NetHandshakeServer::WriteCookieReply(const NetAddress& address, Span<const uint8> hello,
                                           Span<uint8> reply) const noexcept {
    uint8 cookie[NetCookieBytes];
    if (!MakeCookie(cookieKey_, address, hello.Data() + NetHelloMessageOffset, cookie)) {
        return 0;
    }

    reply[0] = static_cast<uint8>(NetDatagramKind::CookieReply);
    platform::MemoryCopy(reply.Data() + 1, cookie, NetCookieBytes);
    platform::MemoryCopy(reply.Data() + 1 + NetCookieBytes, hello.Data() + NetHelloMessageOffset,
                         NetHelloEchoBytes);
    return NetCookieReplyBytes;
}

usize NetHandshakeServer::Screen(Span<const uint8> hello, usize expectedBytes,
                                 const NetAddress& address, uint64 nowNs, NetStatBlock& stats,
                                 Span<uint8> reply, NetHalfOpen*& accepted) noexcept {
    if (nowNs >= windowStartNs_ + HandshakeWindowNs) {
        // 한 구간을 통째로 건너뛰었으면 지난 1초는 비어 있었다.
        previousWindowCount_ = nowNs < windowStartNs_ + HandshakeWindowNs * 2 ? windowCount_ : 0;
        windowCount_ = 0;
        agreementCount_ = 0;
        windowStartNs_ = nowNs;
    }

    if (hello.Size() != expectedBytes || hello.Size() < NetHelloContentBytes ||
        !IsZero(Span<const uint8>(hello.Data() + NetHelloContentBytes,
                                  hello.Size() - NetHelloContentBytes))) {
        stats.Add(StatHandshakeDroppedFormat);
        return 0;
    }

    // 출발 주소를 믿을 수 없는 동안에는 버리지 않고 센다. 여기서 버리면 위조한 Hello로 남의 접속을
    // 막을 수 있다. 여기부터 쿠키 확인까지는 조회와 HMAC뿐이라 값이 싸다.
    ++windowCount_;
    stats.Add(StatHandshakeHello);
    if (LoadLittleEndian<uint32>(hello.Data() + NetHelloVersionOffset) != NetProtocolVersion) {
        stats.Add(StatHandshakeDroppedFormat);
        return WriteReject(NetRejectReason::VersionMismatch, hello, reply);
    }

    if (!(LoadKeyId(hello.Data() + NetHelloKeyIdOffset) == key_.Id())) {
        stats.Add(StatHandshakeDroppedBadKey);
        return WriteReject(NetRejectReason::UnknownServerKey, hello, reply);
    }

    // 재전송이나 재생이다. 저장한 응답을 그대로 보낸다.
    const uint8* ephemeral = hello.Data() + NetHelloMessageOffset;
    if (NetHalfOpen* const* known = byEphemeral_.Find(KeyOf(ephemeral))) {
        if (!platform::MemoryEquals((*known)->ephemeral, ephemeral, crypto::ChannelKeyBytes)) {
            stats.Add(StatHandshakeDroppedFormat);
            return 0;
        }

        platform::MemoryCopy(reply.Data(), (*known)->welcome, NetWelcomeBytes);
        stats.Add(StatHandshakeWelcome);
        return NetWelcomeBytes;
    }

    const uint32 rate = windowCount_ > previousWindowCount_ ? windowCount_ : previousWindowCount_;
    const bool underLoad =
        pendingCount_ >= limits_.cookieHalfOpen || rate >= limits_.cookieHellosPerSecond;
    PrefixSlot& slot = SlotOf(address, nowNs);
    bool needsCookie = underLoad;
    if (!underLoad) {
        if (slot.unverified >= 1.0F) {
            slot.unverified -= 1.0F;
        } else {
            needsCookie = true;
        }
    }

    if (needsCookie) {
        if (!IsCookieValid(address, hello)) {
            stats.Add(underLoad ? StatHandshakeCookieSent : StatHandshakeCookieForced);
            return WriteCookieReply(address, hello, reply);
        }

        // 쿠키가 주소를 증명했다. 이제 이 prefix의 한도를 깎아도 남의 접속을 막지 못한다.
        if (slot.verified < 1.0F) {
            stats.Add(StatHandshakeDroppedRate);
            return 0;
        }

        slot.verified -= 1.0F;
    }

    // 비싼 것은 키 합의다. 확인되지 않은 주소는 부하 기준에서 걸리므로 이 예산을 다 쓰지 못한다.
    if (agreementCount_ >= limits_.maxPerSecond) {
        stats.Add(StatHandshakeDroppedRate);
        return 0;
    }

    if (entries_.Size() >= limits_.maxHalfOpen) {
        stats.Add(StatHandshakeDroppedHalfOpenFull);
        return 0;
    }

    auto entry = UniquePtr<NetHalfOpen>::TryMake(NetAllocator());
    if (!entry || !entries_.TryPushBack(Move(entry.Value()))) {
        stats.Add(StatHandshakeDroppedHalfOpenFull);
        return 0;
    }

    ++agreementCount_;
    accepted = entries_.Last().Get();
    accepted->startNs = nowNs;
    platform::MemoryCopy(accepted->ephemeral, ephemeral, crypto::ChannelKeyBytes);
    return 0;
}

usize NetHandshakeServer::Accept(NetHalfOpen& entry, Span<const uint8> hello, uint32 localIndex,
                                 NetStatBlock& stats, Span<uint8> reply) noexcept {
    // 실패하면 방금 넣은 자리를 되돌린다.
    const auto reject = [&](const NetStat& stat) noexcept -> usize {
        stats.Add(stat);
        (void)entries_.TryPopBack();
        return 0;
    };
    if (localIndex == 0) {
        return reject(StatHandshakeDroppedHalfOpenFull);
    }

    uint8 prologue[NetPrologueBytes];
    MakePrologue(hello.Data(), prologue);
    auto noise = crypto::NoiseHandshake::TryCreateResponder(key_, Span<const uint8>(prologue));
    if (!noise) {
        return reject(StatHandshakeDroppedHalfOpenFull);
    }

    const Span<const uint8> message(hello.Data() + NetHelloMessageOffset,
                                    crypto::NoiseMessageOverheadBytes);
    if (!noise.Value().TryReadMessage(message, Span<uint8>())) {
        return reject(StatHandshakeDroppedBadKey);
    }

    uint8 payload[NetWelcomePayloadBytes];
    StoreLittleEndian<uint32>(payload, localIndex);
    entry.welcome[0] = static_cast<uint8>(NetDatagramKind::Welcome);
    auto written = noise.Value().TryWriteMessage(
        Span<const uint8>(payload), Span<uint8>(entry.welcome + 1, NetWelcomeBytes - 1));
    if (!written) {
        return reject(StatHandshakeDroppedHalfOpenFull);
    }

    auto session = noise.Value().TrySplit();
    if (!session) {
        return reject(StatHandshakeDroppedHalfOpenFull);
    }

    entry.session = Move(session.Value());
    entry.localIndex = localIndex;
    const uint64 key = KeyOf(entry.ephemeral);
    if (!byEphemeral_.InsertOrAssign(key, &entry)) {
        return reject(StatHandshakeDroppedHalfOpenFull);
    }

    if (!byIndex_.InsertOrAssign(localIndex, &entry)) {
        (void)byEphemeral_.Erase(key);
        return reject(StatHandshakeDroppedHalfOpenFull);
    }

    ++pendingCount_;
    platform::MemoryCopy(reply.Data(), entry.welcome, NetWelcomeBytes);
    stats.Add(StatHandshakeWelcome);
    return NetWelcomeBytes;
}

NetHalfOpen* NetHandshakeServer::Find(uint32 localIndex) noexcept {
    NetHalfOpen* const* entry = byIndex_.Find(localIndex);
    return entry != nullptr && !(*entry)->completed ? *entry : nullptr;
}

void NetHandshakeServer::MarkCompleted(NetHalfOpen& entry) noexcept {
    entry.completed = true;
    --pendingCount_;
}

void NetHandshakeServer::Remove(NetHalfOpen& entry) noexcept {
    (void)byEphemeral_.Erase(KeyOf(entry.ephemeral));
    (void)byIndex_.Erase(entry.localIndex);
    pendingCount_ -= entry.completed ? 0 : 1;
}

void NetHandshakeServer::Update(uint64 nowNs) noexcept {
    usize expired = 0;
    while (expired < entries_.Size() && nowNs >= entries_[expired]->startNs + limits_.halfOpenNs) {
        Remove(*entries_[expired]);
        ++expired;
    }

    if (expired != 0) {
        (void)entries_.TryRemoveAt(0, expired);
    }

    if (nowNs >= cookieKeyNs_ + CookieKeyLifetimeNs) {
        // 난수를 얻지 못하면 지금 비밀을 더 쓰고 다음에 다시 시도한다.
        if (auto fresh = crypto::MacKey::TryGenerate(crypto::MacAlgorithm::HmacSha256)) {
            previousCookieKey_ = Move(cookieKey_);
            cookieKey_ = Move(fresh.Value());
            cookieKeyNs_ = nowNs;
        }
    }
}

} // namespace rocks::net
