#include "NetHandshakeClient.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

#include "NetWire.h"

namespace rocks::net {
namespace {

constexpr uint64 HelloFirstIntervalNs = 250'000'000;

} // namespace

Result<void> NetHandshakeClient::TryStart(const crypto::ChannelPublicKey& serverKey,
                                          uint64 nowNs) noexcept {
    platform::MemoryZero(hello_, sizeof(hello_));
    hello_[0] = static_cast<uint8>(NetDatagramKind::Hello);
    StoreLittleEndian<uint32>(hello_ + NetHelloVersionOffset, NetProtocolVersion);
    StoreKeyId(hello_ + NetHelloKeyIdOffset, serverKey.id);
    uint8 prologue[NetPrologueBytes];
    MakePrologue(hello_, prologue);
    auto noise = crypto::NoiseHandshake::TryCreateInitiator(serverKey, Span<const uint8>(prologue));
    if (!noise) {
        return Result<void>::Failure(noise.Error());
    }

    noise_ = Move(noise.Value());
    auto written =
        noise_.TryWriteMessage(Span<const uint8>(), Span<uint8>(hello_ + NetHelloMessageOffset,
                                                                crypto::NoiseMessageOverheadBytes));
    if (!written) {
        return Result<void>::Failure(written.Error());
    }

    serverKey_ = serverKey;
    startNs_ = nowNs;
    nextSendNs_ = nowNs;
    intervalNs_ = HelloFirstIntervalNs;
    return Result<void>::Success();
}

Span<const uint8> NetHandshakeClient::TakeHello(uint64 nowNs) noexcept {
    ++sentCount_;
    firstSendNs_ = math::Min(firstSendNs_, nowNs);
    nextSendNs_ = nowNs + intervalNs_;
    intervalNs_ *= 2;
    return Span<const uint8>(hello_);
}

bool NetHandshakeClient::IsEchoOfHello(const uint8* echo) const noexcept {
    return platform::MemoryEquals(echo, hello_ + NetHelloMessageOffset, NetHelloEchoBytes);
}

bool NetHandshakeClient::AcceptCookie(Span<const uint8> datagram, uint64 nowNs) noexcept {
    if (datagram.Size() != NetCookieReplyBytes ||
        !IsEchoOfHello(datagram.Data() + 1 + NetCookieBytes)) {
        return false;
    }

    platform::MemoryCopy(hello_ + NetHelloCookieOffset, datagram.Data() + 1, NetCookieBytes);
    nextSendNs_ = nowNs;
    return true;
}

bool NetHandshakeClient::AcceptReject(Span<const uint8> datagram) noexcept {
    if (datagram.Size() != NetRejectBytes ||
        !IsEchoOfHello(datagram.Data() + NetRejectEchoOffset)) {
        return false;
    }

    const uint8 reason = datagram[1];
    if (reason != static_cast<uint8>(NetRejectReason::VersionMismatch) &&
        reason != static_cast<uint8>(NetRejectReason::UnknownServerKey)) {
        return false;
    }

    rejectReason_ = static_cast<NetRejectReason>(reason);
    rejectVersion_ = LoadLittleEndian<uint32>(datagram.Data() + NetRejectVersionOffset);
    return true;
}

bool NetHandshakeClient::TryRestart(uint64 nowNs) noexcept {
    NetHandshakeClient next;
    if (hasRestarted_ || !next.TryStart(serverKey_, nowNs)) {
        return false;
    }

    next.sentCount_ = sentCount_;
    next.hasRestarted_ = true;
    *this = Move(next);
    return true;
}

Result<crypto::ChannelSession> NetHandshakeClient::TryAcceptWelcome(Span<const uint8> datagram,
                                                                    uint32& remoteIndex) noexcept {
    if (datagram.Size() != NetWelcomeBytes) {
        return Result<crypto::ChannelSession>::Failure(ErrorCode::AuthenticationFailed);
    }

    uint8 payload[NetWelcomePayloadBytes];
    auto read = noise_.TryReadMessage(Span<const uint8>(datagram.Data() + 1, datagram.Size() - 1),
                                      Span<uint8>(payload));
    if (!read) {
        return Result<crypto::ChannelSession>::Failure(read.Error());
    }

    remoteIndex = LoadLittleEndian<uint32>(payload);
    return noise_.TrySplit();
}

} // namespace rocks::net
