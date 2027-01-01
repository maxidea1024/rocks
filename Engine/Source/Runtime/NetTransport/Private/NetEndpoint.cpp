#include <NetTransport/NetEndpoint.h>

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Crypto/Random.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetReadWatch.h>
#include <NetBase/NetTime.h>
#include <NetTransport/NetTransportStats.h>

#include "NetHandshakeClient.h"
#include "NetHandshakeServer.h"
#include "NetLaneKeepAlive.h"
#include "NetReceiveLane.h"
#include "NetReceivedPacket.h"
#include "NetSendBacklog.h"
#include "NetTransportLog.h"
#include "NetWire.h"

namespace rocks::net {
namespace {

// 한 번의 Receive가 처리하는 datagram 수의 상한이다. 홍수가 와도 tick이 끝난다.
constexpr uint32 EndpointMaxReceiveCount = 4096;
// Welcome을 첫 Hello를 보낸 뒤 handshakeTimeoutMs의 이만큼 안에 읽어야 믿는다. 서버가 끝나지 않은
// 접속을 두는 시간도 같은 설정이고, 나머지는 첫 패킷이 가는 시간이다.
constexpr uint64 EndpointFreshWelcomePercent = 80;
// 한 번의 Receive가 읽어 보는 Welcome 수다. 서버 주소로 위조한 것이 와도 키 합의에 시간을 다 쓰지
// 않는다.
constexpr uint32 EndpointMaxWelcomes = 32;
constexpr double EndpointNanosecondsPerMillisecond = 1e6;
constexpr usize EndpointMinTransportBytes = NetTransportHeaderBytes + crypto::DatagramTagBytes;
// Open frame의 칸이다(byte 정렬).
constexpr usize OpenFrameIndexOffset = 1;
constexpr usize OpenFrameVersionOffset = 5;
constexpr usize OpenFrameBytes = 9;
constexpr usize EndpointEventTextBytes = 128;
// 문구 없는 Close frame이다: 종류, 사유, 문구 길이.
constexpr usize PlainCloseFrameBytes = 3;

} // namespace

struct NetEndpoint::Buffers {
    NetReceiveSlot slots[BatchCount];
    NetSendDatagram sends[BatchCount];
    uint8 receiveBytes[BatchCount][NetMaxDatagramBytes];
    uint8 sendBytes[BatchCount][NetMaxDatagramBytes];

    // 송신 문이다. 연결의 봉인, backlog, 소켓 송신, 살릴 목록을 지킨다. 연결 알림과 로그는 문
    // 밖에서 부른다: 거듭 쥘 수 없다.
    platform::Mutex gate;
    bool isGateHeld = false; // 게임 스레드가 쥐고 있다. 게임 스레드만 본다
    NetSendBacklog backlog;
    NetReadWatch reads;
};

class NetEndpoint::GateGuard {
public:
    explicit GateGuard(Buffers& buffers) noexcept : buffers_(buffers), lock_(buffers.gate) {
        buffers_.isGateHeld = true;
    }

    ~GateGuard() noexcept {
        buffers_.isGateHeld = false;
    }

    GateGuard(const GateGuard&) = delete;
    GateGuard& operator=(const GateGuard&) = delete;

private:
    Buffers& buffers_;
    platform::LockGuard<platform::Mutex> lock_;
};

NetEndpoint::NetEndpoint() noexcept
    : connections_(NetAllocator()), byIndex_(NetAllocator()), packets_(NetAllocator()),
      freePackets_(NetAllocator()), closed_(NetAllocator()) {
}

NetEndpoint::~NetEndpoint() noexcept {
    if (receiveLane_) {
        // 스레드가 끝난 뒤에 통계를 뗀다. 소켓은 그 뒤에 닫힌다.
        receiveLane_->Stop();
        publisher_.Detach(receiveLane_->Stats());
        receiveLane_.Reset();
    }

    for (UniquePtr<NetConnection>& connection : connections_) {
        publisher_.Detach(connection->stats_);
    }

    publisher_.Detach(lane_);
}

Result<void> NetEndpoint::TryInitialize(NetEndpointDesc desc,
                                        NetConnectionClient& client) noexcept {
    if (IsReady()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (desc.maxConnections == 0 || desc.connection.receiveQueueCapacity == 0 ||
        desc.connection.maxPacketsPerSend == 0 || desc.stallPingMs == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    uint8 seed[sizeof(HashSeed)];
    if (auto filled = crypto::TryFillRandom(Span<uint8>(seed)); !filled) {
        return filled;
    }

    HashSeed indexSeed;
    platform::MemoryCopy(&indexSeed, seed, sizeof(indexSeed));
    byIndex_ = HashMap<uint32, NetConnection*, SeededHash<uint32>>(NetAllocator(),
                                                                   SeededHash<uint32>(indexSeed));
    auto buffers = UniquePtr<Buffers>::TryMake(NetAllocator());
    if (!buffers) {
        return Result<void>::Failure(buffers.Error());
    }

    if (auto ready = connections_.TryReserve(desc.maxConnections); !ready) {
        return ready;
    }

    if (auto ready = closed_.TryResize(NetClosedConnectionHistory); !ready) {
        return ready;
    }

    if (auto ready = publisher_.TryInitialize(desc.stats); !ready) {
        return ready;
    }

    if (auto ready = lane_.TryInitialize(NetStatScope::Lane); !ready) {
        return ready;
    }

    if (auto ready = publisher_.TryAttach(lane_); !ready) {
        return ready;
    }

    // 클라이언트가 연 연결은 살리지 않는다.
    UniquePtr<NetLaneKeepAlive> keepAlive;
    if (desc.receiveMode == NetReceiveMode::Lane && !desc.serverKey.IsEmpty()) {
        auto made = UniquePtr<NetLaneKeepAlive>::TryMake(NetAllocator());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        keepAlive = Move(made.Value());
    }

    if (desc.receiveMode != NetReceiveMode::Inline) {
        auto lane = UniquePtr<NetReceiveLane>::TryMake(NetAllocator(), NetAllocator());
        if (!lane) {
            return Result<void>::Failure(lane.Error());
        }

        NetReceiveLaneDesc laneDesc;
        laneDesc.slotCount = desc.receiveQueueCapacity;
        laneDesc.isThreaded = desc.receiveMode == NetReceiveMode::Lane;
        if (keepAlive) {
            laneDesc.workContext = keepAlive.Get();
            laneDesc.work = [](void* context, NetStatBlock& stats) noexcept {
                return static_cast<NetLaneKeepAlive*>(context)->Run(stats);
            };
        }

        if (auto ready = lane.Value()->TryInitialize(laneDesc); !ready) {
            return ready;
        }

        // 통계를 붙이면 떼는 것은 소멸자다. 먼저 제자리에 둔다.
        receiveLane_ = Move(lane.Value());
        if (auto ready = publisher_.TryAttach(receiveLane_->Stats()); !ready) {
            return ready;
        }
    }

    auto opened = NetSocket::TryOpen(desc.socket);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (!desc.serverKey.IsEmpty()) {
        auto server = UniquePtr<NetHandshakeServer>::TryMake(NetAllocator());
        if (!server) {
            return Result<void>::Failure(server.Error());
        }

        if (auto ready = server.Value()->TryInitialize(Move(desc.serverKey), desc.handshake,
                                                       opened.Value().NowNs());
            !ready) {
            return ready;
        }

        server_ = Move(server.Value());
    }

    auto socket = UniquePtr<NetSocket>::TryMake(NetAllocator(), Move(opened.Value()));
    if (!socket) {
        return Result<void>::Failure(socket.Error());
    }

    buffers_ = Move(buffers.Value());
    for (uint32 index = 0; index < BatchCount; ++index) {
        buffers_->slots[index].buffer = Span<uint8>(buffers_->receiveBytes[index]);
    }

    client_ = &client;
    settings_ = desc.connection;
    maxConnections_ = desc.maxConnections;
    maskAddresses_ = desc.maskAddresses;
    socket_ = Move(socket.Value());
    buffers_->reads.Start(socket_->NowNs());
    if (keepAlive) {
        auto ready = keepAlive->TryInitialize({.maxConnections = desc.maxConnections,
                                               .intervalMs = desc.stallPingMs,
                                               .limitMs = desc.stallLimitMs,
                                               .socket = socket_.Get(),
                                               .gate = &buffers_->gate,
                                               .backlog = &buffers_->backlog});
        if (!ready) {
            socket_.Reset();
            return ready;
        }

        keepAlive_ = Move(keepAlive);
    }

    if (receiveLane_) {
        if (auto started = receiveLane_->TryStart(*socket_); !started) {
            socket_.Reset();
            return started;
        }
    }

    return Result<void>::Success();
}

crypto::ChannelPublicKey NetEndpoint::PublicKey() const noexcept {
    return server_ ? server_->PublicKey() : crypto::ChannelPublicKey{};
}

NetAddress NetEndpoint::LocalAddress() const noexcept {
    return IsReady() ? socket_->LocalAddress() : NetAddress{};
}

uint64 NetEndpoint::NowNs() const noexcept {
    return IsReady() ? socket_->NowNs() : 0;
}

NetWatchedTime NetEndpoint::Watched() const noexcept {
    return IsReady() ? buffers_->reads.Clock().Now() : NetWatchedTime();
}

NetConditionSimulator* NetEndpoint::Simulator() noexcept {
    return IsReady() ? socket_->Simulator() : nullptr;
}

uint32 NetEndpoint::HalfOpenCount() const noexcept {
    return server_ ? server_->PendingCount() : 0;
}

NetConnection* NetEndpoint::FindConnection(uint32 id) noexcept {
    for (UniquePtr<NetConnection>& connection : connections_) {
        if (connection->Id() == id) {
            return connection.Get();
        }
    }

    return nullptr;
}

const NetClosedConnection* NetEndpoint::ClosedConnection(uint32 age) const noexcept {
    if (age >= closedCount_ || age >= closed_.Size()) {
        return nullptr;
    }

    return &closed_[(closedCount_ - 1 - age) % closed_.Size()];
}

uint32 NetEndpoint::MakeIndex() noexcept {
    for (;;) {
        uint8 bytes[sizeof(uint32)];
        if (!crypto::TryFillRandom(Span<uint8>(bytes))) {
            return 0;
        }

        const uint32 index = LoadLittleEndian<uint32>(bytes);
        if (index != 0 && !byIndex_.Contains(index) && !(server_ && server_->IsIndexUsed(index))) {
            return index;
        }
    }
}

Result<NetConnection*> NetEndpoint::TryAddConnection(uint32 localIndex,
                                                     const NetAddress& address) noexcept {
    if (connections_.Size() >= maxConnections_) {
        return Result<NetConnection*>::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = UniquePtr<NetConnection>::TryMake(NetAllocator(), NetConnection::ConstructionKey{},
                                                  nextId_, settings_, *client_);
    if (!made) {
        return Result<NetConnection*>::Failure(made.Error());
    }

    NetConnection* connection = made.Value().Get();
    if (auto ready = connection->TryInitialize(); !ready) {
        return Result<NetConnection*>::Failure(ready.Error());
    }

    if (auto added = byIndex_.InsertOrAssign(localIndex, connection); !added) {
        return Result<NetConnection*>::Failure(added.Error());
    }

    if (auto attached = publisher_.TryAttach(connection->stats_); !attached) {
        (void)byIndex_.Erase(localIndex);
        return Result<NetConnection*>::Failure(attached.Error());
    }

    if (auto added = connections_.TryPushBack(Move(made.Value())); !added) {
        publisher_.Detach(connection->stats_);
        (void)byIndex_.Erase(localIndex);
        return Result<NetConnection*>::Failure(added.Error());
    }

    connection->localIndex_ = localIndex;
    connection->remote_ = address;
    connection->nowNs_ = socket_->NowNs();
    connection->startNs_ = connection->nowNs_;
    connection->startedAt_ = buffers_->reads.Clock().At(connection->nowNs_);
    ++nextId_;
    return Result<NetConnection*>::Success(connection);
}

Result<NetConnection*> NetEndpoint::TryConnect(const NetAddress& address,
                                               const crypto::ChannelPublicKey& serverKey) noexcept {
    NetJobRunner::RequireOutsideJob("NetEndpoint was asked to connect while packets are written");
    if (!IsReady() || !address.IsValid()) {
        return Result<NetConnection*>::Failure(ErrorCode::InvalidArgument);
    }

    auto handshake = UniquePtr<NetHandshakeClient>::TryMake(NetAllocator());
    if (!handshake) {
        return Result<NetConnection*>::Failure(handshake.Error());
    }

    if (auto started = handshake.Value()->TryStart(serverKey, socket_->NowNs()); !started) {
        return Result<NetConnection*>::Failure(started.Error());
    }

    const uint32 index = MakeIndex();
    if (index == 0) {
        return Result<NetConnection*>::Failure(ErrorCode::DependencyFailed);
    }

    auto added = TryAddConnection(index, address);
    if (!added) {
        return added;
    }

    added.Value()->handshake_ = Move(handshake.Value());
    LogState(*added.Value(), "connecting");
    return added;
}

void NetEndpoint::LogState(const NetConnection& connection, const char* text) const noexcept {
    if (maskAddresses_) {
        Log::Info(LogNetConn, "Connection {Id} to {Address:masked} {State}", connection.Id(),
                  connection.RemoteAddress(), text);
    } else {
        Log::Info(LogNetConn, "Connection {Id} to {Address} {State}", connection.Id(),
                  connection.RemoteAddress(), text);
    }
}

NetReceivedPacket* NetEndpoint::BorrowPacket() noexcept {
    if (!freePackets_.IsEmpty()) {
        NetReceivedPacket* packet = freePackets_.Last();
        (void)freePackets_.TryPopBack();
        return packet;
    }

    // 돌려받을 자리까지 함께 잡아야 ReturnPacket이 실패하지 않는다.
    if (!freePackets_.TryReserve(packets_.Size() + 1)) {
        return nullptr;
    }

    auto made = UniquePtr<NetReceivedPacket>::TryMake(NetAllocator());
    if (!made) {
        return nullptr;
    }

    NetReceivedPacket* packet = made.Value().Get();
    return packets_.TryPushBack(Move(made.Value())) ? packet : nullptr;
}

void NetEndpoint::ReturnPacket(NetReceivedPacket* packet) noexcept {
    [[maybe_unused]] const bool returned = static_cast<bool>(freePackets_.TryPushBack(packet));
    ROCKS_ASSERT(returned);
}

Result<uint32> NetEndpoint::Receive(NetTick tick) noexcept {
    NetJobRunner::RequireOutsideJob("NetEndpoint was asked to receive while packets are written");
    if (!IsReady()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    welcomeCount_ = 0;
    (void)stages_.Enter(NetStage::ReceiveSocket);
    NetReadWatch& reads = buffers_->reads;
    if (reads.BeginReceive(socket_->NowNs())) {
        NoteStall();
    }

    uint64 throughNs = 0;
    const uint32 total = receiveLane_ ? ReceiveQueued(throughNs) : ReceiveInline(throughNs);
    reads.EndReceive(throughNs, !receiveLane_ || receiveLane_->IsRunning(), socket_->NowNs());
    isAfterStall_ = false;
    // 처리하는 동안 게임이 멈춰도 방금 열린 연결까지 산다.
    RewriteKept();
    (void)stages_.Enter(NetStage::ReceiveProcess);
    const uint64 nowNs = socket_->NowNs();
    for (usize index = 0; index < connections_.Size(); ++index) {
        ProcessQueue(*connections_[index], nowNs, tick);
    }

    Flush();
    RemoveClosed(socket_->NowNs());
    NoteActive();
    if (socketError_ != ErrorCode::None) {
        return Result<uint32>::Failure(socketError_);
    }

    return Result<uint32>::Success(total);
}

void NetEndpoint::NoteStall() noexcept {
    isAfterStall_ = true;
    for (UniquePtr<NetConnection>& connection : connections_) {
        connection->NoteStall();
    }
}

uint32 NetEndpoint::ReceiveInline(uint64& throughNs) noexcept {
    uint32 total = 0;
    while (total < EndpointMaxReceiveCount) {
        const uint32 room = math::Min(BatchCount, EndpointMaxReceiveCount - total);
        const uint64 beginNs = socket_->NowNs();
        auto received = socket_->TryReceive(Span<NetReceiveSlot>(buffers_->slots, room), lane_);
        if (!received) {
            socketError_ = received.Error();
            break;
        }

        const uint32 count = received.Value().count;
        total += count;
        for (uint32 index = 0; index < count; ++index) {
            HandleDatagram(buffers_->slots[index]);
        }

        throughNs = received.Value().isDrained ? beginNs : 0;
        if (count == 0) {
            break;
        }
    }

    return total;
}

uint32 NetEndpoint::ReceiveQueued(uint64& throughNs) noexcept {
    uint32 total = 0;
    while (total < EndpointMaxReceiveCount) {
        receiveLane_->Step();
        // 꺼내기 앞에 읽는다. 뒤에 읽으면 빈 줄을 본 뒤에 들어온 마지막 묶음을 두고 오류를 낸다.
        // 다 읽은 때도 같다: 이 값을 본 뒤에 줄이 비었으면 그때까지 온 것을 모두 꺼냈다.
        const ErrorCode error = receiveLane_->Error();
        const uint64 readThroughNs = receiveLane_->ReadThroughNs();
        const uint32 count = receiveLane_->Drain(
            EndpointMaxReceiveCount - total,
            [this](const NetReceiveSlot& slot) noexcept { HandleDatagram(slot); });
        total += count;
        if (count == 0) {
            if (error != ErrorCode::None) {
                socketError_ = error;
            }

            throughNs = readThroughNs;
            break;
        }
    }

    return total;
}

void NetEndpoint::HandleDatagram(const NetReceiveSlot& slot) noexcept {
    const Span<const uint8> datagram(slot.buffer.Data(), slot.byteCount);
    if (datagram.IsEmpty()) {
        lane_.Add(StatSocketUnknownType);
        return;
    }

    switch (static_cast<NetDatagramKind>(datagram[0])) {
    case NetDatagramKind::Transport:
        HandleTransport(slot, datagram);
        break;
    case NetDatagramKind::Hello:
        HandleHello(slot, datagram);
        break;
    case NetDatagramKind::Welcome:
    case NetDatagramKind::CookieReply:
    case NetDatagramKind::Reject:
        HandleHandshakeReply(slot, datagram);
        break;
    default:
        if (datagram[0] < NetFirstRawDatagramKind || rawHandler_ == nullptr ||
            !rawHandler_->OnRawDatagram(*this, slot.address, datagram, slot.receiveTimeNs)) {
            lane_.Add(StatSocketUnknownType);
        }

        break;
    }
}

Result<void> NetEndpoint::TrySendRaw(const NetAddress& address,
                                     Span<const uint8> datagram) noexcept {
    if (!IsReady() || datagram.IsEmpty() || datagram.Size() > NetMaxDatagramBytes ||
        datagram[0] < NetFirstRawDatagramKind) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<uint8> buffer = NextSendBuffer();
    platform::MemoryCopy(buffer.Data(), datagram.Data(), datagram.Size());
    CommitSend(address, datagram.Size());
    return Result<void>::Success();
}

void NetEndpoint::HandleHello(const NetReceiveSlot& slot, Span<const uint8> datagram) noexcept {
    if (!server_) {
        lane_.Add(StatSocketUnknownType);
        return;
    }

    const Span<uint8> reply = NextSendBuffer();
    const uint64 nowNs = socket_->NowNs();
    const usize byteCount =
        server_->HandleHello(datagram, slot.address, nowNs, buffers_->reads.Clock().At(nowNs),
                             publisher_.Host(), reply, [this]() noexcept { return MakeIndex(); });
    if (byteCount != 0) {
        CommitSend(slot.address, byteCount);
    }
}

void NetEndpoint::HandleHandshakeReply(const NetReceiveSlot& slot,
                                       Span<const uint8> datagram) noexcept {
    const uint64 nowNs = socket_->NowNs();
    for (UniquePtr<NetConnection>& connection : connections_) {
        if (connection->state_ != NetConnectionState::Connecting ||
            !(connection->remote_ == slot.address)) {
            continue;
        }

        NetHandshakeClient& handshake = *connection->handshake_;
        switch (static_cast<NetDatagramKind>(datagram[0])) {
        case NetDatagramKind::CookieReply:
            if (handshake.AcceptCookie(datagram, nowNs)) {
                connection->nowNs_ = nowNs;
                connection->AddEvent(NetConnectionEventKind::CookieReceived);
                return;
            }

            break;
        case NetDatagramKind::Reject:
            if (handshake.AcceptReject(datagram)) {
                connection->rejectReason_ = handshake.RejectReason();
                connection->nowNs_ = nowNs;
                connection->AddEvent(NetConnectionEventKind::Rejected,
                                     static_cast<uint32>(handshake.RejectReason()),
                                     handshake.RejectVersion());
                return;
            }

            break;
        default: {
            if (welcomeCount_ == EndpointMaxWelcomes) {
                publisher_.Host().Add(StatHandshakeDroppedRate);
                return;
            }

            ++welcomeCount_;
            uint32 remoteIndex = 0;
            auto session = handshake.TryAcceptWelcome(datagram, remoteIndex);
            if (!session) {
                break;
            }

            // 이쪽이 멈춰 있어 늦게 읽었다. 서버는 이 접속을 이미 지웠을 수 있고, 그러면 서버가
            // 모르는 연결이 된다.
            const uint64 freshNs =
                NetMsToNs(settings_.handshakeTimeoutMs) / 100 * EndpointFreshWelcomePercent;
            if (handshake.NsSinceFirstHello(nowNs) >= freshNs && handshake.TryRestart(nowNs)) {
                connection->nowNs_ = nowNs;
                connection->startedAt_ = buffers_->reads.Clock().At(nowNs);
                LogState(*connection, "starts over: the server may have forgotten this handshake");
                return;
            }

            publisher_.Host().Add(StatHandshakeCompleted);
            publisher_.Host().Record(StatHandshakeTimeMs,
                                     static_cast<double>(nowNs - handshake.StartNs()) /
                                         EndpointNanosecondsPerMillisecond);
            connection->AttachSession(Move(session.Value()), remoteIndex, slot.receiveTimeNs, nowNs,
                                      buffers_->reads.Clock().At(nowNs));
            connection->handshake_.Reset();
            LogState(*connection, "open");
            connection->SetState(NetConnectionState::Open);
            return;
        }
        }
    }
}

void NetEndpoint::HandleTransport(const NetReceiveSlot& slot, Span<const uint8> datagram) noexcept {
    if (datagram.Size() < EndpointMinTransportBytes) {
        lane_.Add(StatSocketUnknownType);
        return;
    }

    const uint32 index = LoadLittleEndian<uint32>(datagram.Data() + NetTransportIndexOffset);
    NetConnection* const* found = byIndex_.Find(index);
    if (found == nullptr) {
        PromoteHalfOpen(index, slot, datagram);
        return;
    }

    // 주소가 달라도 받는다. 경로를 옮기는 것은 확인한 뒤다(3.10절).
    NetConnection& connection = **found;
    if (connection.state_ != NetConnectionState::Open) {
        return;
    }

    NetReceivedPacket* packet = BorrowPacket();
    if (packet == nullptr) {
        connection.stats_.Add(StatConnRecvQueueFull);
        return;
    }

    usize bodyBytes = 0;
    if (connection.OpenDatagram(datagram, lane_, Span<uint8>(packet->body), bodyBytes) !=
            NetConnection::OpenResult::Accepted ||
        !connection.AdmitReceive(datagram.Size(), slot.receiveTimeNs, socket_->NowNs())) {
        ReturnPacket(packet);
        return;
    }

    packet->number = LoadLittleEndian<uint64>(datagram.Data() + NetTransportCounterOffset);
    packet->receiveNs = slot.receiveTimeNs;
    packet->address = slot.address;
    packet->datagramBytes = static_cast<uint32>(datagram.Size());
    packet->bodyBytes = static_cast<uint32>(bodyBytes);
    if (connection.queue_.Size() >= settings_.receiveQueueCapacity ||
        !connection.queue_.TryPushBack(packet)) {
        connection.stats_.Add(StatConnRecvQueueFull);
        ReturnPacket(packet);
    }
}

void NetEndpoint::PromoteHalfOpen(uint32 index, const NetReceiveSlot& slot,
                                  Span<const uint8> datagram) noexcept {
    NetHalfOpen* entry = server_ ? server_->Find(index) : nullptr;
    if (entry == nullptr) {
        lane_.Add(StatSocketUnknownIndex);
        return;
    }

    NetReceivedPacket* packet = BorrowPacket();
    if (packet == nullptr) {
        return;
    }

    const uint64 number = LoadLittleEndian<uint64>(datagram.Data() + NetTransportCounterOffset);
    auto opened = entry->session.receive.TryOpen(
        number, Span<const uint8>(datagram.Data(), NetTransportHeaderBytes),
        Span<const uint8>(datagram.Data() + NetTransportHeaderBytes,
                          datagram.Size() - NetTransportHeaderBytes),
        Span<uint8>(packet->body));
    if (!opened) {
        lane_.Add(StatCryptoOpenFailed);
        ReturnPacket(packet);
        return;
    }

    // 확정되지 않은 클라이언트는 아직 ACK할 것이 없으므로 Open이 늘 맨 앞이다.
    const uint32 remoteIndex = LoadLittleEndian<uint32>(packet->body + OpenFrameIndexOffset);
    if (opened.Value() < OpenFrameBytes ||
        packet->body[0] != static_cast<uint8>(NetFrameKind::Open) || remoteIndex == 0 ||
        LoadLittleEndian<uint32>(packet->body + OpenFrameVersionOffset) != NetProtocolVersion) {
        publisher_.Host().Add(StatHandshakeDroppedFormat);
        ReturnPacket(packet);
        return;
    }

    // 첫 패킷의 출발 주소는 꾸밀 수 있다. 다르면 처리하면서 새 주소를 확인하기 시작한다.
    auto added = TryAddConnection(index, entry->address);
    if (!added) {
        // 항목은 시한까지 둔다. Close가 사라져도 다음 패킷에 다시 답한다.
        const bool full = added.Error() == ErrorCode::CapacityExceeded;
        if (full) {
            publisher_.Host().Add(StatHandshakeDroppedFull);
        }

        RefuseSession(entry->session,
                      full ? NetCloseReason::ServerFull : NetCloseReason::InternalError,
                      remoteIndex, entry->address);
        ReturnPacket(packet);
        return;
    }

    const uint64 nowNs = socket_->NowNs();
    NetConnection& connection = *added.Value();
    connection.accepted_ = true;
    connection.AttachSession(Move(entry->session), remoteIndex, slot.receiveTimeNs, nowNs,
                             buffers_->reads.Clock().At(nowNs));
    if (isAfterStall_) {
        // 첫 패킷이 소켓에서 기다렸다. 상대의 첫 표본에 그 시간이 들지 않게 한다.
        connection.NoteStall();
    }

    publisher_.Host().Add(StatHandshakeCompleted);
    publisher_.Host().Record(StatHandshakeTimeMs, static_cast<double>(nowNs - entry->startNs) /
                                                      EndpointNanosecondsPerMillisecond);
    server_->MarkCompleted(*entry);
    LogState(connection, "open");
    connection.SetState(NetConnectionState::Open);
    packet->number = number;
    packet->receiveNs = slot.receiveTimeNs;
    packet->address = slot.address;
    packet->datagramBytes = static_cast<uint32>(datagram.Size());
    packet->bodyBytes = static_cast<uint32>(opened.Value());
    if (!connection.queue_.TryPushBack(packet)) {
        ReturnPacket(packet);
    }
}

void NetEndpoint::RefuseSession(crypto::ChannelSession& session, NetCloseReason reason,
                                uint32 remoteIndex, const NetAddress& address) noexcept {
    if (session.send.IsExhausted()) {
        return;
    }

    const Span<uint8> datagram = NextSendBuffer();
    datagram[0] = static_cast<uint8>(NetDatagramKind::Transport);
    StoreLittleEndian<uint32>(datagram.Data() + NetTransportIndexOffset, remoteIndex);
    StoreLittleEndian<uint64>(datagram.Data() + NetTransportCounterOffset,
                              session.send.NextCounter());
    const uint8 body[PlainCloseFrameBytes] = {static_cast<uint8>(NetFrameKind::Close),
                                              static_cast<uint8>(reason), 0};
    auto sealed = session.send.TrySeal(Span<const uint8>(datagram.Data(), NetTransportHeaderBytes),
                                       Span<const uint8>(body),
                                       Span<uint8>(datagram.Data() + NetTransportHeaderBytes,
                                                   datagram.Size() - NetTransportHeaderBytes));
    if (sealed) {
        CommitSend(address, NetTransportHeaderBytes + sizeof(body) + crypto::DatagramTagBytes);
    }
}

void NetEndpoint::ProcessQueue(NetConnection& connection, uint64 nowNs, NetTick tick) noexcept {
    if (connection.queue_.IsEmpty()) {
        return;
    }

    connection.watched_ = Watched();

    // 같은 호출에서 읽은 것끼리의 순서 바뀜은 여기서 바로잡는다.
    algo::Sort(connection.queue_.View(),
               [](const NetReceivedPacket* left, const NetReceivedPacket* right) noexcept {
                   return left->number < right->number;
               });
    for (NetReceivedPacket* packet : connection.queue_) {
        if (connection.state_ == NetConnectionState::Open) {
            connection.ProcessPacket(*packet, nowNs, tick);
        }

        ReturnPacket(packet);
    }

    connection.queue_.Clear();
}

void NetEndpoint::SetCaptureNotes(bool isOn) noexcept {
    if (settings_.captureNotes == isOn) {
        return;
    }

    settings_.captureNotes = isOn;
    for (usize index = 0; index < connections_.Size(); ++index) {
        connections_[index]->settings_.captureNotes = isOn;
    }
}

Result<uint32> NetEndpoint::Send(NetTick tick) noexcept {
    NetJobRunner::RequireOutsideJob("NetEndpoint::Send was called while packets are written");
    if (!IsReady()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    sentThisCall_ = 0;
    const uint64 nowNs = socket_->NowNs();
    if (buffers_->reads.BeginSend(nowNs)) {
        NoteStall();
    }

    if (server_) {
        server_->Update(nowNs, Watched());
    }

    (void)stages_.Enter(NetStage::SendApply);
    for (usize index = 0; index < connections_.Size(); ++index) {
        NetConnection& connection = *connections_[index];
        UpdateConnection(connection, nowNs, tick);
        connection.writesNotes_ = settings_.captureNotes && connection.capture_.IsEnabled();
    }

    (void)stages_.Enter(NetStage::SendWrite);
    const bool isDetailed = lane_.Detail() >= NetStatDetailed;
    const bool isTimed = isDetailed && stages_.IsRunning();
    NetLaneKeepAliveReport kept;
    {
        const GateGuard guard(*buffers_);
        kept = RewriteKeptHeld();
        jobs_.Run(connections_.Size(), [&](usize index, uint32 worker) noexcept {
            NetConnection& connection = *connections_[index];
            const uint64 begin = isTimed ? platform::MonotonicNanoseconds() : 0;
            connection.BuildPackets(worker, isDetailed);
            connection.buildNs_ = isTimed ? platform::MonotonicNanoseconds() - begin : 0;
        });
        stages_.NoteWork(NetStage::SendWrite, jobs_.LastTimes());
        FlushSealed();
        if (keepAlive_) {
            // 문을 놓은 바로 뒤에 잡은 lane이 이 송신을 본다.
            keepAlive_->NoteSent(socket_->NowNs());
        }
    }

    LogStall(kept);
    (void)stages_.Enter(NetStage::SendFinish);
    FinishConnections(isTimed);
    // 작업이 센 것을 합친 뒤에 게시한다. 그래야 같은 송신의 패킷 수와 함께 나간다.
    client_->OnFramesWritten();
    RemoveClosed(nowNs);
    (void)publisher_.Update(nowNs);
    NoteActive();
    if (socketError_ != ErrorCode::None) {
        return Result<uint32>::Failure(socketError_);
    }

    return Result<uint32>::Success(sentThisCall_);
}

void NetEndpoint::UpdateConnection(NetConnection& connection, uint64 nowNs, NetTick tick) noexcept {
    if (connection.state_ == NetConnectionState::Closed) {
        return;
    }

    connection.watched_ = Watched();
    if (connection.state_ != NetConnectionState::Connecting) {
        connection.UpdateTime(nowNs, buffers_->reads.ReadThroughNs(), tick);
        return;
    }

    NetHandshakeClient& handshake = *connection.handshake_;
    connection.nowNs_ = nowNs;
    connection.tick_ = tick;
    if (connection.watched_.NsSince(connection.startedAt_) >=
        NetMsToNs(settings_.handshakeTimeoutMs)) {
        connection.FinishLater(NetCloseReason::Timeout);
    } else if (handshake.IsSendDue(nowNs)) {
        const Span<const uint8> hello = handshake.TakeHello(nowNs);
        platform::MemoryCopy(NextSendBuffer().Data(), hello.Data(), hello.Size());
        CommitSend(connection.remote_, hello.Size());
        connection.AddEvent(NetConnectionEventKind::HelloSent, handshake.SentCount());
    }
}

void NetEndpoint::NoteActive() noexcept {
    if (keepAlive_) {
        keepAlive_->NoteActive(socket_->NowNs());
    }
}

void NetEndpoint::FlushSealed() noexcept {
    (void)stages_.Enter(NetStage::SendFlush);
    // 왕복 시간에 만드는 시간이 섞이지 않게, 보낸 때는 소켓에 내기 바로 앞에 읽는다.
    uint64 sentNs = socket_->NowNs();
    for (UniquePtr<NetConnection>& connection : connections_) {
        for (uint32 index = 0; index < connection->sealedCount_; ++index) {
            if (sendCount_ == BatchCount) {
                FlushHeld();
                sentNs = socket_->NowNs();
            }

            const NetConnection::SealedDatagram& sealed = connection->sealed_[index];
            buffers_->sends[sendCount_++] = sealed.datagram;
            connection->ledger_.SetSentTime(sealed.number, sentNs);
        }

        connection->sealedCount_ = 0;
    }

    FlushHeld();
}

void NetEndpoint::FinishConnections(bool isTimed) noexcept {
    for (usize index = 0; index < connections_.Size(); ++index) {
        NetConnection& connection = *connections_[index];
        if (isTimed) {
            stages_.NoteConnection(connection.buildNs_);
        }

        if (connection.sealSampleNs_ != 0) {
            lane_.Record(StatCryptoSealNs, static_cast<double>(connection.sealSampleNs_));
            connection.sealSampleNs_ = 0;
        }

        // 앞 연결의 알림에서 뒤 연결을 보면 아직 끝나지 않았다.
        if (connection.isFinishing_ && connection.state_ != NetConnectionState::Closed) {
            connection.FinishClose();
        }
    }
}

Span<uint8> NetEndpoint::NextSendBuffer() noexcept {
    NetJobRunner::RequireOutsideJob("NetEndpoint was asked to send while packets are written");
    if (sendCount_ == BatchCount) {
        Flush();
    }

    return Span<uint8>(buffers_->sendBytes[sendCount_]);
}

void NetEndpoint::CommitSend(const NetAddress& address, usize byteCount) noexcept {
    NetSendDatagram& send = buffers_->sends[sendCount_];
    send.address = address;
    send.bytes = Span<const uint8>(buffers_->sendBytes[sendCount_], byteCount);
    ++sendCount_;
}

uint32 NetEndpoint::SendDatagrams(Span<const NetSendDatagram> datagrams) noexcept {
    if (datagrams.IsEmpty() || socketError_ != ErrorCode::None) {
        return 0;
    }

    auto sent = socket_->TrySend(datagrams, lane_);
    if (!sent) {
        socketError_ = sent.Error();
        return 0;
    }

    sentThisCall_ += sent.Value();
    return sent.Value();
}

void NetEndpoint::Flush() noexcept {
    const GateGuard guard(*buffers_);
    FlushHeld();
}

void NetEndpoint::FlushHeld() noexcept {
    ROCKS_ASSERT(buffers_->isGateHeld);
    const NetStage previous = stages_.Enter(NetStage::SendFlush);
    if (socketError_ == ErrorCode::None) {
        auto sent = buffers_->backlog.TrySend(*socket_, lane_);
        socketError_ = sent ? ErrorCode::None : sent.Error();
        sentThisCall_ += sent ? sent.Value() : 0;
    }

    uint32 sent = 0;
    if (buffers_->backlog.IsEmpty()) {
        sent = SendDatagrams(Span<const NetSendDatagram>(buffers_->sends, sendCount_));
    }

    // 송신 버퍼가 찼다. 들고 있다가 다음에 보내고, 자리가 없으면 손실로 둔다.
    for (; sent < sendCount_; ++sent) {
        if (!buffers_->backlog.TryPush(buffers_->sends[sent])) {
            lane_.Add(StatSocketSendDropped, sendCount_ - sent);
            break;
        }
    }

    sendCount_ = 0;
    (void)stages_.Enter(previous);
}

NetLaneKeepAliveReport NetEndpoint::RewriteKeptHeld() noexcept {
    ROCKS_ASSERT(buffers_->isGateHeld);
    return keepAlive_ ? keepAlive_->Rewrite(connections_.View(), socket_->NowNs())
                      : NetLaneKeepAliveReport{};
}

void NetEndpoint::RewriteKept() noexcept {
    if (!keepAlive_) {
        return;
    }

    NetLaneKeepAliveReport report;
    {
        const GateGuard guard(*buffers_);
        report = RewriteKeptHeld();
    }

    LogStall(report);
}

void NetEndpoint::LogStall(const NetLaneKeepAliveReport& report) const noexcept {
    if (report.pingCount != 0 && report.stallNs >= NetLoggedStallNs) {
        Log::Warning(LogNetConn,
                     "Nothing was sent for {Ms} ms; the receive thread kept {Count} connections "
                     "alive with {Pings} pings",
                     report.stallNs / NetMsToNs(1), report.connectionCount, report.pingCount);
    }
}

Result<void> NetEndpoint::TryRebind() noexcept {
    NetJobRunner::RequireOutsideJob("NetEndpoint was asked to rebind while packets are written");
    if (!IsReady()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const bool wasReceiving = receiveLane_ && receiveLane_->IsRunning();
    PauseReceiving();
    auto rebound = socket_->TryRebind();
    if (rebound) {
        // 앞의 오류는 옛 소켓의 것이다.
        socketError_ = ErrorCode::None;
        if (receiveLane_) {
            receiveLane_->ForgetError();
        }
    }

    if (wasReceiving) {
        // 다시 읽지 못하는 것은 다음 Receive가 알린다. 소켓은 새것이다.
        (void)TryResumeReceiving();
    }

    return rebound;
}

void NetEndpoint::PauseReceiving() noexcept {
    NetJobRunner::RequireOutsideJob("NetEndpoint was asked to pause while packets are written");
    if (receiveLane_) {
        receiveLane_->Pause();
    }
}

Result<void> NetEndpoint::TryResumeReceiving() noexcept {
    NetJobRunner::RequireOutsideJob("NetEndpoint was asked to resume while packets are written");
    return receiveLane_ ? receiveLane_->Resume() : Result<void>::Success();
}

uint64 NetEndpoint::LaneTotal(const NetStat& stat) const noexcept {
    return lane_.Total(stat) + (receiveLane_ ? receiveLane_->Stats().Total(stat) : 0);
}

void NetEndpoint::CloseAll(NetCloseReason reason, StringView text) noexcept {
    for (UniquePtr<NetConnection>& connection : connections_) {
        connection->Close(reason, text);
    }
}

void NetEndpoint::RecordClosed(NetConnection& connection, uint64 nowNs) noexcept {
    NetClosedConnection& entry = closed_[closedCount_ % closed_.Size()];
    const NetStatBlock& stats = connection.Stats();
    entry.id = connection.Id();
    entry.address = connection.RemoteAddress();
    entry.startNs = connection.StartNs();
    entry.endNs = nowNs;
    entry.sentPackets = stats.Total(StatPacketSent);
    entry.receivedPackets = stats.Total(StatPacketRecv);
    entry.sentBytes = stats.Total(StatPacketSentBytes);
    entry.receivedBytes = stats.Total(StatPacketRecvBytes);
    entry.lostPackets = stats.Total(StatPacketLost);
    entry.rttMs =
        static_cast<double>(connection.Rtt().SmoothedNs()) / EndpointNanosecondsPerMillisecond;
    entry.reason = connection.CloseReason();
    entry.closedByPeer = connection.IsClosedByPeer();
    ++closedCount_;
    Log::Info(LogNetConn,
              "Connection {Id} closed: {Reason} by {Side}, text '{Text}', sent {Sent}, received "
              "{Received}, lost {Lost}, rtt {Rtt} ms",
              entry.id, NetCloseReasonName(entry.reason), entry.closedByPeer ? "peer" : "local",
              connection.CloseText(), entry.sentPackets, entry.receivedPackets, entry.lostPackets,
              entry.rttMs);
    entry.events = Move(connection.events_);
    for (uint32 index = 0; index < entry.events.Count(); ++index) {
        char storage[EndpointEventTextBytes];
        FixedStringBuilder text{Span<char>(storage)};
        (void)AppendNetConnectionEvent(text, entry.events.At(index), entry.startNs);
        if (IsAbnormalClose(entry.reason)) {
            Log::Info(LogNetConn, "Connection {Id} event {Event}", entry.id, text.View());
        } else {
            Log::Debug(LogNetConn, "Connection {Id} event {Event}", entry.id, text.View());
        }
    }
}

void NetEndpoint::RemoveClosed(uint64 nowNs) noexcept {
    RewriteKept();
    usize index = 0;
    while (index < connections_.Size()) {
        NetConnection& connection = *connections_[index];
        if (connection.state_ != NetConnectionState::Closed) {
            ++index;
            continue;
        }

        if (connection.isKept_) {
            // 앞의 알림에서 닫혔다. lane이 보고 있는 것을 없애지 않는다.
            RewriteKept();
        }

        ROCKS_ASSERT(!connection.isKept_);
        for (NetReceivedPacket* packet : connection.queue_) {
            ReturnPacket(packet);
        }

        connection.queue_.Clear();
        if (observer_ != nullptr) {
            observer_->OnConnectionClosed(*this, connection);
        }

        RecordClosed(connection, nowNs);
        (void)byIndex_.Erase(connection.localIndex_);
        publisher_.Detach(connection.stats_);
        (void)connections_.TryRemoveAt(index);
    }
}

} // namespace rocks::net
