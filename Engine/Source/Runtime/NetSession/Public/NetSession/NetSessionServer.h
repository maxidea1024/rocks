#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <NetBase/NetMemory.h>
#include <NetSession/NetAuthProvider.h>
#include <NetSession/NetSchemaExchange.h>
#include <NetSession/NetServerStatus.h>
#include <NetSession/NetSessionMessages.h>
#include <NetTransport/NetEndpoint.h>
#include <NetTransport/NetPrefixLimiter.h>

namespace rocks::net {

// 세션의 수와 시간 한도다(Docs/Design/GameNetworking 5.1·5.2절).
struct NetSessionLimits {
    // 정원이다(net.session.max_players). 승인을 기다리는 연결도 센다.
    uint32 maxPlayers = 16;
    // 접속 요청을 기다리거나 거절을 받는 중인 연결 수다(net.session.max_pending). 넘으면 오래된
    // 것부터 닫는다.
    uint32 maxPending = 64;
    // 연결이 열린 뒤 접속 요청이 다 올 때까지다(net.session.join_timeout).
    uint32 joinTimeoutMs = 5'000;
    // 승인 결과를 기다리는 시간이다(net.session.auth_timeout).
    uint32 authTimeoutMs = 5'000;
    // 월드를 로드하는 상대에게 주는 수신 없음 timeout이다(net.conn.load_timeout). 연결의
    // timeout이 0(끔)이면 쓰지 않는다.
    uint32 loadTimeoutMs = 60'000;
};

// 연결 없이 온 상태 질의에 답하는 한도다(Docs/Design/GameNetworking 5.9절).
struct NetStatusQueryLimits {
    // 주소 prefix(IPv4 /32, IPv6 /64)마다 초당 답하는 수와 몰아서 답하는 수다.
    uint32 prefixPerSecond = 5;
    uint32 prefixBurst = 10;
    // 서버 전체가 초당 답하는 수다.
    uint32 perSecond = 200;
};

struct NetSessionServerDesc {
    // serverKey가 있어야 한다. maxConnections가 정원 + 2 × 참가 전 한도보다 작으면 그만큼 늘린다.
    NetEndpointDesc endpoint;
    NetSessionLimits limits;
    // 접속하는 쪽의 값과 같아야 한다.
    NetSessionHash schemaHash;
    // 접속하는 쪽의 값과 같고 0이 아니어야 한다. 0은 콘텐츠를 견줄 수 없다는 뜻이다.
    NetSessionHash contentHash;
    // 콘텐츠가 다를 때 까닭을 적는 데만 쓴다. 모르면 비워 둔다.
    NetContentSummary content;
    // 콘텐츠가 다르거나 견줄 수 없어도 받는다(net.dev.skip_content_check). 다른 상대를 받으면
    // 경고한다. 배포 빌드에서는 켜지 않는다.
    bool skipContentCheck = false;
    // 접속한 쪽이 처음 로드할 월드다.
    StringView worldName;
    StringView worldOptions;
    uint16 tickRate = 60;
    uint8 sendInterval = 1;
    // 접속하는 쪽에 알릴 NetCheck…의 합이다(NetJoinAccepted::stateChecks).
    uint8 stateChecks = 0;
    // 거절할 때 무엇이 다른지 알려 준다. 배포 빌드에서는 끈다.
    bool describeMismatch = false;
    // 있어야 한다. 확인하지 않으려면 NetAuthNone을 준다. 세션보다 오래 산다.
    NetAuthProvider* auth = nullptr;
    // 서버 목록과 LAN 찾기에 보이는 이름과 빌드다.
    StringView serverName;
    StringView buildId;
    // 상태 질의에 답하고 LAN에서 찾히는지다(net.server.status_query).
    bool answersStatusQueries = true;
    NetStatusQueryLimits queryLimits;
};

enum class NetPlayerState : uint8 {
    Joining,   // 접속 요청을 기다린다
    Verifying, // 승인을 기다린다
    Loading,   // 받아들였고 월드를 로드한다
    Ready,     // 로드했다. 복제를 받는다
    Playing,   // 처음 상태를 다 받았다
    // 타입이 달라 거절했고, 어느 것이 다른지 답하려고 상대의 목록을 기다린다. 짧은 시한이 있다.
    WaitingSchemaList,
    Rejected, // 거절했고 곧 닫힌다
};

ROCKS_NETSESSION_API const char* NetPlayerStateName(NetPlayerState state) noexcept;

// 서버가 본 접속자 하나다. 연결 하나와 짝이다.
class ROCKS_NETSESSION_API NetSessionPlayer {
public:
    // 연결의 표시 번호와 같다.
    uint32 Id() const noexcept {
        return id_;
    }

    NetPlayerState State() const noexcept {
        return state_;
    }

    // 받아들인 뒤인지다.
    bool HasJoined() const noexcept {
        return state_ == NetPlayerState::Loading || state_ == NetPlayerState::Ready ||
               state_ == NetPlayerState::Playing;
    }

    // OnPlayerLeft가 끝날 때까지 유효하다.
    NetConnection& Connection() const noexcept {
        return *connection_;
    }

    // 승인이 준 이름이고, 없으면 요청의 이름이다.
    StringView Name() const noexcept {
        return identity_.displayName.IsEmpty() ? request_.playerName : identity_.displayName.View();
    }

    // 확인된 계정이다. 확인하지 않는 방식이면 비어 있다.
    StringView Account() const noexcept {
        return identity_.account.View();
    }

    // NetAuthAdmin·NetAuthDeveloper다.
    uint32 AuthFlags() const noexcept {
        return identity_.flags;
    }

    // 접속 요청이다. token은 승인이 끝난 뒤 비어 있다.
    const NetJoinRequest& Request() const noexcept {
        return request_;
    }

    // 위 계층이 붙이는 값이다. 세션은 읽지 않는다.
    void SetUserData(void* data) noexcept {
        userData_ = data;
    }

    void* UserData() const noexcept {
        return userData_;
    }

    // 필터에 줄 이 접속자의 값이다(NetGame의 NetHost::SetFilterData). 세션은 읽지 않는다. 접속이
    // 끝날 때까지 남는다.
    void SetFilterData(uint32 data) noexcept {
        filterData_ = data;
    }

    uint32 FilterData() const noexcept {
        return filterData_;
    }

private:
    friend class NetSessionServer;

    NetConnection* connection_ = nullptr;
    void* userData_ = nullptr;
    uint32 filterData_ = 0;
    uint32 id_ = 0;
    NetPlayerState state_ = NetPlayerState::Joining;
    // 로그와 통계의 것이다. 시한은 아래의 지켜본 시각으로 잰다(NetEndpoint::Watched).
    uint64 openNs_ = 0;
    uint64 verifyNs_ = 0;
    NetWatchedTime openedAt_;
    NetWatchedTime verifyingAt_;
    uint32 timeoutMs_ = 0;
    uint64 authRequest_ = 0;                    // 결과를 기다리는 동안만 0이 아니다
    Array<uint8> requestBytes_{NetAllocator()}; // request_가 가리킨다
    NetJoinRequest request_;
    NetAuthResult identity_;
    // WaitingSchemaList인 동안만 쓴다. listedAt_은 기다리기 시작했거나 마지막 메시지를 받은 때다.
    NetWatchedTime listedAt_;
    NetSchemaList schemaList_;
    uint8 resumeToken_[NetResumeTokenBytes] = {};
};

// 세션 위의 계층이다. 모든 함수는 세션의 Receive·Send를 부른 스레드에서 불린다. 이 안에서
// NetConnection::Close는 되지만 세션의 Receive·Send를 다시 부르지 않는다.
class NetSessionServerHandler {
public:
    // 신원까지 확인된 접속을 게임 규칙으로 허락할지다. 실패면 Rejected로 거절하고 reason을
    // 플레이어에게 보낸다.
    virtual Result<void> ApproveJoin(NetSessionPlayer&, StringBuilderBase&) noexcept {
        return Result<void>::Success();
    }

    // 상태 질의에 답하려 한다. 세션이 아는 값은 채워져 있다. 게임은 이름을 바꾸거나 속성을 더한다.
    // 넣은 글은 다음 Receive까지 유효해야 한다. 자주 불릴 수 있으므로 짧게 끝낸다.
    virtual void DescribeServer(NetServerStatus&) noexcept {
    }

    // 타입이 달라 거절한 접속자의 목록이 다 왔다. 다른 타입을 diff에 적으면 상대에게 보내고 닫는다.
    // 넣은 이름은 이 함수가 끝난 뒤에도 다음 Receive까지 유효해야 한다. 실패면 답 없이 닫는다.
    // describeMismatch를 켠 서버에서만 불린다. 승인되지 않은 상대가 시키는 일이므로 짧게 끝낸다.
    virtual Result<void> DescribeSchemaDiff(NetSessionPlayer&, const NetSchemaList&,
                                            NetSchemaDiff&) noexcept {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 월드를 로드했다. 처음 상태를 다 보내면 TryStartPlayer를 부른다.
    virtual void OnPlayerReady(NetSessionPlayer&) noexcept {
    }

    // 받아들인 접속자의 연결이 닫혔다. 까닭은 Connection().CloseReason()이다.
    // Connection().IsClosedByPeer()가 참이면 상대가 고른 값이므로 추방 같은 판단에 쓰지 않는다. 이
    // 함수가 끝나면 player가 없어진다.
    virtual void OnPlayerLeft(NetSessionPlayer&) noexcept {
    }

    // 아래는 Ready와 Playing인 접속자의 것이고 뜻은 NetConnectionClient와 같다. OnMessage의 첫
    // byte는 NetFirstClientMessageKind 이상이다. 그 아래 종류는 세션이 쓰므로 보내지 않는다.
    // OnMessageDelivered는 세션이 보낸 메시지의 순번으로도 불린다.
    virtual NetFrameOutcome OnFrame(NetSessionPlayer&, NetFrameKind, NetBitReader&) noexcept {
        return NetFrameOutcome::Rejected;
    }

    virtual bool WriteFrames(NetSessionPlayer&, NetPacketWriter&, uint32 /*worker*/) noexcept {
        return false;
    }

    // NetConnectionClient::OnFramesWritten과 같다. 접속자가 없어도 불린다.
    virtual void OnFramesWritten() noexcept {
    }

    // NetConnectionClient::WantsWholePacket과 같다.
    virtual bool WantsWholePacket(NetSessionPlayer&) noexcept {
        return false;
    }

    virtual NetFrameOutcome OnMessage(NetSessionPlayer&, Span<const uint8>) noexcept {
        return NetFrameOutcome::Rejected;
    }

    virtual void OnMessageDelivered(NetSessionPlayer&, uint32) noexcept {
    }

    virtual void OnPacketFate(NetSessionPlayer&, const NetPacketFate&) noexcept {
    }

    // 받은 것이 잠시 끊겼거나 다시 이어졌다.
    virtual void OnStabilityChanged(NetSessionPlayer&, bool) noexcept {
    }

protected:
    ~NetSessionServerHandler() = default;
};

// 접속을 받아 검증하고 참가시키는 서버 쪽 세션이다(Docs/Design/GameNetworking 5장). 끝점을
// 소유한다. World와 게임 규칙은 NetSessionServerHandler 뒤에 있다.
//
// 사용 예:
//   NetAuthNone auth;
//   NetSessionServerDesc desc;
//   ApplyNetSessionSettings(desc);
//   desc.endpoint.serverKey = Move(key);
//   desc.endpoint.socket.port = 7777;
//   desc.worldName = "Arena";
//   desc.auth = &auth;
//   NetSessionServer session;
//   if (auto ready = session.TryInitialize(Move(desc), game); !ready) { return ready; }
//   for (;;) {                      // tick마다
//       if (!session.Receive(tick)) { break; }
//       Simulate();
//       if (!session.Send(tick)) { break; }
//   }
//
// 한 스레드에서 쓴다. 소멸하면 접속자를 알림 없이 없앤다. 알리려면 CloseAll 뒤 Send를 세 번
// 부른다.
class ROCKS_NETSESSION_API NetSessionServer final : private NetConnectionClient,
                                                    private NetAuthSink,
                                                    private NetRawDatagramHandler {
public:
    NetSessionServer() noexcept;
    ~NetSessionServer() noexcept;

    NetSessionServer(const NetSessionServer&) = delete;
    NetSessionServer& operator=(const NetSessionServer&) = delete;

    // 한 번만 부른다. handler는 세션보다 오래 산다. 오류: 서버 키나 auth가 없거나 정원, 참가 전
    // 한도, tick rate, 송신 간격, 질의 한도가 0이거나 글이 규칙에 어긋나면 InvalidArgument, 그 밖은
    // NetEndpoint::TryInitialize와 같다.
    Result<void> TryInitialize(NetSessionServerDesc desc,
                               NetSessionServerHandler& handler) noexcept;

    // NetEndpoint의 같은 이름 함수와 같다.
    Result<uint32> Receive(NetTick tick) noexcept;
    Result<uint32> Send(NetTick tick) noexcept;

    // 앞으로 참가할 쪽이 로드할 월드를 바꾼다. 오류: 글이 규칙에 어긋나면 InvalidArgument, 이미
    // 받아들인 접속자가 있으면 Busy, OutOfMemory.
    Result<void> TrySetWorld(StringView name, StringView options) noexcept;

    uint32 WorldNumber() const noexcept {
        return worldNumber_;
    }

    // 이 뒤로 받아들이는 접속자는 이 해시와 같아야 한다. 신원을 확인하는 중인 접속자도 든다. 이미
    // 참가한 접속자는 그대로다.
    void SetSchemaHash(const NetSessionHash& hash) noexcept {
        schemaHash_ = hash;
    }

    const NetSessionHash& SchemaHash() const noexcept {
        return schemaHash_;
    }

    const NetSessionHash& ContentHash() const noexcept {
        return contentHash_;
    }

    // 처음 상태를 다 보냈다. 상대가 플레이어를 시작한다. hasPlayerState는 그 상태에 이 플레이어의
    // PlayerState가 있는지다. 오류: Ready가 아니면 NotReady, 그 밖은
    // NetConnection::TrySendMessage와 같다.
    Result<void> TryStartPlayer(NetSessionPlayer& player, bool hasPlayerState) noexcept;

    void CloseAll(NetCloseReason reason, StringView text = {}) noexcept {
        endpoint_.CloseAll(reason, text);
    }

    // 표시 번호로 찾는다. 참가하기 전의 접속자도 찾는다. 없으면 null이다.
    NetSessionPlayer* FindPlayer(uint32 id) noexcept;

    // visitor는 void(NetSessionPlayer&) noexcept다. 참가하기 전의 접속자도 온다.
    template <class Visitor>
    void ForEachPlayer(Visitor&& visitor) noexcept {
        for (UniquePtr<NetSessionPlayer>& player : players_) {
            if (player->connection_ != nullptr) {
                visitor(*player);
            }
        }
    }

    // 정원에서 찬 자리 수다. 승인을 기다리는 접속자도 센다.
    uint32 SeatCount() const noexcept;

    // 서버를 띄울 때마다 새로 뽑는 수다(NetServerStatus::instance). 초기화한 뒤에 부른다.
    uint64 Instance() const noexcept {
        return instance_;
    }

    const NetSessionLimits& Limits() const noexcept {
        return limits_;
    }

    NetEndpoint& Endpoint() noexcept {
        return endpoint_;
    }

private:
    NetFrameOutcome OnFrame(NetConnection& connection, NetFrameKind kind,
                            NetBitReader& reader) noexcept override;
    bool WriteFrames(NetConnection& connection, NetPacketWriter& packet,
                     uint32 worker) noexcept override;
    void OnFramesWritten() noexcept override;
    bool WantsWholePacket(NetConnection& connection) noexcept override;
    NetFrameOutcome OnMessage(NetConnection& connection,
                              Span<const uint8> message) noexcept override;
    void OnMessageDelivered(NetConnection& connection, uint32 sequence) noexcept override;
    void OnPacketFate(NetConnection& connection, const NetPacketFate& fate) noexcept override;
    void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override;
    void OnStabilityChanged(NetConnection& connection, bool unstable) noexcept override;
    void OnVerified(uint64 request, Result<NetAuthResult> result) noexcept override;
    bool OnRawDatagram(NetEndpoint& endpoint, const NetAddress& address, Span<const uint8> datagram,
                       uint64 receiveTimeNs) noexcept override;

    void AddPlayer(NetConnection& connection) noexcept;
    void RemovePlayer(NetConnection& connection) noexcept;
    // 승인 결과를 기다리고 있으면 기다리지 않는다고 알린다.
    void CancelVerification(NetSessionPlayer& player) noexcept;
    // 참가하지 못한 연결이 많으면 거절한 것과 오래된 것부터 닫는다.
    void LimitPending() noexcept;
    bool HandleJoinRequest(NetSessionPlayer& player, Span<const uint8> message) noexcept;
    bool HandleWorldReady(NetSessionPlayer& player, Span<const uint8> message) noexcept;
    bool HandleSchemaList(NetSessionPlayer& player, Span<const uint8> message) noexcept;
    void AnswerSchemaList(NetSessionPlayer& player) noexcept;
    // 다른 빌드의 접속자면 거절하고 true다.
    bool RejectsBuild(NetSessionPlayer& player) noexcept;
    void ApprovePlayer(NetSessionPlayer& player) noexcept;
    void AcceptPlayer(NetSessionPlayer& player) noexcept;
    // asksForTypes면 닫지 않고 상대의 타입 목록을 기다린다.
    void RejectPlayer(NetSessionPlayer& player, NetCloseReason reason, StringView text = {},
                      StringView detail = {}, bool asksForTypes = false) noexcept;
    // 두 쪽의 콘텐츠가 어떻게 다른지 적는다.
    void DescribeContent(const NetJoinRequest& request, StringBuilderBase& out) const noexcept;
    void UpdateTimeouts() noexcept;

    NetEndpoint endpoint_;
    NetSessionServerHandler* handler_ = nullptr;
    NetAuthProvider* auth_ = nullptr;
    NetSessionLimits limits_;
    NetSessionHash schemaHash_;
    NetSessionHash contentHash_;
    NetContentSummary content_;
    String worldName_{NetAllocator()};
    String worldOptions_{NetAllocator()};
    String serverName_{NetAllocator()};
    String buildId_{NetAllocator()};
    NetPrefixLimiter queryLimiter_;
    NetTokenBucket queryBudget_;
    NetStatusQueryLimits queryLimits_;
    uint64 instance_ = 0;
    bool statusErrorLogged_ = false;
    uint32 worldNumber_ = 0;
    uint16 tickRate_ = 0;
    uint8 sendInterval_ = 1;
    uint8 stateChecks_ = 0;
    bool describeMismatch_ = false;
    bool skipContentCheck_ = false;
    NetTick tick_;
    uint64 nextAuthRequest_ = 1;
    // 접속한 차례다. 연결이 닫힌 것은 Send의 끝에서 뺀다.
    Array<UniquePtr<NetSessionPlayer>> players_{NetAllocator()};
};

} // namespace rocks::net
