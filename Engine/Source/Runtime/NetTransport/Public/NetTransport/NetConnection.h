#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Crypto/Channel.h>
#include <NetBase/NetAddress.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetStatBlock.h>
#include <NetBase/NetTick.h>
#include <NetTransport/NetAck.h>
#include <NetTransport/NetCapture.h>
#include <NetTransport/NetConnectionEvents.h>
#include <NetTransport/NetConnectionSettings.h>
#include <NetTransport/NetLossWindow.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetPath.h>
#include <NetTransport/NetRttEstimator.h>
#include <NetTransport/NetSendLedger.h>

namespace rocks::net {

class NetConnection;
class NetHandshakeClient;
struct NetFrameView;
struct NetReceivedPacket;

enum class NetConnectionState : uint8 {
    Connecting, // 클라이언트가 응답을 기다린다
    Open,
    Closing, // Close를 보내는 중이다. 받지 않는다
    Closed,  // 끝났다. 곧 없어진다
};

// 위반의 종류다(NetConnectionEventKind::Violation의 첫 값).
enum class NetViolation : uint8 {
    MalformedFrame = 0,   // 읽을 수 없는 frame. 둘째 값은 frame 종류
    UnknownFrame = 1,     // 모르는 종류
    InvalidAck = 2,       // 보내지 않은 번호를 받았다고 한다
    ProtocolMismatch = 3, // Open frame의 프로토콜 번호나 receiverIndex가 틀리다
    ClientRejected = 4,   // NetConnectionClient가 거절했다. 둘째 값은 frame 종류
};

// 닫기 frame에 싣는 문구의 최대 byte 수다(UTF-8 경계에서 자른다).
inline constexpr usize NetMaxCloseTextBytes = 120;

// 연결 위의 계층이다. 끝점 하나가 이 객체 하나를 모든 연결에 쓴다. 모든 함수는 끝점의
// Receive·Send를 부른 스레드에서 불린다. 이 안에서 NetConnection::Close는 되지만 끝점의
// Receive·Send를 다시 부르지 않는다.
class NetConnectionClient {
public:
    // 연결이 직접 처리하지 않는 frame(Message 이상) 하나다. 거짓이면 위반으로 세고 그 패킷을
    // ACK하지 않는다. 그 전에 처리한 frame은 되돌리지 않는다.
    virtual bool OnFrame(NetConnection&, NetFrameKind, NetBitReader&) noexcept {
        return false;
    }

    // 보낼 frame을 packet에 채운다. 이 송신에서 더 보낼 것이 남았으면 참이다(다음 패킷으로 다시
    // 불린다).
    virtual bool WriteFrames(NetConnection&, NetPacketWriter&) noexcept {
        return false;
    }

    // 항목이 든 패킷의 도착·손실이다.
    virtual void OnPacketFate(NetConnection&, const NetPacketFate&) noexcept {
    }

    // 상태가 바뀐 직후다. Closed면 이 함수가 끝난 뒤 연결이 없어진다. 사유는 CloseReason에 있다.
    virtual void OnStateChanged(NetConnection&, NetConnectionState) noexcept {
    }

    // 수신이 unstableAfterNs 넘게 끊겼거나 다시 이어졌다(게임의 "연결 불안정" 표시용).
    virtual void OnStabilityChanged(NetConnection&, bool) noexcept {
    }

protected:
    ~NetConnectionClient() = default;
};

// 상대 하나와의 연결이다(Docs/Design/GameNetworking 3장). NetEndpoint가 만들고 없앤다. 봉인·열기,
// 패킷 번호와 ACK, 손실 판정, keep-alive·timeout·닫기를 맡고, 게임 내용은 NetConnectionClient가
// 채운다.
//
// 끝점과 같은 스레드에서만 쓴다. 포인터는 Closed를 알린 뒤 끝점의 Receive·Send가 돌아올 때까지
// 유효하다.
class ROCKS_NETTRANSPORT_API NetConnection final : private NetPacketFateSink {
public:
    ~NetConnection() noexcept;

    NetConnection(const NetConnection&) = delete;
    NetConnection& operator=(const NetConnection&) = delete;

    // 끝점 안에서 겹치지 않는 표시 번호다(1부터).
    uint32 Id() const noexcept {
        return id_;
    }

    NetConnectionState State() const noexcept {
        return state_;
    }

    const NetAddress& RemoteAddress() const noexcept {
        return remote_;
    }

    NetPathKind PathKind() const noexcept {
        return path_;
    }

    // 서버가 받은 연결인지다.
    bool IsAccepted() const noexcept {
        return accepted_;
    }

    // 닫기를 시작한다. 이어지는 송신 세 번에 Close frame을 싣고 닫힌다. Connecting이면 바로 닫힌다.
    // 이미 닫는 중이면 아무것도 하지 않는다.
    void Close(NetCloseReason reason, StringView text = {}) noexcept;

    NetCloseReason CloseReason() const noexcept {
        return closeReason_;
    }

    StringView CloseText() const noexcept {
        return StringView(closeText_, closeTextBytes_);
    }

    // 상대가 먼저 닫았는지다.
    bool IsClosedByPeer() const noexcept {
        return closedByPeer_;
    }

    // Connecting이 Timeout으로 닫혔을 때 서버가 평문으로 알린 거절 사유다. 인증되지 않은
    // 값이므로 표시에만 쓴다.
    NetRejectReason RejectReason() const noexcept {
        return rejectReason_;
    }

    const NetRttEstimator& Rtt() const noexcept {
        return rtt_;
    }

    double LossPercent(uint64 nowNs) const noexcept {
        return loss_.Percent(nowNs, NetLossWindow::ShortBuckets);
    }

    bool IsUnstable() const noexcept {
        return unstable_;
    }

    // 연결이 열린 시각이다. 열리기 전에는 만든 시각이다.
    uint64 StartNs() const noexcept {
        return startNs_;
    }

    uint64 LastReceiveNs() const noexcept {
        return lastReceiveNs_;
    }

    // 수신 없음 timeout을 바꾼다. 맵을 로드하는 상대에게 더 긴 값을 준다. 0이면 끈다.
    void SetTimeout(uint64 timeoutNs) noexcept {
        settings_.timeoutNs = timeoutNs;
    }

    NetStatBlock& Stats() noexcept {
        return stats_;
    }

    const NetStatBlock& Stats() const noexcept {
        return stats_;
    }

    const NetConnectionEventLog& Events() const noexcept {
        return events_;
    }

    NetCaptureRing& Capture() noexcept {
        return capture_;
    }

    const NetCaptureRing& Capture() const noexcept {
        return capture_;
    }

    const NetConnectionSettings& Settings() const noexcept {
        return settings_;
    }

    // 위 계층이 붙이는 값이다. 연결은 읽지 않는다.
    void SetUserData(void* data) noexcept {
        userData_ = data;
    }

    void* UserData() const noexcept {
        return userData_;
    }

private:
    friend class NetEndpoint;
    // UniquePtr가 비공개 생성자를 부르게 하는 열쇠다.
    struct ConstructionKey {};

public:
    NetConnection(ConstructionKey, uint32 id, const NetConnectionSettings& settings,
                  NetConnectionClient& client) noexcept;

private:
    enum class OpenResult : uint8 {
        Accepted,
        Rejected
    };

    Result<void> TryInitialize() noexcept;
    void AttachSession(crypto::ChannelSession session, uint32 remoteIndex, uint64 nowNs) noexcept;

    // 받은 datagram 하나를 body에 연다. 성공하면 평문 길이를 bodyBytes에 쓴다.
    OpenResult OpenDatagram(Span<const uint8> datagram, uint64 nowNs, NetStatBlock& lane,
                            Span<uint8> body, usize& bodyBytes) noexcept;
    // 초당 한도를 센다. 열기에 성공한 것만 넘긴다(위조한 것이 남의 한도를 채우지 못한다). 거짓이면
    // 버린다.
    bool AdmitReceive(usize datagramBytes, uint64 nowNs) noexcept;
    // 열린 패킷 하나를 처리한다. 번호 순서로 불린다.
    void ProcessPacket(const NetReceivedPacket& packet, NetTick tick) noexcept;
    bool ReadBody(Span<const uint8> body, uint64 receiveNs, bool& eliciting) noexcept;
    bool HandleControlFrame(const NetFrameView& frame, uint64 receiveNs) noexcept;
    bool HandleAck(const NetAckFrame& frame, uint64 receiveNs) noexcept;
    bool HandleClose(const NetFrameView& frame) noexcept;

    // 시간이 지나 생기는 일이다: 손실 시한, timeout, 불안정, 통계.
    void UpdateTime(uint64 nowNs, NetTick tick) noexcept;
    // 패킷 하나를 datagram에 만들고 길이를 돌려준다. 보낼 것이 없으면 0이다. more는 이어서 더 만들
    // 것이 있는지다.
    usize BuildPacket(uint64 nowNs, NetTick tick, NetStatBlock& lane, Span<uint8> datagram,
                      bool& more) noexcept;
    // 그것만으로는 패킷을 보낼 까닭이 되지 않는 frame을 몇 개 썼는지 돌려준다.
    uint32 WriteControlFrames(NetPacketWriter& packet, uint64 nowNs) noexcept;
    void WriteClose(NetPacketWriter& packet) noexcept;
    void PublishGauges(uint64 nowNs) noexcept;

    void OnPacketFate(const NetPacketFate& fate) noexcept override;
    void SetState(NetConnectionState state) noexcept;
    // UTF-8이 아니면 비우고 제어 문자는 공백으로 바꾼다.
    void StoreCloseText(StringView text) noexcept;
    void FinishClose() noexcept;
    // 더 보낼 수 없어 Close 없이 끝낸다.
    void Abandon() noexcept;
    void ReportViolation(NetViolation violation, uint32 detail) noexcept;
    void AddEvent(NetConnectionEventKind kind, uint32 first = 0, uint32 second = 0) noexcept;

    NetConnectionSettings settings_;
    NetConnectionClient* client_;
    void* userData_ = nullptr;
    uint32 id_;
    uint32 localIndex_ = 0;
    uint32 remoteIndex_ = 0;
    NetAddress remote_;
    NetConnectionState state_ = NetConnectionState::Connecting;
    NetPathKind path_ = NetPathKind::Direct;
    bool accepted_ = false;

    UniquePtr<NetHandshakeClient> handshake_; // Connecting인 동안만 있다
    crypto::ChannelSession session_;
    NetReceiveHistory history_;
    NetSendLedger ledger_;
    NetRttEstimator rtt_;
    NetLossWindow loss_;
    NetStatBlock stats_;
    NetConnectionEventLog events_;
    NetCaptureRing capture_;
    Array<NetReceivedPacket*> queue_; // 끝점의 pool에서 빌린 것

    uint64 nowNs_ = 0; // 지금 처리의 시각과 tick. 이벤트에 적는다
    NetTick tick_;
    uint64 startNs_ = 0;
    uint64 lastReceiveNs_ = 0;
    uint64 lastSendNs_ = 0;
    uint64 pongNonce_ = 0;
    uint64 violationStartNs_ = 0;
    uint64 receiveWindowNs_ = 0;
    uint64 unstableSinceNs_ = 0;
    uint64 unstableSecondsCounted_ = 0;
    uint32 violationCount_ = 0;
    uint32 windowPackets_ = 0;
    uint32 windowBytes_ = 0;
    uint32 limitedSeconds_ = 0;
    uint32 lossRun_ = 0;
    uint32 closeSends_ = 0;
    uint32 cryptoSamples_ = 0;
    bool windowLimited_ = false;
    bool peerConfirmed_ = false; // 상대가 내 receiverIndex를 안다(클라이언트가 Open을 멈춘다)
    bool hasPong_ = false;
    bool recordsFull_ = false;
    bool unstable_ = false;
    bool closedByPeer_ = false;
    bool dropping_ = false; // 닫느라 남은 항목을 놓는 중이다. 손실이 아니다
    NetCloseReason closeReason_ = NetCloseReason::None;
    NetRejectReason rejectReason_ = NetRejectReason::None;
    uint8 closeTextBytes_ = 0;
    char closeText_[NetMaxCloseTextBytes] = {};
};

} // namespace rocks::net
