#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Crypto/Channel.h>
#include <NetSession/NetSessionMessages.h>
#include <NetTransport/NetProtocol.h>

// 연결 없이 묻는 서버 상태다(Docs/Design/GameNetworking 5.9절). 운영 감시, 서버 목록, LAN 찾기,
// 개발용 키 받기가 이 질의 하나를 쓴다. 인증되지 않은 정보다.
namespace rocks::net {

inline constexpr uint8 NetStatusQueryKind = 32;
inline constexpr uint8 NetStatusReplyKind = 33;
inline constexpr uint8 NetStatusFormatVersion = 1;
// 질의는 언제나 이 길이다. 응답이 질의보다 길 수 없어 남의 주소로 위조해도 증폭되지 않는다.
inline constexpr usize NetStatusQueryBytes = NetMaxDatagramBytes;

inline constexpr usize NetMaxServerNameBytes = 64;
// 속성 전체의 key와 value를 더한 크기다. 접속 옵션의 상한보다 작다.
inline constexpr usize NetMaxServerAttributesBytes = 512;

struct NetServerStatus {
    // 서버를 띄울 때마다 달라지는 난수다. 여러 망으로 온 같은 서버의 답을 합친다.
    uint64 instance = 0;
    // 이 넷이 자기 것과 다르면 붙을 수 없다.
    uint32 protocolVersion = NetProtocolVersion;
    NetSessionHash schemaHash;
    NetSessionHash contentHash;
    crypto::ChannelPublicKey publicKey;
    uint16 tickRate = 0;
    // 승인을 기다리는 접속자까지다.
    uint32 players = 0;
    uint32 maxPlayers = 0;
    bool requiresPassword = false;
    // 글은 빌린다. 읽은 상태에서는 받은 datagram을 가리킨다.
    StringView name;
    StringView worldName;
    StringView buildId;
    // 게임이 정한 값이다(모드, 지역, 언어).
    NetSessionOptions attributes;
};

// 질의를 buffer(NetStatusQueryBytes 이상)에 쓰고 길이를 돌려준다. nonce는 물을 때마다 새 난수다.
// 오류: buffer가 작으면 CapacityExceeded.
ROCKS_NETSESSION_API Result<usize> TryWriteStatusQuery(uint64 nonce, Span<uint8> buffer) noexcept;

// 응답을 쓴다. 오류: 글이나 속성이 상한을 넘거나 규칙(IsNetSessionText)에 어긋나면
// InvalidArgument, buffer가 작으면 CapacityExceeded. NetMaxDatagramBytes면 언제나 들어간다.
ROCKS_NETSESSION_API Result<usize> TryWriteStatusReply(uint64 nonce, const NetServerStatus& status,
                                                       Span<uint8> buffer) noexcept;

// 아래는 받은 datagram을 읽는다. 형식이 틀리면 거짓이고 결과의 값은 뜻이 없다.
ROCKS_NETSESSION_API bool ReadStatusQuery(Span<const uint8> datagram, uint64& nonce) noexcept;
ROCKS_NETSESSION_API bool ReadStatusReply(Span<const uint8> datagram, uint64& nonce,
                                          NetServerStatus& status) noexcept;

} // namespace rocks::net
