#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Crypto/Channel.h>
#include <NetBase/NetJobRunner.h>
#include <NetBase/NetStageClock.h>
#include <NetBase/NetStatPublisher.h>
#include <NetBase/NetWatchedTime.h>
#include <NetSocket/NetSocket.h>
#include <NetTransport/NetConnection.h>
#include <NetTransport/NetHandshakeLimits.h>

namespace rocks::net {

class NetHandshakeServer;
class NetLaneKeepAlive;
class NetReceiveLane;
struct NetLaneKeepAliveReport;

// 끝점이 소켓을 읽는 길이다(Docs/Design/GameNetworking 7.52절). datagram을 처리하는 코드는 어느
// 것이든 같다.
enum class NetReceiveMode : uint8 {
    // Receive가 소켓에서 바로 읽는다.
    Inline,
    // 전용 스레드가 읽어 줄에 넣고 Receive가 꺼낸다. 도착 시각이 정확하고, Receive가 늦어도 줄만큼
    // 더 견딘다.
    Lane,
    // Receive가 먼저 읽어 줄에 넣고 이어서 꺼낸다. 줄을 지나는 길을 스레드 없이 시험한다.
    Stepped
};

struct NetEndpointDesc {
    NetSocketDesc socket;
    NetConnectionSettings connection;
    NetStatPublisherDesc stats;
    // 있으면 연결을 받는다. 비었으면 TryConnect만 된다.
    crypto::ChannelServerKey serverKey;
    NetHandshakeLimits handshake;
    // 동시에 열어 두는 연결 수다. 넘으면 ServerFull로 닫는다.
    uint32 maxConnections = 128;
    NetReceiveMode receiveMode = NetReceiveMode::Inline;
    // 줄에 담는 datagram 수다(Inline이 아닐 때). 2의 거듭제곱으로 올린다. 하나가
    // NetMaxDatagramBytes다.
    uint32 receiveQueueCapacity = 4096;
    // Lane으로 받는 서버의 게임 스레드가 stallPingMs 동안 보내지 않으면 읽는 스레드가 그 간격으로
    // keep-alive를 보낸다(7.53절). 0이면 InvalidArgument다. 멈춘 지 stallLimitMs가 지나면 그만둔다.
    // 0이면 보내지 않는다(net.conn.stall_limit).
    uint32 stallPingMs = 250;
    uint32 stallLimitMs = 60'000;
    // 로그에 주소를 가려서 적는다(net.log.mask_address).
    bool maskAddresses = true;
};

// 끝난 연결의 요약과 이벤트 이력이다. 연결이 없어진 뒤에도 진단이 본다.
struct NetClosedConnection {
    uint32 id = 0;
    NetAddress address;
    uint64 startNs = 0;
    uint64 endNs = 0;
    uint64 sentPackets = 0;
    uint64 receivedPackets = 0;
    uint64 sentBytes = 0;
    uint64 receivedBytes = 0;
    uint64 lostPackets = 0;
    double rttMs = 0.0;
    NetCloseReason reason = NetCloseReason::None;
    bool closedByPeer = false;
    NetConnectionEventLog events;
};

inline constexpr uint32 NetClosedConnectionHistory = 32;

class NetEndpoint;

// 연결이 없어지기 직전에 알림을 받는다. 진단 도구가 캡처를 남기는 데 쓴다.
class NetEndpointObserver {
public:
    virtual void OnConnectionClosed(NetEndpoint& endpoint, NetConnection& connection) noexcept = 0;

protected:
    ~NetEndpointObserver() = default;
};

// 연결에 속하지 않는 datagram(종류 NetFirstRawDatagramKind 이상)을 받는다. 상태 질의가 쓴다.
// 내용은 인증되지 않았다.
class NetRawDatagramHandler {
public:
    // datagram은 비어 있지 않고 이 호출 동안만 유효하다. Receive 안에서 불린다. 이 안에서
    // TrySendRaw는 된다. 모르는 종류면 거짓을 돌려준다(net.socket.unknown_type으로 센다).
    virtual bool OnRawDatagram(NetEndpoint& endpoint, const NetAddress& address,
                               Span<const uint8> datagram, uint64 receiveTimeNs) noexcept = 0;

protected:
    ~NetRawDatagramHandler() = default;
};

// 소켓 하나와 그 위의 연결들이다(Docs/Design/GameNetworking 3.3절). handshake, 연결 조회, 송수신
// 묶음, 닫힌 연결 정리를 맡는다. 게임 서버·클라이언트와 매치메이킹이 이것을 갖는다.
//
// 사용 예(서버):
//   NetEndpointDesc desc;
//   desc.socket.port = 7777;
//   desc.serverKey = Move(key);
//   NetEndpoint endpoint;
//   if (auto ready = endpoint.TryInitialize(Move(desc), session); !ready) { return ready; }
//   for (;;) {                       // tick마다
//       if (auto received = endpoint.Receive(tick); !received) { break; }
//       Simulate();
//       if (auto sent = endpoint.Send(tick); !sent) { break; }
//   }
//
// 사용 예(클라이언트):
//   auto connection = endpoint.TryConnect(address, serverPublicKey);
//
// 모든 함수는 한 스레드에서 부른다. 연 스레드에서 없앤다(수신 lane이 있는데 다른 스레드에서 없애면
// Fatal이다). 콜백 안에서 Receive·Send·TryConnect를 부르지 않는다.
// 소멸하면 연결을 알림 없이 없앤다. 상대에게 알리려면 CloseAll 뒤 Send를 세 번 부른다.
class ROCKS_NETTRANSPORT_API NetEndpoint {
public:
    NetEndpoint() noexcept;
    ~NetEndpoint() noexcept;

    NetEndpoint(const NetEndpoint&) = delete;
    NetEndpoint& operator=(const NetEndpoint&) = delete;

    // 소켓을 열고 자리를 잡는다. client는 끝점보다 오래 산다. 한 번만 부른다(두 번째는
    // AlreadyExists). 오류: NetSocket::TryOpen의 것, OutOfMemory, 설정이 잘못됐으면
    // InvalidArgument, 난수 실패는 DependencyFailed. 수신 lane의 스레드를 만들지 못해도 실패한다.
    // 실패한 끝점은 버린다.
    Result<void> TryInitialize(NetEndpointDesc desc, NetConnectionClient& client) noexcept;

    // 서버에 연결을 시작한다. 결과는 OnStateChanged로 온다(Open이나 Closed). 오류: 키가 잘못됐으면
    // AuthenticationFailed, 자리가 없으면 CapacityExceeded,
    // OutOfMemory.
    Result<NetConnection*> TryConnect(const NetAddress& address,
                                      const crypto::ChannelPublicKey& serverKey) noexcept;

    // 도착한 것을 모두 읽어 처리한다. 연결마다 패킷 번호 순서로 처리한다. 처리한 datagram 수를
    // 돌려준다. 오류는 소켓을 더 쓸 수 없을 때(IoError)와 수신 lane을 다시 돌리지 못했을
    // 때(OutOfMemory)뿐이다. 읽다가 난 것은 줄에 있던 것을 모두 처리한 뒤에 나오고, 보내다가 난
    // 것은 다음 Receive의 끝에 나온다.
    Result<uint32> Receive(NetTick tick) noexcept;

    // 연결마다 보낼 패킷을 만들어 보내고 시간에 따른 일을 한다. 보낸 datagram 수를 돌려준다.
    // 오류는 Receive와 같다.
    Result<uint32> Send(NetTick tick) noexcept;

    // 소켓을 새 포트로 다시 연다. 연결은 그대로 두고, 상대가 새 주소를 확인하면 이어진다. NAT가
    // 주소를 바꾸거나 망을 옮긴 상황을 만드는 데 쓴다. 실패하면 이전 소켓이 그대로다. 오류:
    // InvalidArgument(초기화 전), NetSocket::TryRebind의 것.
    Result<void> TryRebind() noexcept;

    // 수신 lane을 세우고 다시 돌린다. 세우면 지금 소켓에 와 있는 것이 줄에 들어간 채 멈추고, 그
    // 뒤의 것은 소켓에 남는다. 시험이 lane이 읽는 때를 정하는 데 쓴다. 세워 둔 동안은 시한과
    // 시간으로 정하는 손실이 멈추고, 소켓에서 기다린 것도 왕복 시간에 든다. 방식이 Inline이면 아무
    // 일도 하지 않는다. TryResumeReceiving의 오류는 OutOfMemory이고 다음 Receive도 그것을 돌려준다.
    void PauseReceiving() noexcept;
    Result<void> TryResumeReceiving() noexcept;

    // 한 번에 하나다. null이면 뗀다. handler는 끝점보다 오래 살거나 먼저 뗀다.
    void SetRawHandler(NetRawDatagramHandler* handler) noexcept {
        rawHandler_ = handler;
    }

    // 연결 없이 datagram 하나를 보낸다. 실제로 나가는 것은 진행 중이거나 다음인 Receive나 Send의
    // 끝이다. 이 끝점이 부르는 콜백에서도 부를 수 있다. NetJobRunner의 작업 안(WriteFrames, 필터,
    // 우선순위기)에서는 Fatal이다. 송신 버퍼가 차 있으면 손실로 두고 센다. 오류: 초기화 전이거나,
    // 비었거나 NetMaxDatagramBytes보다 길거나, 첫 byte가 NetFirstRawDatagramKind보다 작으면
    // InvalidArgument.
    Result<void> TrySendRaw(const NetAddress& address, Span<const uint8> datagram) noexcept;

    // 모든 연결을 닫기 시작한다.
    void CloseAll(NetCloseReason reason, StringView text = {}) noexcept;

    uint32 ConnectionCount() const noexcept {
        return static_cast<uint32>(connections_.Size());
    }

    // 표시 번호로 찾는다. 없으면 null이다.
    NetConnection* FindConnection(uint32 id) noexcept;

    // visitor는 void(NetConnection&) noexcept다. 이 안에서 Close는 된다.
    template <class Visitor>
    void ForEachConnection(Visitor&& visitor) noexcept {
        for (UniquePtr<NetConnection>& connection : connections_) {
            visitor(*connection);
        }
    }

    // 최근에 끝난 연결이다. age 0이 가장 최근이다. 없으면 null이다.
    const NetClosedConnection* ClosedConnection(uint32 age) const noexcept;

    // 끝나지 않은 handshake 수다(서버).
    uint32 HalfOpenCount() const noexcept;

    bool IsServer() const noexcept {
        return static_cast<bool>(server_);
    }

    // 서버의 공개키다. 서버가 아니면 비어 있다.
    crypto::ChannelPublicKey PublicKey() const noexcept;

    NetAddress LocalAddress() const noexcept;
    uint64 NowNs() const noexcept;

    // 상대의 답을 기다리는 시한은 이 시계로 시작을 적고 견준다(Docs/Design/GameNetworking 7.54절).
    // 이때까지 온 것을 모두 처리했을 때만, 한 번의 Receive에 250 ms까지 간다. 그래서 이쪽이 멈춰
    // 있던 시간은 시한에 들지 않고, 시한이 끝났으면 답은 정말로 오지 않은 것이다. Send에서는 가지
    // 않는다. 초기화 전에는 0이다.
    //   startedAt = endpoint.Watched();
    //   if (endpoint.Watched().NsSince(startedAt) >= limitNs) { ... }
    NetWatchedTime Watched() const noexcept;
    NetConditionSimulator* Simulator() noexcept;

    // 표시 글에 주소를 가리는지다.
    bool MasksAddresses() const noexcept {
        return maskAddresses_;
    }

    // 통계 모음이다. 발행은 Send가 부른다.
    NetStatPublisher& Stats() noexcept {
        return publisher_;
    }

    // 소켓의 통계(Lane 범위) 가운데 끝점의 스레드가 센 것이다. 수신 lane이 있으면 받은 수는 여기에
    // 없다.
    const NetStatBlock& LaneStats() const noexcept {
        return lane_;
    }

    // Lane 범위의 Counter를 수신 lane이 센 것까지 더한 값이다.
    uint64 LaneTotal(const NetStat& stat) const noexcept;

    // 단계마다의 시간이다. 구간을 여닫고 게시하는 것은 끝점을 가진 쪽이다. 열지 않으면 재지 않는다.
    NetStageClock& Stages() noexcept {
        return stages_;
    }

    // 보낸 패킷의 캡처에 주석을 붙일지다(net.capture.notes). 다음 송신부터다. 송신마다 불러도 된다.
    void SetCaptureNotes(bool isOn) noexcept {
        settings_.captureNotes = isOn;
    }

    // 연결마다의 일을 돌리는 실행기다. 송신하는 동안에는 방식을 바꾸지 않는다.
    NetJobRunner& Jobs() noexcept {
        return jobs_;
    }

    // 한 번에 하나다. null이면 뗀다.
    void SetObserver(NetEndpointObserver* observer) noexcept {
        observer_ = observer;
    }

private:
    static constexpr uint32 BatchCount = 64;

    struct Buffers;
    // 게임 스레드가 송신 문을 쥔 구간이다(Docs/Design/GameNetworking 7.53절).
    class GateGuard;

    bool IsReady() const noexcept {
        return static_cast<bool>(socket_);
    }

    // 소켓이나 줄에서 꺼내 처리하고 그 수를 돌려준다. 다 비웠으면 언제까지 온 것을 꺼냈는지를
    // throughNs에 쓴다.
    uint32 ReceiveInline(uint64& throughNs) noexcept;
    uint32 ReceiveQueued(uint64& throughNs) noexcept;
    // 이쪽이 멈췄다 풀린 것을 모든 연결에 적는다.
    void NoteStall() noexcept;
    void HandleDatagram(const NetReceiveSlot& slot) noexcept;
    void HandleHello(const NetReceiveSlot& slot, Span<const uint8> datagram) noexcept;
    void HandleHandshakeReply(const NetReceiveSlot& slot, Span<const uint8> datagram) noexcept;
    void HandleTransport(const NetReceiveSlot& slot, Span<const uint8> datagram) noexcept;
    // half-open으로 온 첫 패킷이면 연결로 올린다.
    void PromoteHalfOpen(uint32 index, const NetReceiveSlot& slot,
                         Span<const uint8> datagram) noexcept;
    void RefuseSession(crypto::ChannelSession& session, NetCloseReason reason, uint32 remoteIndex,
                       const NetAddress& address) noexcept;
    void ProcessQueue(NetConnection& connection, uint64 nowNs, NetTick tick) noexcept;

    Result<NetConnection*> TryAddConnection(uint32 localIndex, const NetAddress& address) noexcept;
    uint32 MakeIndex() noexcept;
    NetReceivedPacket* BorrowPacket() noexcept;
    void ReturnPacket(NetReceivedPacket* packet) noexcept;

    // 송신 앞에 시간이 지나 생기는 일을 한다. 접속 중이면 Hello를 보낸다.
    void UpdateConnection(NetConnection& connection, uint64 nowNs, NetTick tick) noexcept;
    // 연결들이 봉인해 둔 것을 연결 순으로 소켓에 낸다.
    void FlushSealed() noexcept;
    // 이 송신에서 끝내기로 한 연결을 연결 순으로 끝내고 알린다.
    void FinishConnections(bool isTimed) noexcept;
    // 다음 송신 묶음의 buffer다. 가득 찼으면 먼저 내보낸다.
    Span<uint8> NextSendBuffer() noexcept;
    void CommitSend(const NetAddress& address, usize byteCount) noexcept;
    void Flush() noexcept;
    // 문을 쥔 쪽이 부른다.
    void FlushHeld() noexcept;
    // 수신 lane이 살릴 목록을 다시 쓰고 그동안 보낸 것을 거둔다. 앞의 것은 문을 쥐고 부른다.
    NetLaneKeepAliveReport RewriteKeptHeld() noexcept;
    void RewriteKept() noexcept;
    void LogStall(const NetLaneKeepAliveReport& report) const noexcept;
    void NoteActive() noexcept;
    uint32 SendDatagrams(Span<const NetSendDatagram> datagrams) noexcept;
    void RemoveClosed(uint64 nowNs) noexcept;
    void LogState(const NetConnection& connection, const char* text) const noexcept;
    void RecordClosed(NetConnection& connection, uint64 nowNs) noexcept;

    NetConnectionClient* client_ = nullptr;
    NetEndpointObserver* observer_ = nullptr;
    NetRawDatagramHandler* rawHandler_ = nullptr;
    NetConnectionSettings settings_;
    uint32 maxConnections_ = 0;
    bool maskAddresses_ = true;
    uint32 nextId_ = 1;
    UniquePtr<NetSocket> socket_;
    UniquePtr<NetLaneKeepAlive> keepAlive_; // 수신 lane이 쓴다. Lane으로 받는 서버에만 있다
    UniquePtr<NetReceiveLane> receiveLane_; // 소켓을 읽는다. Inline이면 없다
    UniquePtr<NetHandshakeServer> server_;
    UniquePtr<Buffers> buffers_;
    NetStatPublisher publisher_;
    NetStatBlock lane_; // 끝점의 스레드가 쓰는 Lane 범위
    NetStageClock stages_;
    NetJobRunner jobs_;
    Array<UniquePtr<NetConnection>> connections_;
    HashMap<uint32, NetConnection*, SeededHash<uint32>> byIndex_;
    Array<UniquePtr<NetReceivedPacket>> packets_;
    Array<NetReceivedPacket*> freePackets_;
    Array<NetClosedConnection> closed_;
    uint32 closedCount_ = 0; // 지금까지 끝난 수
    uint32 sendCount_ = 0;
    uint32 sentThisCall_ = 0;
    uint32 welcomeCount_ = 0; // 이번 Receive에서 읽어 본 Welcome
    // 멈췄다 풀린 뒤로 아직 소켓을 읽지 않았거나 읽는 중이다. 이때 열린 연결은 첫 패킷이 기다린
    // 것이다.
    bool isAfterStall_ = false;
    ErrorCode socketError_ = ErrorCode::None;
};

} // namespace rocks::net
