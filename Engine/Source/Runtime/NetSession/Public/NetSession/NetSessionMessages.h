#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NetTransport/NetProtocol.h>
#include <NetTransport/NetReliableChannel.h>

// 접속 메시지다(Docs/Design/GameNetworking 5.1절). 신뢰 메시지 하나가 첫 byte에 종류를 싣는다. 모든
// 칸은 byte 단위다. 읽은 구조체의 글과 byte 범위는 받은 메시지를 가리키므로 메시지와 수명이 같다.
namespace rocks::net {

enum class NetSessionMessageKind : uint8 {
    JoinRequest = 1,
    JoinRejected = 2,
    JoinAccepted = 3,
    WorldReady = 4,
    PlayerStart = 5,
    TravelBegin = 6,
    TravelReady = 7,
    SchemaList = 8, // NetSchemaExchange.h
    SchemaDiff = 9,
};

// 이 값부터는 위 계층(복제, 셀 보고)의 종류다.
inline constexpr uint8 NetFirstClientMessageKind = 16;

// 토큰이나 증명이 든 접속 메시지인지다(Docs/Design/GameNetworking 7.64절). 비밀인지는 종류만으로
// 정한다: 보내는 쪽은 이대로 표시하고 받는 쪽은 표시가 다르면 거절한다. 위 계층의 종류와 모르는
// 종류는 거짓이다.
ROCKS_NETSESSION_API bool IsNetSecretMessageKind(uint8 kind) noexcept;

inline constexpr usize NetSessionHashBytes = 32;
inline constexpr usize NetResumeTokenBytes = 32;
inline constexpr usize NetMaxBuildIdBytes = 64;
inline constexpr usize NetMaxPlayerNameBytes = 64;
inline constexpr usize NetMaxJoinTokenBytes = 1024;
inline constexpr uint32 NetMaxSessionOptions = 16;
inline constexpr usize NetMaxSessionOptionKeyBytes = 32;
inline constexpr usize NetMaxSessionOptionValueBytes = 256;
// 모든 옵션의 key와 value를 더한 크기다.
inline constexpr usize NetMaxSessionOptionsBytes = 1536;
inline constexpr usize NetMaxWorldNameBytes = 256;
inline constexpr usize NetMaxWorldOptionsBytes = 1024;
inline constexpr usize NetMaxRejectTextBytes = 512;
inline constexpr usize NetMaxRejectDetailBytes = 1024;
// 접속 메시지 하나의 최대 크기다. 참가 전 연결은 이보다 긴 메시지를 받지 않는다.
inline constexpr usize NetMaxSessionMessageBytes = 4096;
// 참가 전 연결이 순서를 기다리며 붙잡아 두는 메시지 수다.
inline constexpr uint32 NetMaxPendingMessages = 8;

// 서버가 복제 레코드에 더 싣는 검증이다(6.38절). 서버가 정하고 세션 동안 바뀌지 않는다.
inline constexpr uint8 NetCheckRecordGuards = 1 << 0; // 레코드의 길이와 표식
inline constexpr uint8 NetCheckStateSums = 1 << 1;    // 상태의 합
inline constexpr uint8 NetStateCheckMask = NetCheckRecordGuards | NetCheckStateSums;

// schema 묶음과 콘텐츠 manifest의 BLAKE3 값이다. 같아야 붙는다.
struct NetSessionHash {
    uint8 bytes[NetSessionHashBytes] = {};

    friend bool operator==(const NetSessionHash&, const NetSessionHash&) noexcept = default;
};

// 콘텐츠 해시가 다를 때 까닭을 좁히는 값이다. 개발 빌드만 싣는다.
struct NetContentSummary {
    // 콘텐츠 해시에 든 레벨과 prefab의 수와, 그 에셋 ID만의 해시다.
    uint32 assetCount = 0;
    uint64 assetsHash = 0;

    // 에셋이 하나도 없는 콘텐츠도 해시는 0이 아니다.
    bool IsKnown() const noexcept {
        return assetsHash != 0;
    }
};

enum class NetPlatform : uint8 {
    Unknown = 0,
    Windows = 1,
    Linux = 2,
    Mac = 3,
    Android = 4,
    Ios = 5,
};

inline constexpr uint8 NetPlatformCount = 6;

ROCKS_NETSESSION_API const char* NetPlatformName(NetPlatform platform) noexcept;

// 이 실행 파일의 플랫폼이다.
ROCKS_NETSESSION_API NetPlatform NetLocalPlatform() noexcept;

struct NetSessionOption {
    StringView key;
    StringView value;
};

// 게임이 정한 이름과 값이다. 접속 옵션(팀, 캐릭터, 비공개 방 번호)과 서버 속성에 쓴다. 글을 빌린다.
class ROCKS_NETSESSION_API NetSessionOptions {
public:
    // 오류: key가 비었거나 이미 있으면 InvalidArgument, 글이 길거나 UTF-8이 아니거나 제어 문자가
    // 있어도 InvalidArgument, 개수나 합계가 넘으면 CapacityExceeded.
    Result<void> TryAdd(StringView key, StringView value) noexcept;

    // key의 값이다. 없으면 빈 글이다. 대소문자를 가린다.
    StringView Find(StringView key) const noexcept;

    Span<const NetSessionOption> View() const noexcept {
        return Span<const NetSessionOption>(options_, count_);
    }

    // key와 value를 모두 더한 크기다.
    usize ByteCount() const noexcept {
        return bytes_;
    }

private:
    NetSessionOption options_[NetMaxSessionOptions];
    uint32 count_ = 0;
    usize bytes_ = 0;
};

struct NetJoinRequest {
    // 표시와 로그에만 쓴다. 같지 않아도 붙는다.
    StringView buildId;
    StringView playerName;
    NetSessionHash schemaHash;
    NetSessionHash contentHash;
    NetContentSummary content;
    Span<const uint8> token;
    // 비었거나 NetResumeTokenBytes다.
    Span<const uint8> resumeToken;
    NetSessionOptions options;
    // 받고 싶은 속도(byte/s)다. 0이면 서버가 정한다.
    uint32 rate = 0;
    NetPlatform platform = NetPlatform::Unknown;
};

struct NetJoinRejected {
    NetCloseReason reason = NetCloseReason::None;
    // 플레이어에게 보일 수 있는 글이다.
    StringView text;
    // 개발용 설명이다. 배포 빌드의 서버는 비운다.
    StringView detail;
    // 타입의 목록(NetSchemaExchange.h)을 보내면 어느 것이 다른지 답하고 닫는다. SchemaMismatch에만
    // 쓴다.
    bool asksForTypes = false;
};

struct NetJoinAccepted {
    uint32 playerId = 0;
    uint16 tickRate = 0;
    uint32 serverTick = 0;
    // 서버가 상태를 보내는 간격(tick 수)이다.
    uint8 sendInterval = 1;
    // NetCheck…의 합이다. 읽는 쪽은 이대로 읽어야 한다.
    uint8 stateChecks = 0;
    // 서버가 이 연결에 쓸 최대 속도(byte/s)다.
    uint32 rate = 0;
    uint32 worldNumber = 0;
    StringView worldName;
    StringView worldOptions;
    // NetResumeTokenBytes다.
    Span<const uint8> resumeToken;
    bool resumed = false;
};

// 처음 상태를 다 보냈다. 플레이어를 시작해도 된다.
struct NetPlayerStart {
    uint32 worldNumber = 0;
    // 보낼 때 이 플레이어에게 PlayerState가 있었다. 받는 쪽은 그것이 올 때까지 기다린다.
    bool hasPlayerState = false;
};

// 메시지를 buffer에 쓰고 길이를 돌려준다. 오류: 상한을 넘거나 글이 UTF-8이 아니거나 제어 문자가
// 있으면 InvalidArgument, buffer가 작으면 CapacityExceeded. NetMaxSessionMessageBytes면 언제나
// 들어간다.
ROCKS_NETSESSION_API Result<usize> TryWriteJoinRequest(const NetJoinRequest& message,
                                                       Span<uint8> buffer) noexcept;
ROCKS_NETSESSION_API Result<usize> TryWriteJoinRejected(const NetJoinRejected& message,
                                                        Span<uint8> buffer) noexcept;
ROCKS_NETSESSION_API Result<usize> TryWriteJoinAccepted(const NetJoinAccepted& message,
                                                        Span<uint8> buffer) noexcept;
ROCKS_NETSESSION_API Result<usize> TryWriteWorldReady(uint32 worldNumber,
                                                      Span<uint8> buffer) noexcept;
ROCKS_NETSESSION_API Result<usize> TryWritePlayerStart(const NetPlayerStart& message,
                                                       Span<uint8> buffer) noexcept;

// 종류 byte까지 든 메시지를 읽는다. 종류가 다르거나, 잘렸거나, 남는 byte가 있거나, 값이 규칙을
// 어기면 거짓이다. 그때 target에는 일부만 채워져 있으므로 쓰지 않는다.
ROCKS_NETSESSION_API bool ReadJoinRequest(Span<const uint8> message,
                                          NetJoinRequest& target) noexcept;
ROCKS_NETSESSION_API bool ReadJoinRejected(Span<const uint8> message,
                                           NetJoinRejected& target) noexcept;
ROCKS_NETSESSION_API bool ReadJoinAccepted(Span<const uint8> message,
                                           NetJoinAccepted& target) noexcept;
ROCKS_NETSESSION_API bool ReadWorldReady(Span<const uint8> message, uint32& worldNumber) noexcept;
ROCKS_NETSESSION_API bool ReadPlayerStart(Span<const uint8> message,
                                          NetPlayerStart& target) noexcept;

// UTF-8이고 제어 문자가 없고 maxBytes 이하인지다. 상대가 고른 글이 로그 줄을 나누지 못하게 한다.
ROCKS_NETSESSION_API bool IsNetSessionText(StringView text, usize maxBytes) noexcept;

} // namespace rocks::net
