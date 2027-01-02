#pragma once

#include <Base/Types.h>
#include <Crypto/Channel.h>

// 전송 계층의 wire 상수다(Docs/Design/GameNetworking 3.2·3.5·5.8절).
namespace rocks::net {

// handshake의 version 칸과 Open frame에 싣는다. 다르면 붙지 않는다. 이 파일의 값, 접속
// 메시지(NetSession)와 복제 frame(NetReplication)의 형식 가운데 무엇이든 바꾸면 올린다.
inline constexpr uint32 NetProtocolVersion = 8;

// UDP payload 상한이다. IPv6 최소 MTU 안이라 조각나지 않는다.
inline constexpr usize NetMaxDatagramBytes = 1200;

// 첫 byte인 datagram 종류다. 16 이상은 연결에 속하지 않는 상태 질의의 것이다.
enum class NetDatagramKind : uint8 {
    Hello = 1,
    Welcome = 2,
    CookieReply = 3,
    Transport = 4,
    Reject = 5,
};

// 이 값부터는 끝점이 읽지 않고 NetRawDatagramHandler로 넘긴다.
inline constexpr uint8 NetFirstRawDatagramKind = 16;

// Transport 머리: 종류 1, receiverIndex LE32, counter LE64. 봉인의 AD다.
inline constexpr usize NetTransportHeaderBytes = 13;
inline constexpr usize NetMaxBodyBytes =
    NetMaxDatagramBytes - NetTransportHeaderBytes - crypto::DatagramTagBytes;

// 평문 본문을 이루는 frame의 종류다. 0은 본문 끝까지 이어지는 padding이다.
enum class NetFrameKind : uint8 {
    Padding = 0,
    Ack = 1,
    Open = 2,
    Close = 3,
    Ping = 4,
    Pong = 5,
    Message = 6,
    State = 7,
    Input = 8,
    Clock = 9,
    Datagram = 10,
    Tokens = 11,
    Debug = 12,
    Rpc = 13,
};

inline constexpr uint8 NetFrameKindCount = 14;

// Ping과 Pong의 내용이다. 0인 Ping은 Pong을 부르지 않고 ACK만 부른다.
inline constexpr uint32 NetPingNonceBits = 64;

// UDP와 IP 머리의 크기다. 대역을 셀 때 더한다.
inline constexpr usize NetIpv4OverheadBytes = 28;
inline constexpr usize NetIpv6OverheadBytes = 48;

// 로그와 보고에 쓰는 snake_case 이름이다. 모르는 값은 "unknown"이다.
ROCKS_NETTRANSPORT_API const char* NetFrameKindName(NetFrameKind kind) noexcept;

// 상대에게 ACK를 바라는 frame인지다. ACK와 닫기만 든 패킷에 ACK로 답하면 두 쪽이 끝없이
// 주고받는다.
constexpr bool IsAckEliciting(NetFrameKind kind) noexcept {
    return kind != NetFrameKind::Padding && kind != NetFrameKind::Ack &&
           kind != NetFrameKind::Close;
}

// 연결을 닫은 까닭이다. Close frame에 싣는다. 값을 바꾸면 NetProtocolVersion을 올린다.
enum class NetCloseReason : uint8 {
    None = 0,
    Quit = 1,
    Timeout = 2,
    ProtocolMismatch = 3,
    SchemaMismatch = 4,
    ContentMismatch = 5,
    AuthFailed = 6,
    AuthTimeout = 7,
    ServerFull = 8,
    Rejected = 9,
    Kicked = 10,
    Banned = 11,
    ProtocolViolation = 12,
    Flood = 13,
    ReliableOverflow = 14,
    RpcValidationFailed = 15,
    RpcFlood = 16,
    ServerShutdown = 17,
    Travel = 18,
    Superseded = 19,
    InternalError = 20,
    JoinTimeout = 21,
    // 서버가 시작해도 된다고 했지만 클라이언트가 시한 안에 시작하지 못했다.
    StartTimeout = 22,
};

inline constexpr uint8 NetCloseReasonCount = 23;

// 로그와 통계에 쓰는 snake_case 이름이다. 모르는 값은 "unknown"이다.
ROCKS_NETTRANSPORT_API const char* NetCloseReasonName(NetCloseReason reason) noexcept;

// 운영자나 플레이어가 고른 것이 아니라 무언가 잘못돼 끝난 사유인지다. 이벤트 이력과 캡처를 남긴다.
constexpr bool IsAbnormalClose(NetCloseReason reason) noexcept {
    switch (reason) {
    case NetCloseReason::Timeout:
    case NetCloseReason::ProtocolViolation:
    case NetCloseReason::Flood:
    case NetCloseReason::ReliableOverflow:
    case NetCloseReason::RpcValidationFailed:
    case NetCloseReason::RpcFlood:
    case NetCloseReason::InternalError:
    case NetCloseReason::StartTimeout:
        return true;
    default:
        return false;
    }
}

// handshake를 평문으로 거절한 까닭이다. 인증되지 않은 값이라 표시에만 쓴다.
enum class NetRejectReason : uint8 {
    None = 0,
    VersionMismatch = 1,
    UnknownServerKey = 2,
};

} // namespace rocks::net
