#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Crypto/Channel.h>
#include <NetBase/NetAddress.h>
#include <NetBase/NetBitReader.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/NetStatBlock.h>
#include <NetBase/NetWatchedTime.h>
#include <NetBase/NetTick.h>
#include <NetSocket/NetSocket.h>
#include <NetTransport/NetAck.h>
#include <NetTransport/NetByteWindow.h>
#include <NetTransport/NetCapture.h>
#include <NetTransport/NetConnectionEvents.h>
#include <NetTransport/NetConnectionSettings.h>
#include <NetTransport/NetLossWindow.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetPathValidator.h>
#include <NetTransport/NetRateController.h>
#include <NetTransport/NetReliableChannel.h>
#include <NetTransport/NetRttEstimator.h>
#include <NetTransport/NetSendBudget.h>
#include <NetTransport/NetSendLedger.h>
#include <Platform/Atomics.h>

namespace rocks::net {

namespace detail {
struct NetConnectionTestAccess;
} // namespace detail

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
    ClientRejected = 4,   // 위 계층이 거절했다. 둘째 값은 frame 종류
    InvalidMessage = 5,   // 신뢰 메시지의 규칙을 어겼다
};

// 닫기 frame에 싣는 문구의 최대 byte 수다(UTF-8 경계에서 자른다).
inline constexpr usize NetMaxCloseTextBytes = 120;

// 위 계층이 받은 frame이나 메시지 하나를 어떻게 했는지다.
enum class NetFrameOutcome : uint8 {
    Accepted,
    Rejected, // 틀린 내용이다. 위반으로 센다
    // 메모리가 없어 지금은 받을 수 없다. 위반이 아니다. ACK하지 않으므로 상대가 손실로 보고 내용을
    // 다시 보낸다.
    Retry,
};

// 연결 위의 계층이다. 끝점 하나가 이 객체 하나를 모든 연결에 쓴다. WriteFrames와 WantsWholePacket
// 말고는 끝점의 Receive·Send를 부른 스레드에서 불린다. 이 안에서 NetConnection::Close는 되지만
// 끝점의 Receive·Send를 다시 부르지 않는다.
//
// WriteFrames와 WantsWholePacket은 NetJobRunner의 작업에서 불린다. 다른 스레드일 수 있고, 여러
// 연결의 것이 함께 불릴 수 있다. 그 연결의 것과 worker마다의 것만 고친다. 연결을 닫거나 끝점의
// 함수를 부르면 Fatal이다.
class NetConnectionClient {
public:
    // 연결이 직접 처리하지 않는 frame(State 이상) 하나다. Accepted가 아니면 그 패킷을 ACK하지
    // 않는다. 그 전에 처리한 frame은 되돌리지 않는다. Accepted여도 reader가 실패했으면 위반이다.
    virtual NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader&) noexcept {
        return NetFrameOutcome::Rejected;
    }

    // 보낼 frame을 packet에 채운다. 이 송신에서 더 보낼 것이 남았으면 참이다(다음 패킷으로 다시
    // 불린다). worker는 NetEndpoint::Jobs의 WorkerCount보다 작고, 같은 번호로 둘이 함께 불리지
    // 않는다.
    virtual bool WriteFrames(NetConnection&, NetPacketWriter&, uint32 /*worker*/) noexcept {
        return false;
    }

    // 한 송신의 WriteFrames가 모두 끝났다. 송신마다 한 번, 끝점의 스레드에서 불린다. 이 송신에서
    // 끝나는 연결은 이미 Closed를 알렸고, 통계는 아직 게시하지 않았다. worker마다 센 것을 여기서
    // 합친다.
    virtual void OnFramesWritten() noexcept {
    }

    // 다음 패킷에서 신뢰 메시지보다 WriteFrames를 먼저 부를지다. 빈 패킷에만 들어가는 것이 메시지에
    // 밀렸을 때 참이다. 남은 자리에는 메시지가 실린다. 언제나 참이면 메시지가 굶는다.
    virtual bool WantsWholePacket(NetConnection&) noexcept {
        return false;
    }

    // 상대가 TrySendMessage로 보낸 메시지다. 보낸 순서대로 하나도 빠짐없이 온다. message는 이
    // 호출 동안만 유효하다. Retry면 상대가 다시 보낼 때 같은 메시지가 다시 오고, 그때까지 뒤의
    // 메시지도 기다린다.
    virtual NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept {
        return NetFrameOutcome::Rejected;
    }

    // 보낸 메시지를 상대가 받아 처리했다. sequence는 TrySendMessage가 돌려준 값이고 보낸 순서로
    // 온다(뒤의 것이 먼저 도착해도 앞의 것을 기다린다). 연결이 끊기면 불리지 않는다.
    virtual void OnMessageDelivered(NetConnection&, uint32) noexcept {
    }

    // 항목이 든 패킷의 도착·손실이다. 자기가 적은 항목만 온다. 종류 15는 연결이 쓰므로 적지 않는다.
    virtual void OnPacketFate(NetConnection&, const NetPacketFate&) noexcept {
    }

    // 상태가 바뀐 직후다. Closed면 이 함수가 끝난 뒤 연결이 없어진다. 사유는 CloseReason에 있다.
    virtual void OnStateChanged(NetConnection&, NetConnectionState) noexcept {
    }

    // 수신이 unstableAfterMs 넘게 끊겼거나 다시 이어졌다(게임의 "연결 불안정" 표시용).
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

    // 서버가 받은 연결인지다.
    bool IsAccepted() const noexcept {
        return accepted_;
    }

    // 닫기를 시작한다. 이어지는 송신 세 번에 Close frame을 싣고 닫힌다. Connecting이면 바로 닫힌다.
    // 이미 닫는 중이면 아무것도 하지 않는다. WriteFrames 안에서 부르면 Fatal이다.
    void Close(NetCloseReason reason, StringView text = {}) noexcept;

    // 신뢰 메시지를 보낸다. 상대는 보낸 순서대로 OnMessage를 받는다. 내용은 복사한다. 순번을
    // 돌려준다. 이어지는 Send부터 예산에 맞춰 나간다.
    //   auto sequence = connection.TrySendMessage(writer.View());
    //   auto joined = connection.TrySendMessage(request.View(), {.isSecret = true}); // 토큰이 든
    //   것
    // 오류: 열린 연결이 아니면 NotReady, 비었거나 설정의 maxMessageBytes보다 크면 InvalidArgument,
    // 대기 상한을 넘으면 CapacityExceeded(연결은 ReliableOverflow로 닫힌다), OutOfMemory.
    Result<uint32> TrySendMessage(Span<const uint8> message,
                                  const NetMessageOptions& options = {}) noexcept;

    // OnMessage가 지금 받은 메시지를 상대가 비밀로 표시했는지다. 그 호출 안에서만 뜻이 있다. 비밀인
    // 종류를 아는 계층이 견줘 어긋나면 Rejected로 답한다: 표시가 없으면 내 캡처에 비밀이 남고,
    // 없어도 될 표시가 있으면 상대가 제 행동을 캡처에서 숨긴 것이다.
    bool IsMessageSecret() const noexcept {
        return reliable_.IsReadySecret();
    }

    // 상대를 들인 뒤에 부른다. 그 앞에 받은 패킷은 상대가 비밀을 표시했는지 믿을 수 없으므로 캡처가
    // 모든 메시지의 내용을 지운다. 부르면 다음 패킷부터 표시된 것만 지운다.
    void KeepCapturedMessages() noexcept {
        keepsCapturedMessages_ = true;
    }

    // 미룰 수 있는 큰 메시지를 넣기 전에 묻는다. now보다 크면 넣지 말고 앞의 것이 도착하기를
    // 기다린다. 메시지를 보낼 수 없는 연결(열리지 않았거나 닫는 중)이면 둘 다 0이다.
    //   if (writer.View().Size() > connection.MessageRoom().now) { return; } // 다음 송신에 다시
    NetMessageRoom MessageRoom() const noexcept;

    // 위 계층이 받은 frame의 일부가 규칙에 어긋났음을 센다. 나머지는 쓸 수 있을 때 Rejected 대신
    // 부른다. Rejected는 패킷을 ACK하지 않으므로 상대가 같은 신뢰 항목을 다시 보내고 또 위반이
    // 된다. 한도를 넘으면 ProtocolViolation으로 닫는다. detail은 frame 종류다. 콜백 안에서 불러도
    // 된다.
    void ReportClientViolation(uint32 detail) noexcept {
        ReportViolation(NetViolation::ClientRejected, detail);
    }

    // 다음에 보낼 패킷의 번호다. NetPacketFate::number가 이보다 작으면 지금보다 전에 보낸 것이다.
    uint64 NextPacketNumber() const noexcept {
        return nextNumber_.Load<platform::MemoryOrder::Acquire>();
    }

    // 상대가 보낼 수 있는 메시지의 최대 크기와, 순서를 기다리며 붙잡아 둘 메시지 수를 바꾼다.
    // 넘으면 위반이다. 신원을 확인하기 전에는 작게 두어 상대가 쓰게 하는 메모리를 줄인다.
    void SetReceiveLimits(usize maxMessageBytes, uint32 maxHeldMessages) noexcept {
        reliable_.SetReceiveLimits(maxMessageBytes, maxHeldMessages);
    }

    const NetReliableChannel& Messages() const noexcept {
        return reliable_;
    }

    // 송신 속도의 상한(byte/s)을 바꾸고 거기서 다시 시작한다. 설정의 하한과 상한 사이로 자른다.
    // 연결이 열리기 전에 불러도 된다.
    void SetMaxSendRate(uint32 bytesPerSecond) noexcept;

    uint32 MaxSendRate() const noexcept {
        return maximumRate_;
    }

    // 지금 송신 속도의 한도(byte/s)다. 손실과 지연에 따라 바뀐다.
    uint32 SendRate() const noexcept {
        return rate_.BytesPerSecond();
    }

    // 보낸 메시지가 모두 도착하면 닫는다. 까닭을 자세히 적은 메시지를 보내고 끊을 때 쓴다. 2초 안에
    // 도착하지 않으면 그대로 닫는다. 부른 뒤에는 TrySendMessage가 NotReady다.
    void CloseAfterMessages(NetCloseReason reason, StringView text = {}) noexcept;

    // 이 연결에만 있는 값이다. 양쪽이 같다. 열리기 전에는 0이다. 승인 토큰을 연결에 묶을 때 쓴다.
    Span<const uint8> HandshakeHash() const noexcept {
        return Span<const uint8>(session_.handshakeHash);
    }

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

    // 최근 1초에 주고받은 datagram byte다.
    uint64 SentBytesPerSecond(uint64 nowNs) const noexcept {
        return sentWindow_.BytesPerSecond(nowNs);
    }

    uint64 ReceivedBytesPerSecond(uint64 nowNs) const noexcept {
        return receivedWindow_.BytesPerSecond(nowNs);
    }

    // 지난 Send에서 대역이 모자라 보낼 것을 남겼는지다.
    bool IsSendLimited() const noexcept {
        return sendLimited_;
    }

    bool IsUnstable() const noexcept {
        return unstable_;
    }

    // 연결이 열린 시각이다. 열리기 전에는 만든 시각이다.
    uint64 StartNs() const noexcept {
        return startNs_;
    }

    // 같은 때를 끝점의 지켜본 시계로 적은 것이다(NetEndpoint::Watched). 상대의 답을 기다리는 시한은
    // 이것으로 잰다.
    NetWatchedTime StartedAt() const noexcept {
        return startedAt_;
    }

    // 마지막 패킷의 받은 시각이다(소켓에서 읽은 때이거나, 그보다 앞서 도착한 때). 연결을 닫을지는
    // 이것이 아니라 SilenceNs로 정한다.
    uint64 LastReceiveNs() const noexcept {
        return lastReceiveNs_;
    }

    // 아무것도 받지 못한 채 지켜본 시간이다. 이쪽이 멈춰 있던 시간은 거의 세지 않는다: 갱신 한 번에
    // 1초까지만 세고, 그 뒤에 한 번 더 읽어 봐도 받은 것이 없을 때 더한다. 그래서 갱신 하나만큼
    // 늦다. timeout과 불안정 표시가 이것을 쓴다(Docs/Design/GameNetworking 3.9절).
    uint64 SilenceNs() const noexcept {
        return silenceNs_;
    }

    // 수신 없음 timeout을 바꾼다. 맵을 로드하는 상대에게 더 긴 값을 준다. 0이면 끈다.
    void SetTimeout(uint32 timeoutMs) noexcept {
        settings_.timeoutMs = timeoutMs;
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

    // 이제부터 보내는 패킷의 쪽지가 쓰는 이름 표다(7.66절). World를 바꾸면 새 표를 준다. 이미 뜬
    // 패킷은 그때의 표를 계속 가리킨다. null이면 표가 없다.
    // 앞의 표로 적어 넣은 메시지는 이제부터 순번과 크기만 남긴다. 같은 표를 다시 주면 아무 일도
    // 없다.
    void SetCaptureNames(const SharedPtr<const NetCaptureNames>& names) noexcept {
        if (names.Get() != captureNames_.Get()) {
            captureNames_ = names;
            reliable_.RetireNotes();
        }
    }

    // TrySendMessage에 쪽지를 함께 줄지다(net.capture.notes). ring이 꺼져 있어도 참일 수 있다.
    // 메시지는 넣은 뒤 오래 기다리므로 그사이 캡처를 시작할 수 있다.
    bool WantsMessageNotes() const noexcept {
        return settings_.captureNotes;
    }

    NetCaptureRing& Capture() noexcept {
        return capture_;
    }

    const NetCaptureRing& Capture() const noexcept {
        return capture_;
    }

    // 짧은 동안 많은 객체가 이 연결의 범위에 들고 났음을 이벤트 이력에 적는다. 다른 사건을 밀어내지
    // 않게 할 빈도는 부르는 쪽이 정한다.
    void NoteScopeChange(uint32 entered, uint32 left) noexcept {
        AddEvent(NetConnectionEventKind::ScopeChanged, entered, left);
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
    friend class NetLaneKeepAlive;
    friend struct detail::NetConnectionTestAccess;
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
    // 여는 응답을 receiveNs에 받아 nowNs에 처리한다. startedAt은 그때의 지켜본 시각이다.
    void AttachSession(crypto::ChannelSession session, uint32 remoteIndex, uint64 receiveNs,
                       uint64 nowNs, NetWatchedTime startedAt) noexcept;

    // 받은 datagram 하나를 body에 연다. 성공하면 평문 길이를 bodyBytes에 쓴다.
    OpenResult OpenDatagram(Span<const uint8> datagram, NetStatBlock& lane, Span<uint8> body,
                            usize& bodyBytes) noexcept;
    // 초당 한도를 센다. 열기에 성공한 것만 넘긴다(위조한 것이 남의 한도를 채우지 못한다). 거짓이면
    // 버린다. 한도는 도착한 시각으로 잰다: 멈춘 동안 고르게 온 것은 몰려 온 것이 아니다.
    bool AdmitReceive(usize datagramBytes, uint64 receiveNs, uint64 nowNs) noexcept;
    // 열린 패킷 하나를 처리한다. 번호 순서로 불린다.
    void ProcessPacket(const NetReceivedPacket& packet, uint64 nowNs, NetTick tick) noexcept;
    static bool IsBodyAckEliciting(Span<const uint8> body) noexcept;
    bool ReadBody(Span<const uint8> body, uint64 receiveNs, bool& eliciting) noexcept;
    bool HandleControlFrame(const NetFrameView& frame, uint64 receiveNs) noexcept;
    bool HandleMessage(Span<const uint8> content) noexcept;
    // 다른 주소에서 온 유효한 패킷이다. 확인을 시작하거나 이어 간다.
    void CountRetry() noexcept;
    void ObserveAddress(const NetReceivedPacket& packet) noexcept;
    void MoveTo(const NetAddress& address) noexcept;
    bool HandleAck(const NetAckFrame& frame, uint64 receiveNs) noexcept;
    bool HandleClose(const NetFrameView& frame) noexcept;

    // 이쪽이 멈췄다 풀렸다. 앞에 보낸 것은 재지 않고, 다음 ACK로 상대에게 알린다(7.54절).
    void NoteStall() noexcept;
    // 재는 구간을 새로 시작한다. 표본 없이 거듭되면 그만둔다.
    void StartMeasuring(bool keepsConfirmations) noexcept;
    // 새로 확인된 것이 있는 지금의 속도와 회선의 상태를 적는다.
    void NoteProgress() noexcept;
    // 상대가 멈춰 소식이 없던 동안 낮춘 속도를 적어 둔 것으로 되돌린다.
    void RestoreRate() noexcept;
    void NoteRateChange(NetRateChange change, uint32 before) noexcept;
    NetRateSample MakeRateSample(uint64 nowNs) const noexcept;

    // 앞 갱신에서 재어 둔 시간을 침묵에 더하고, 그 뒤로 지난 시간을 새로 재어 둔다. 받은 것이
    // 있으면 0에서 다시 시작한다.
    void WatchSilence(uint64 nowNs) noexcept;
    // 시간이 지나 생기는 일이다: 손실 시한, timeout, 불안정, 통계. readThroughNs까지 온 것은 모두
    // 처리했다. 손실은 그때를 기준으로 정한다: 그 뒤에 온 ACK가 아직 소켓에 있을 수 있다.
    void UpdateTime(uint64 nowNs, uint64 readThroughNs, NetTick tick) noexcept;
    // 이번 송신의 패킷을 모두 만들어 봉인한 채 둔다. 작업에서 불리므로 이 연결의 것만 고친다.
    // 끝점이 연결 순으로 소켓에 낸다. isDetailed면 봉인의 시간을 가끔 잰다.
    void BuildPackets(uint32 worker, bool isDetailed) noexcept;
    // 패킷 하나를 만든다. 보낼 것이 없으면 거짓이다. more는 이어서 더 만들 것이 있는지다.
    bool BuildPacket(uint32 worker, bool isDetailed, bool& more) noexcept;
    // 경로를 확인하는 패킷(Ping이나 그 답) 하나를 만든다. 없으면 거짓이다.
    bool BuildPathPacket(bool isDetailed) noexcept;
    struct SealOptions {
        bool hasAck = false;
        bool eliciting = false;
        // 거짓이면 장부에 적지 않는다.
        bool shouldRecord = true;
        bool isDetailed = false;
        bool hasNotes = false; // notes_가 이 패킷의 것이다
    };
    // 다음에 봉인할 datagram의 자리다.
    Span<uint8> NextDatagram() noexcept;
    // NextDatagram에 채운 본문을 봉인하고 적는다. 실패하면 연결을 끝내기로 하고 거짓이다.
    bool SealPacket(const NetPacketWriter& packet, const NetAddress& target,
                    const SealOptions& options) noexcept;
    // 멈춘 게임 스레드를 대신해 수신 lane이 송신 문을 쥐고 부른다. 봉인기, 다음 번호, 보낸 수만
    // 만진다. Ping 하나를 datagram에 봉인하고 그 길이를 돌려준다. 봉인할 수 없으면 0이다.
    usize SealLanePing(uint32 remoteIndex, Span<uint8> datagram) noexcept;
    // 문을 쥔 게임 스레드가 lane이 낸 수를 통계와 이벤트로 거두고 돌려준다. stallNs는 멈춘
    // 시간이다.
    uint32 CollectLanePings(uint64 nowNs, uint64 stallNs) noexcept;
    // 신뢰 메시지와 위 계층의 frame을 쓴다. 더 보낼 것이 남았으면 참이다.
    bool WriteContent(NetPacketWriter& packet, uint32 worker) noexcept;
    // 이번 송신이 끝났다. 예산 때문에 남긴 것을 센다.
    void FinishSend() noexcept;
    void UpdateRate(uint64 nowNs) noexcept;
    void ResetRate(uint64 nowNs) noexcept;
    // 그것만으로는 패킷을 보낼 까닭이 되지 않는 frame을 몇 개 썼는지 돌려준다.
    uint32 WriteControlFrames(NetPacketWriter& packet, uint64 nowNs) noexcept;
    void WriteClose(NetPacketWriter& packet) noexcept;
    void PublishGauges(uint64 nowNs) noexcept;

    void OnPacketFate(const NetPacketFate& fate) noexcept override;
    void SetState(NetConnectionState state) noexcept;
    // UTF-8이 아니면 비우고 제어 문자는 공백으로 바꾼다.
    void StoreCloseText(StringView text) noexcept;
    void FinishClose() noexcept;
    // Close를 더 보내지 않고 끝내기로 적는다. 닫는 중이었으면 까닭은 그대로다. 남은 항목의 결말과
    // 알림은 끝점이 이 송신의 끝에서 연결 순으로 한다(FinishClose).
    void FinishLater(NetCloseReason reason) noexcept;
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
    bool accepted_ = false;

    UniquePtr<NetHandshakeClient> handshake_; // Connecting인 동안만 있다
    crypto::ChannelSession session_;
    // 다음에 봉인할 번호다. 봉인기는 송신 문을 쥐고만 보므로 문 밖에서는 이것을 읽는다.
    platform::Atomic<uint64> nextNumber_{0};
    uint32 lanePingCount_ = 0; // lane이 내고 아직 거두지 않은 수다. 송신 문이 지킨다
    bool isKept_ = false;      // lane이 보는 목록에 있다. 게임 스레드의 것이다
    NetReceiveHistory history_;
    NetSendLedger ledger_;
    NetRttEstimator rtt_;
    NetLossWindow loss_;
    NetByteWindow sentWindow_;
    NetByteWindow receivedWindow_;
    NetReliableChannel reliable_;
    NetRateController rate_;
    NetSendBudget budget_;
    NetPathValidator candidate_;
    NetStatBlock stats_;
    NetConnectionEventLog events_;
    NetCaptureRing capture_;
    SharedPtr<const NetCaptureNames> captureNames_;
    NetPacketNotes notes_;               // 만드는 중인 패킷의 것
    bool writesNotes_ = false;           // 송신을 시작할 때 정한다
    bool keepsCapturedMessages_ = false; // KeepCapturedMessages
    Array<NetReceivedPacket*> queue_;    // 끝점의 pool에서 빌린 것

    // 봉인했고 아직 소켓에 내지 않은 것이다.
    struct SealedDatagram {
        NetSendDatagram datagram;
        uint64 number = 0;
    };

    Array<SealedDatagram> sealed_; // 한 번의 송신이 만드는 만큼 미리 잡는다
    Array<uint8> sealedBytes_;
    uint32 sealedCount_ = 0;
    // 작업이 잰 것이다. 끝점이 연결 순으로 모은다. 재지 않았으면 0이다.
    uint64 sealSampleNs_ = 0;
    uint64 buildNs_ = 0;
    NetJobClaim claim_; // 이 연결의 패킷을 만드는 작업이다

    // 지금 처리의 시각과 tick이다. 도착 시각이 아니다: 시한과 경계와 이벤트는 이것으로 적고, 도착
    // 시각은 재는 데만 쓴다(7.52절). 뒤로 가지 않는다.
    uint64 nowNs_ = 0;
    NetTick tick_;
    uint64 startNs_ = 0;
    NetWatchedTime watched_; // 지금 처리의 지켜본 시각이다. 끝점이 nowNs_와 함께 정한다
    NetWatchedTime startedAt_;
    NetWatchedTime closeStart_; // 남은 메시지를 다 보내고 닫기를 기다리기 시작한 때
    uint64 lastReceiveNs_ = 0;
    uint64 lastSendNs_ = 0;
    uint64 pongNonce_ = 0;
    NetAddress pongAddress_;    // Ping이 온 주소
    NetAddress receiveAddress_; // 지금 처리하는 패킷이 온 주소
    uint64 violationStartNs_ = 0;
    uint64 receiveWindowNs_ = 0;
    uint64 silenceNs_ = 0;
    uint64 unreadNs_ = 0;  // 지났으나 그 뒤로 아직 읽어 보지 않아 침묵에 더하지 않은 시간
    uint64 watchedNs_ = 0; // 마지막 갱신의 시각
    bool heard_ = false;   // 그 뒤로 받은 것이 있다
    uint64 unstableSecondsCounted_ = 0;
    uint32 violationCount_ = 0;
    uint32 windowPackets_ = 0;
    uint32 windowBytes_ = 0;
    uint32 limitedSeconds_ = 0;
    uint32 lossRun_ = 0;
    uint32 retryRun_ = 0; // 이어서 받지 못한 패킷이다
    uint32 closeSends_ = 0;
    uint32 cryptoSamples_ = 0;
    uint32 maximumRate_ = 0;
    uint32 provenRate_ = 0;          // 마지막으로 새로 확인된 것이 있던 때의 속도
    uint32 startsWithoutSample_ = 0; // 표본 없이 이어서 시작한 재는 구간의 수
    uint8 peerStallCount_ = 0;       // 상대의 마지막 ACK가 알린 횟수
    bool wasCongested_ = false;      // 마지막으로 새로 확인된 것이 있던 때 회선이 막혀 있었다
    bool windowLimited_ = false;
    bool peerConfirmed_ = false; // 상대가 내 receiverIndex를 안다(클라이언트가 Open을 멈춘다)
    bool hasPong_ = false;
    bool sendLimited_ = false;
    bool closeAfterMessages_ = false;
    bool hasCloseStart_ = false;
    bool hasUnsent_ = false; // 위 계층이 더 보낼 것이 있다고 했다
    bool recordsFull_ = false;
    bool unstable_ = false;
    bool closedByPeer_ = false;
    bool dropping_ = false;    // 닫느라 남은 항목을 놓는 중이다. 손실이 아니다
    bool isFinishing_ = false; // 이 송신의 끝에서 끝난다. 더 만들지 않는다
    NetCloseReason closeReason_ = NetCloseReason::None;
    NetRejectReason rejectReason_ = NetRejectReason::None;
    uint8 closeTextBytes_ = 0;
    char closeText_[NetMaxCloseTextBytes] = {};
};

} // namespace rocks::net
