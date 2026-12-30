#pragma once

#include <Base/Endian.h>
#include <Crypto/KeyId.h>
#include <NetBase/NetBits.h>
#include <NetTransport/NetProtocol.h>
#include <Platform/Memory.h>

namespace rocks::net {

inline constexpr uint32 NetFrameKindBits = 8;
inline constexpr uint32 NetFrameLengthBits = 16;
// 길이를 싣는 frame의 머리다.
inline constexpr usize NetFrameHeaderBytes =
    (NetFrameKindBits + NetFrameLengthBits) / NetBitsPerByte;

// 연결이 직접 처리하는 frame의 칸이다.
inline constexpr uint32 NetReceiverIndexBits = 32;
inline constexpr uint32 NetProtocolVersionBits = 32;
inline constexpr uint32 NetCloseReasonBits = 8;
inline constexpr uint32 NetCloseTextLengthBits = 8;
inline constexpr uint32 NetPingNonceBits = 64;

// 연결이 직접 처리하지 않는 frame은 길이를 싣는다. 받는 쪽이 내용을 몰라도 건너뛸 수 있다.
constexpr bool HasFrameLength(NetFrameKind kind) noexcept {
    return kind >= NetFrameKind::Message;
}

inline constexpr usize NetCookieBytes = 16;
inline constexpr usize NetKeyIdBytes = 16;
// 응답이 어느 Hello의 것인지 알리는 e의 앞부분이다.
inline constexpr usize NetHelloEchoBytes = 8;

// Hello: 종류 1, version LE32, serverKeyId 16, cookie 16, e 32 ‖ tag 16, 끝까지 0.
inline constexpr usize NetHelloVersionOffset = 1;
inline constexpr usize NetHelloKeyIdOffset = 5;
inline constexpr usize NetHelloCookieOffset = NetHelloKeyIdOffset + NetKeyIdBytes;
inline constexpr usize NetHelloMessageOffset = NetHelloCookieOffset + NetCookieBytes;
inline constexpr usize NetHelloContentBytes =
    NetHelloMessageOffset + crypto::NoiseMessageOverheadBytes;

// Welcome: 종류 1, e 32 ‖ 봉인한 receiverIndex LE32 ‖ tag 16.
inline constexpr usize NetWelcomePayloadBytes = 4;
inline constexpr usize NetWelcomeBytes =
    1 + NetWelcomePayloadBytes + crypto::NoiseMessageOverheadBytes;

// CookieReply: 종류 1, cookie 16, e 앞 8.
inline constexpr usize NetCookieReplyBytes = 1 + NetCookieBytes + NetHelloEchoBytes;

// Reject: 종류 1, 사유 1, 서버 version LE32, e 앞 8.
inline constexpr usize NetRejectVersionOffset = 2;
inline constexpr usize NetRejectEchoOffset = 6;
inline constexpr usize NetRejectBytes = NetRejectEchoOffset + NetHelloEchoBytes;

// Transport 머리의 칸이다.
inline constexpr usize NetTransportIndexOffset = 1;
inline constexpr usize NetTransportCounterOffset = 5;

// handshake prologue: "rocks.channel.v1" ‖ Hello의 앞 21 byte(종류·version·serverKeyId).
inline constexpr char NetPrologueLabel[] = "rocks.channel.v1";
inline constexpr usize NetPrologueLabelBytes = sizeof(NetPrologueLabel) - 1;
inline constexpr usize NetPrologueBytes = NetPrologueLabelBytes + NetHelloCookieOffset;

inline void StoreKeyId(uint8* target, const crypto::KeyId& id) noexcept {
    StoreBigEndian<uint64>(target, id.value.high);
    StoreBigEndian<uint64>(target + sizeof(uint64), id.value.low);
}

inline crypto::KeyId LoadKeyId(const uint8* source) noexcept {
    crypto::KeyId id;
    id.value.high = LoadBigEndian<uint64>(source);
    id.value.low = LoadBigEndian<uint64>(source + sizeof(uint64));
    return id;
}

// hello는 Hello datagram이다. 앞 21 byte만 본다.
inline void MakePrologue(const uint8* hello, uint8 (&prologue)[NetPrologueBytes]) noexcept {
    platform::MemoryCopy(prologue, NetPrologueLabel, NetPrologueLabelBytes);
    platform::MemoryCopy(prologue + NetPrologueLabelBytes, hello, NetHelloCookieOffset);
}

} // namespace rocks::net
