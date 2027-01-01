#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Crypto/Channel.h>
#include <NetBase/NetMemory.h>
#include <NetSession/NetAuthProvider.h>
#include <NetSession/NetSchemaExchange.h>
#include <NetSession/NetSessionMessages.h>
#include <NetTransport/NetEndpoint.h>

namespace rocks::net {

struct NetSessionClientDesc {
    // serverKey는 비워 둔다(받는 쪽만 쓴다).
    NetEndpointDesc endpoint;
    NetAddress address;
    crypto::ChannelPublicKey serverPublicKey;
    // 글과 byte는 TryConnect 동안만 유효하면 된다.
    NetJoinRequest request;
    // 서버 비밀번호다. 있으면 request.token은 비워 둔다. 증명은 연결이 열린 뒤 만든다. 만드는 데
    // 오래 걸리므로 같은 서버에 여럿이 붙으면 하나를 함께 가리킨다.
    SharedPtr<const NetSharedSecret> secret;
};

enum class NetSessionClientState : uint8 {
    Idle,       // TryConnect 전이다
    Connecting, // 서버의 응답을 기다린다
    Joining,    // 접속 요청의 답을 기다린다
    Loading,    // 받아들여졌다. 월드를 로드하고 TryReportWorldReady를 부른다
    Syncing,    // 처음 상태를 받는다
    Playing,
    // 타입이 달라 거절됐고, 어느 것이 다른지 서버의 답을 기다린다. 서버가 곧 닫는다.
    Rejected,
    Closed,
};

ROCKS_NETSESSION_API const char* NetSessionClientStateName(NetSessionClientState state) noexcept;

// 세션이 끝난 까닭이다. 글은 OnSessionClosed 동안만 유효하다.
struct NetSessionEnd {
    NetCloseReason reason = NetCloseReason::None;
    // 서버가 적은 글이다.
    StringView text;
    // 개발 빌드의 서버가 적은 설명이다.
    StringView detail;
    // 응답이 없어 끝났을 때 서버가 평문으로 알린 것이다. 인증되지 않았으므로 표시에만 쓴다.
    NetRejectReason handshakeReject = NetRejectReason::None;
    bool byServer = false;
    // 참가하기 전에 끝났는지다.
    bool beforeJoin = false;
};

// 세션 위의 계층이다. 규칙은 NetSessionServerHandler와 같다.
class NetSessionClientHandler {
public:
    // 서버가 받아들였다. accepted는 세션이 끝날 때까지 유효하다. 월드를 로드한 뒤
    // TryReportWorldReady를 부른다(이 안에서 불러도 된다).
    virtual void OnJoinAccepted(const NetJoinAccepted&) noexcept {
    }

    // 서버가 처음 상태를 다 보냈다. 플레이어를 시작해도 된다. 그 상태 가운데 에셋을 읽느라 아직
    // 만들지 못한 것이 있을 수 있다.
    virtual void OnPlayerStart(const NetPlayerStart&) noexcept {
    }

    virtual void OnSessionClosed(const NetSessionEnd&) noexcept {
    }

    // 타입이 달라 거절한 서버가 목록을 보내면 어느 것이 다른지 답하겠다고 한다. 이쪽이 복제하는
    // 타입을 ID 순으로 채우고 참이면 보낸다. 거짓이면 바로 닫는다. 개발 빌드의 진단이다.
    virtual bool ListSchemaTypes(Array<NetSchemaListType>&) noexcept {
        return false;
    }

    // 위의 답이다. 이 함수가 끝나면 닫히고 OnSessionClosed가 온다. diff는 이 함수 동안만 유효하다.
    virtual void OnSchemaDiff(const NetSchemaDiff&) noexcept {
    }

    // 아래는 Syncing과 Playing에서만 온다. WriteFrames는 서버가 WorldReady를 받은 것을 안 뒤부터다.
    virtual NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader&) noexcept {
        return NetFrameOutcome::Rejected;
    }

    virtual bool WriteFrames(NetConnection&, NetPacketWriter&, uint32 /*worker*/) noexcept {
        return false;
    }

    virtual NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept {
        return NetFrameOutcome::Rejected;
    }

    virtual void OnMessageDelivered(NetConnection&, uint32) noexcept {
    }

    virtual void OnPacketFate(NetConnection&, const NetPacketFate&) noexcept {
    }

    // 받은 것이 잠시 끊겼거나 다시 이어졌다. 받아들여진 뒤에만 온다.
    virtual void OnStabilityChanged(NetConnection&, bool) noexcept {
    }

protected:
    ~NetSessionClientHandler() = default;
};

// 서버 하나에 접속하는 쪽의 세션이다(Docs/Design/GameNetworking 5장). 끝점을 소유한다. 한 번의
// 접속에 쓰고 버린다.
//
// 사용 예:
//   NetSessionClientDesc desc;
//   ApplyNetTransportSettings(desc.endpoint);
//   desc.address = address;
//   desc.serverPublicKey = key;
//   desc.request.playerName = "Kim";
//   desc.request.platform = NetLocalPlatform();
//   NetSessionClient session;
//   if (auto started = session.TryConnect(Move(desc), game); !started) { return started; }
//   // frame마다 Receive와 Send를 부른다. 결과는 OnJoinAccepted나 OnSessionClosed로 온다.
//
// 한 스레드에서 쓴다. 나갈 때는 Disconnect 뒤 Closed가 될 때까지 Send를 부른다.
class ROCKS_NETSESSION_API NetSessionClient final : private NetConnectionClient {
public:
    NetSessionClient() noexcept;
    ~NetSessionClient() noexcept;

    NetSessionClient(const NetSessionClient&) = delete;
    NetSessionClient& operator=(const NetSessionClient&) = delete;

    // 접속을 시작한다. handler는 세션보다 오래 산다. 오류: 두 번째 부름이면 AlreadyExists, 요청이
    // 규칙에 어긋나거나 비밀번호와 토큰을 함께 주거나 비밀번호의 키가 비었으면 InvalidArgument, 그
    // 밖은 NetEndpoint::TryInitialize·TryConnect와 같다. 실패한 세션은 버린다.
    Result<void> TryConnect(NetSessionClientDesc desc, NetSessionClientHandler& handler) noexcept;

    // NetEndpoint의 같은 이름 함수와 같다.
    Result<uint32> Receive(NetTick tick) noexcept {
        return endpoint_.Receive(tick);
    }

    Result<uint32> Send(NetTick tick) noexcept {
        return endpoint_.Send(tick);
    }

    // 월드를 로드했다고 알린다. 오류: Loading이 아니면 NotReady, 그 밖은
    // NetConnection::TrySendMessage와 같다.
    Result<void> TryReportWorldReady() noexcept;

    // 서버에 알리고 나간다. 끝났거나 시작하지 않았으면 아무것도 하지 않는다.
    void Disconnect(NetCloseReason reason = NetCloseReason::Quit, StringView text = {}) noexcept;

    NetSessionClientState State() const noexcept {
        return state_;
    }

    // Loading부터 유효하다. 그 전에는 null이다.
    const NetJoinAccepted* Accepted() const noexcept {
        return acceptedBytes_.IsEmpty() ? nullptr : &accepted_;
    }

    // 서버와의 연결이다. 없으면 null이다.
    NetConnection* Connection() noexcept {
        return connection_;
    }

    NetEndpoint& Endpoint() noexcept {
        return endpoint_;
    }

private:
    bool ReceivesContent() const noexcept {
        return state_ == NetSessionClientState::Syncing || state_ == NetSessionClientState::Playing;
    }

    NetFrameOutcome OnFrame(NetConnection& connection, NetFrameKind kind,
                            NetBitReader& reader) noexcept override;
    bool WriteFrames(NetConnection& connection, NetPacketWriter& packet,
                     uint32 worker) noexcept override;
    NetFrameOutcome OnMessage(NetConnection& connection,
                              Span<const uint8> message) noexcept override;
    void OnMessageDelivered(NetConnection& connection, uint32 sequence) noexcept override;
    void OnPacketFate(NetConnection& connection, const NetPacketFate& fate) noexcept override;
    void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override;
    void OnStabilityChanged(NetConnection& connection, bool unstable) noexcept override;

    void SendJoinRequest(NetConnection& connection) noexcept;
    bool HandleSessionMessage(NetConnection& connection, Span<const uint8> message) noexcept;
    bool HandleRejected(NetConnection& connection, Span<const uint8> message) noexcept;
    // 보내지 못했으면 거짓이다.
    bool SendSchemaList(NetConnection& connection) noexcept;
    bool HandleSchemaDiff(NetConnection& connection, Span<const uint8> message) noexcept;
    bool HandleAccepted(NetConnection& connection, Span<const uint8> message) noexcept;
    bool HandlePlayerStart(Span<const uint8> message) noexcept;
    void HandleClosed(NetConnection& connection) noexcept;

    NetEndpoint endpoint_;
    NetSessionClientHandler* handler_ = nullptr;
    NetConnection* connection_ = nullptr;
    NetSessionClientState state_ = NetSessionClientState::Idle;
    // frame은 신뢰 메시지를 앞지를 수 있다. 서버가 아직 로드 중으로 알 때 닿으면 위반이다.
    uint32 readySequence_ = 0;
    bool readyDelivered_ = false;
    SharedPtr<const NetSharedSecret> secret_;
    Array<uint8> requestBytes_{NetAllocator()};
    Array<uint8> acceptedBytes_{NetAllocator()}; // accepted_가 가리킨다
    NetJoinAccepted accepted_;
    Array<uint8> rejectedBytes_{NetAllocator()};
};

} // namespace rocks::net
