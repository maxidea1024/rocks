#include "../Private/NetLaneKeepAlive.h"

#include "NetJobTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Crypto/KeyId.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetSocketStats.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetPacketWriter.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>

// 서버의 게임 스레드가 멈춘 동안 수신 lane이 연결을 살린다(Docs/Design/GameNetworking 7.53절).
// 시각은 가상이고 멈춰 세운 lane을 tick마다 한 바퀴 돌린다. 저 혼자 도는 lane을 쓰는 시험은 때가
// 아니라 일어난 일을 기다린다.
namespace rocks::net::test {
namespace net_lane_keep_alive_tests_file {
namespace {

constexpr uint32 TicksPerSecond = 60;
constexpr uint32 PingsPerSecond = 4; // 기본 간격은 250 ms다
constexpr uint64 HangLimitMs = 60'000;

struct Party : public NetConnectionClient {
    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader& reader) noexcept override {
        (void)reader.ReadBits(32);
        ++frames;
        return NetFrameOutcome::Accepted;
    }

    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept override {
        ++messages;
        return NetFrameOutcome::Accepted;
    }

    bool WriteFrames(NetConnection&, NetPacketWriter& packet, uint32) noexcept override {
        if (isWriting) {
            packet.BeginFrame(NetFrameKind::Datagram).WriteBits(7, 32);
            CHECK(packet.EndFrame());
        }

        return false;
    }

    void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override {
        opened += state == NetConnectionState::Open ? 1 : 0;
        if (state == NetConnectionState::Closed) {
            ++closed;
            reason = connection.CloseReason();
        }
    }

    void OnStabilityChanged(NetConnection&, bool isUnstable) noexcept override {
        unstable += isUnstable ? 1 : 0;
    }

    uint32 frames = 0;
    uint32 messages = 0;
    uint32 opened = 0;
    uint32 closed = 0;
    uint32 unstable = 0;
    NetCloseReason reason = NetCloseReason::None;
    bool isWriting = false;
};

struct Meeting {
    bool Open(NetConnectionBedDesc desc) noexcept {
        desc.receiveMode = NetReceiveMode::Lane;
        return bed.TryInitialize(desc, server, client) && bed.TryConnectAll() &&
               bed.RunUntil(
                   [this]() noexcept {
                       return server.opened == bed.ClientCount() &&
                              client.opened == bed.ClientCount();
                   },
                   6 * TicksPerSecond);
    }

    NetConnection& ServerSide(uint32 id = 1) noexcept {
        return *bed.Server().FindConnection(id);
    }

    uint64 Pings() noexcept {
        return bed.Server().LaneTotal(StatSocketLanePings);
    }

    // 멈춘 동안 lane이 보낸 수다.
    uint64 Stall(uint32 ticks) noexcept {
        const uint64 before = Pings();
        bed.StallServer(ticks);
        return Pings() - before;
    }

    Party server;
    Party client;
    NetConnectionBed bed; // party보다 먼저 없어진다
};

uint32 CountOf(const NetConnection& connection, NetConnectionEventKind kind,
               NetConnectionEvent* last = nullptr) noexcept {
    uint32 count = 0;
    const NetConnectionEventLog& events = connection.Events();
    for (uint32 index = 0; index < events.Count(); ++index) {
        if (events.At(index).kind == kind) {
            ++count;
            if (last != nullptr) {
                *last = events.At(index);
            }
        }
    }

    return count;
}

template <class Done>
bool WaitUntil(Done&& done) noexcept {
    const uint64 startMs = platform::MonotonicMilliseconds();
    while (!done()) {
        if (platform::MonotonicMilliseconds() - startMs > HangLimitMs) {
            return false;
        }

        platform::YieldThread();
    }

    return true;
}

} // namespace

// 시한이 10초인 클라이언트는 서버가 30초 멈춘 것을 알지 못한다. 줄이 찬 채로도 같다.
TEST(NetLaneKeepAlive_AStalledServerHoldsItsClients) {
    constexpr uint32 ClientCount = 3;
    constexpr uint32 Seconds = 30;
    for (const uint32 capacity : {256U, 16'384U}) {
        Meeting meeting;
        REQUIRE(meeting.Open({.clientCount = ClientCount, .receiveQueueCapacity = capacity}));
        NetConnectionBed& bed = meeting.bed;
        meeting.client.isWriting = true;
        bed.Run(TicksPerSecond);
        const uint64 sentBefore = meeting.ServerSide().Stats().Total(StatPacketSent);
        const uint64 bytesBefore = meeting.ServerSide().Stats().Total(StatPacketSentBytes);
        const uint64 stalledNs = bed.NowNs();
        const uint64 pings = meeting.Stall(Seconds * TicksPerSecond);
        CHECK(pings % ClientCount == 0);
        const uint64 each = pings / ClientCount;
        CHECK((each >= Seconds * PingsPerSecond - 8 && each <= Seconds * PingsPerSecond));
        CHECK((meeting.client.unstable == 0 && meeting.client.closed == 0));
        // 찬 채로 거듭 깨어도 한 번 멈춘 것이다.
        CHECK(bed.Server().LaneTotal(StatSocketRecvQueueFull) == (capacity == 256 ? 1 : 0));

        // 풀린 뒤 이어진다. 거둔 수는 첫 받기에 나타난다.
        const uint64 handledNs = bed.NowNs();
        REQUIRE(bed.Server().Receive(bed.Tick()));
        const NetStatBlock& stats = meeting.ServerSide().Stats();
        CHECK(stats.Total(StatPacketSent) == sentBefore + each);
        CHECK(stats.Total(StatPacketSentBytes) == bytesBefore + each * 38);
        NetConnectionEvent event;
        CHECK(CountOf(meeting.ServerSide(), NetConnectionEventKind::KeptAlive, &event) == 1);
        CHECK((event.second == each && event.timeNs == handledNs));
        CHECK(event.first >= (handledNs - stalledNs) / 1'000'000);
        CHECK(event.first <= (handledNs - stalledNs) / 1'000'000 + 20);

        const uint8 message[] = {1, 2, 3};
        bed.Server().ForEachConnection([&](NetConnection& connection) noexcept {
            CHECK(connection.TrySendMessage(Span<const uint8>(message)));
        });
        for (uint32 index = 0; index < ClientCount; ++index) {
            REQUIRE(bed.ClientConnection(index)->TrySendMessage(Span<const uint8>(message)));
        }

        bed.Run(12 * TicksPerSecond);
        CHECK((meeting.client.messages == ClientCount && meeting.server.messages == ClientCount));
        CHECK((meeting.client.closed == 0 && meeting.server.closed == 0));
        CHECK(meeting.client.unstable == 0);
        CHECK(CountOf(meeting.ServerSide(), NetConnectionEventKind::KeptAlive) == 1);
        for (uint32 index = 0; index < ClientCount; ++index) {
            const NetConnection& client = *bed.ClientConnection(index);
            const NetConnection& server = meeting.ServerSide(index + 1);
            CHECK(client.Stats().Total(StatPacketLate) == 0);
            CHECK(client.Stats().Total(StatPacketDuplicate) == 0);
            CHECK(client.Stats().Total(StatConnOpenFailed) == 0);
            CHECK(server.Stats().Total(StatConnViolations) == 0);
            // Ping의 ACK는 왕복 시간의 표본이 아니다.
            CHECK(server.Rtt().SmoothedNs() < 60'000'000);
        }
    }
}

// 간격보다 짧은 멈춤에는 나서지 않고, 1초보다 짧은 멈춤은 이벤트를 남기지 않는다.
TEST(NetLaneKeepAlive_ShortStallsAreLeftAlone) {
    Meeting meeting;
    REQUIRE(meeting.Open({}));
    for (uint32 round = 0; round < 20; ++round) {
        CHECK(meeting.Stall(13) == 0);
        meeting.bed.Step();
    }

    CHECK(meeting.Stall(TicksPerSecond / 2) == 2);
    meeting.bed.Run(TicksPerSecond);
    CHECK(CountOf(meeting.ServerSide(), NetConnectionEventKind::KeptAlive) == 0);
    CHECK(meeting.Pings() == 2);

    // 받기만 이어지는 것도 멈춘 것이다. 보내지 않으면 상대가 살지 못한다.
    for (uint32 tick = 0; tick < 3 * TicksPerSecond; ++tick) {
        meeting.bed.StallServer(1);
        REQUIRE(meeting.bed.Server().Receive(meeting.bed.Tick()));
    }

    CHECK(meeting.Pings() >= 3 * PingsPerSecond - 2);
    CHECK(meeting.client.unstable == 0);
}

// 돌아오지 않는 서버는 접속자를 영영 붙잡지 않는다. 상한은 마지막으로 돈 때부터다.
TEST(NetLaneKeepAlive_StopsAtTheLimit) {
    Meeting meeting;
    REQUIRE(meeting.Open({.stallLimitMs = 5'000}));
    const uint64 pings = meeting.Stall(8 * TicksPerSecond);
    CHECK((pings >= 5 * PingsPerSecond - 2 && pings <= 5 * PingsPerSecond));
    CHECK((meeting.client.closed == 0 && meeting.client.unstable == 1));
    CHECK(meeting.Stall(8 * TicksPerSecond) == 0);
    CHECK((meeting.client.closed == 1 && meeting.client.reason == NetCloseReason::Timeout));

    Meeting never;
    REQUIRE(never.Open({.stallLimitMs = 0}));
    CHECK(never.Stall(3 * TicksPerSecond) == 0);

    // 받기만 하고 있으면 상한이 지나지 않는다.
    Meeting reading;
    REQUIRE(reading.Open({.stallLimitMs = 1'000}));
    for (uint32 tick = 0; tick < 4 * TicksPerSecond; ++tick) {
        reading.bed.StallServer(1);
        REQUIRE(reading.bed.Server().Receive(reading.bed.Tick()));
    }

    CHECK(reading.Pings() >= 4 * PingsPerSecond - 2);

    // 보내기만 하고 있어도 같다.
    Meeting sending;
    REQUIRE(sending.Open({.stallLimitMs = 1'000}));
    for (uint32 tick = 0; tick < 2 * TicksPerSecond; ++tick) {
        sending.bed.StallServer(1);
        REQUIRE(sending.bed.Server().Send(sending.bed.Tick()));
    }

    CHECK(sending.Pings() == 0);
    CHECK(sending.Stall(TicksPerSecond / 2) == 1);
}

// 송신 버퍼가 찬 채 멈췄다. 들고 있던 것이 다 나가기 앞에는 Ping이 없고, 나가면 앞지르지 않는다.
TEST(NetLaneKeepAlive_HeldPacketsGoFirst) {
    Meeting meeting;
    REQUIRE(meeting.Open({}));
    NetConnectionBed& bed = meeting.bed;
    meeting.server.isWriting = true;
    bed.Run(TicksPerSecond);
    const NetAddress server = bed.Server().LocalAddress();
    REQUIRE(bed.Network().SetSending(server, NetMemorySending::Blocked));
    bed.Run(5);
    const uint32 framesBefore = meeting.client.frames;
    CHECK(meeting.Stall(TicksPerSecond) == 0);
    CHECK(meeting.client.frames == framesBefore);
    // 자리가 하나씩 나는 동안에도 남은 것이 있으면 Ping은 없다.
    REQUIRE(bed.Network().SetSending(server, NetMemorySending::OnePerCall));
    CHECK(meeting.Stall(TicksPerSecond / 2) == 0);
    CHECK((meeting.client.frames > framesBefore && meeting.client.frames < framesBefore + 5));
    REQUIRE(bed.Network().SetSending(server, NetMemorySending::Open));
    CHECK(meeting.Stall(TicksPerSecond) >= PingsPerSecond - 1);
    CHECK(meeting.client.frames == framesBefore + 5);
    bed.Run(TicksPerSecond);
    const NetStatBlock& stats = bed.ClientConnection(0)->Stats();
    CHECK((stats.Total(StatPacketLate) == 0 && stats.Total(StatPacketDuplicate) == 0));
    CHECK(meeting.ServerSide().Stats().Total(StatConnViolations) == 0);

    // 들고 있던 것 없이 막히면 Ping은 버린다. 빈 번호는 위반이 아니다.
    REQUIRE(bed.Network().SetSending(server, NetMemorySending::Blocked));
    const uint64 dropped = bed.Server().LaneTotal(StatSocketSendDropped);
    CHECK(meeting.Stall(TicksPerSecond) == 0);
    CHECK(bed.Server().LaneTotal(StatSocketSendDropped) >= dropped + PingsPerSecond - 1);
    CHECK(CountOf(meeting.ServerSide(), NetConnectionEventKind::KeptAlive) == 1);
    REQUIRE(bed.Network().SetSending(server, NetMemorySending::Open));
    bed.Run(TicksPerSecond);
    CHECK(CountOf(meeting.ServerSide(), NetConnectionEventKind::KeptAlive) == 1);
    CHECK((meeting.server.closed == 0 && meeting.client.closed == 0));
    CHECK(meeting.ServerSide().Stats().Total(StatConnViolations) == 0);
}

// 목록은 지금 열려 있는 연결과 지금 주소다.
TEST(NetLaneKeepAlive_FollowsTheConnections) {
    Meeting meeting;
    NetConnectionBedDesc desc;
    desc.clientCount = 2;
    desc.receiveMode = NetReceiveMode::Lane;
    REQUIRE(meeting.bed.TryInitialize(desc, meeting.server, meeting.client));
    NetConnectionBed& bed = meeting.bed;
    NetEndpoint& server = bed.Server();
    REQUIRE(bed.Client(0).TryConnect(server.LocalAddress(), server.PublicKey()));
    CHECK(meeting.Stall(TicksPerSecond) == 0); // 연결이 없다
    REQUIRE(bed.RunUntil([&]() noexcept { return meeting.client.opened == 1; }, TicksPerSecond));

    // 받기에서 막 열렸고 보낸 적이 없다.
    bed.StallServer(1);
    REQUIRE(server.Receive(bed.Tick()));
    REQUIRE(meeting.server.opened == 1);
    CHECK(meeting.Stall(3 * TicksPerSecond) >= 3 * PingsPerSecond - 1);
    CHECK(meeting.client.unstable == 0);
    bed.Run(TicksPerSecond);

    // 새 주소로 옮긴 뒤에는 거기로 보낸다.
    REQUIRE(bed.Client(0).TryRebind());
    meeting.client.isWriting = true;
    // 주소를 옮긴 받기와 그 뒤의 보내기 사이에서 멈춘다.
    for (uint32 tick = 0; tick < TicksPerSecond; ++tick) {
        bed.StallServer(1);
        REQUIRE(server.Receive(bed.Tick()));
        if (meeting.ServerSide().Stats().Total(StatPathMigrated) != 0) {
            break;
        }

        REQUIRE(server.Send(bed.Tick()));
    }

    REQUIRE(meeting.ServerSide().Stats().Total(StatPathMigrated) == 1);
    CHECK(meeting.Stall(3 * TicksPerSecond) >= 3 * PingsPerSecond - 1);
    CHECK(meeting.client.unstable == 0);

    // 닫기 시작한 것은 다음에 목록을 쓸 때 빠진다.
    meeting.ServerSide().Close(NetCloseReason::Kicked);
    CHECK(meeting.Stall(TicksPerSecond) != 0);
    REQUIRE(server.Receive(bed.Tick()));
    CHECK(meeting.Stall(TicksPerSecond) == 0);
    bed.Run(TicksPerSecond);
    CHECK((server.ConnectionCount() == 0 && meeting.Stall(TicksPerSecond) == 0));
    const NetClosedConnection* closed = server.ClosedConnection(0);
    REQUIRE(closed != nullptr);
    CHECK(closed->sentPackets > meeting.Pings());

    // 클라이언트의 lane은 살리지 않는다. 자기 게임 스레드가 멈췄으면 서버의 시한이 정한다.
    REQUIRE(bed.Client(1).TryConnect(server.LocalAddress(), server.PublicKey()));
    REQUIRE(bed.RunUntil([&]() noexcept { return meeting.server.opened == 2; }, TicksPerSecond));
    for (uint32 tick = 0; tick < TicksPerSecond; ++tick) {
        REQUIRE(bed.Client(1).TryResumeReceiving());
        bed.Client(1).PauseReceiving();
        bed.Network().Advance(16'666'667);
    }

    CHECK(bed.Client(1).LaneTotal(StatSocketLanePings) == 0);
}

namespace {

// 하나가 닫혔다는 알림에서 다른 하나를 곧장 닫는다.
struct Undertaker final : public NetEndpointObserver {
    void OnConnectionClosed(NetEndpoint& endpoint, NetConnection& connection) noexcept override {
        ++closed;
        sent += connection.Stats().Total(StatPacketSent);
        if (NetConnection* other = endpoint.FindConnection(connection.Id() + 1)) {
            other->Close(NetCloseReason::Timeout);
        }
    }

    uint32 closed = 0;
    uint64 sent = 0;
};

} // namespace

TEST(NetLaneKeepAlive_NeverHoldsARemovedConnection) {
    Meeting meeting;
    REQUIRE(meeting.Open({.clientCount = 4}));
    NetConnectionBed& bed = meeting.bed;
    Undertaker undertaker;
    bed.Server().SetObserver(&undertaker);
    const uint64 pings = meeting.Stall(2 * TicksPerSecond);
    CHECK(pings != 0);
    meeting.ServerSide(1).Close(NetCloseReason::Timeout);
    REQUIRE(bed.Server().Receive(bed.Tick()));
    CHECK((undertaker.closed == 4 && bed.Server().ConnectionCount() == 0));
    CHECK(undertaker.sent >= pings);
    CHECK(meeting.Stall(2 * TicksPerSecond) == 0);
    bed.Server().SetObserver(nullptr);
}

namespace {

// 처음 받은 것을 처리하다가 멈춘다.
struct Dawdler final : public Party {
    NetFrameOutcome OnFrame(NetConnection& connection, NetFrameKind kind,
                            NetBitReader& reader) noexcept override {
        if (bed != nullptr) {
            NetConnectionBed& stalled = *bed;
            bed = nullptr;
            const uint64 before = stalled.Server().LaneTotal(StatSocketLanePings);
            stalled.StallServer(3 * TicksPerSecond);
            pings = stalled.Server().LaneTotal(StatSocketLanePings) - before;
        }

        return Party::OnFrame(connection, kind, reader);
    }

    NetConnectionBed* bed = nullptr;
    uint64 pings = 0;
};

} // namespace

// 막 열린 연결의 첫 패킷을 처리하다가 멈춰도 그 연결을 살린다.
TEST(NetLaneKeepAlive_HoldsAConnectionThatJustOpened) {
    Dawdler server;
    Party client;
    client.isWriting = true;
    NetConnectionBed bed;
    NetConnectionBedDesc desc;
    desc.receiveMode = NetReceiveMode::Lane;
    REQUIRE((bed.TryInitialize(desc, server, client) && bed.TryConnectAll()));
    server.bed = &bed;
    REQUIRE(bed.RunUntil([&]() noexcept { return server.frames != 0; }, TicksPerSecond));
    CHECK(server.pings >= 3 * PingsPerSecond - 1);
    bed.Run(TicksPerSecond);
    CHECK((client.unstable == 0 && client.closed == 0 && server.closed == 0));
}

// 멈춘 동안 그 연결에서 온 것이 없어도 이벤트의 시각은 거둔 때다.
TEST(NetLaneKeepAlive_EventsHaveTheTimeOfCollecting) {
    Meeting meeting;
    REQUIRE(meeting.Open({}));
    NetConnectionBed& bed = meeting.bed;
    bed.Run(TicksPerSecond);
    REQUIRE(bed.Network().SetSending(bed.Client(0).LocalAddress(), NetMemorySending::Blocked));
    CHECK(meeting.Stall(2 * TicksPerSecond) != 0);
    REQUIRE(bed.Server().Receive(bed.Tick()));
    NetConnectionEvent event;
    CHECK(CountOf(meeting.ServerSide(), NetConnectionEventKind::KeptAlive, &event) == 1);
    CHECK(event.timeNs == bed.NowNs());
}

// 연결이 한 묶음보다 많아도 모두에게 간다. 번호를 다 쓴 연결은 건너뛴다.
TEST(NetLaneKeepAlive_ReachesEveryConnection) {
    constexpr uint32 ClientCount = 70;
    Meeting meeting;
    NetConnectionBedDesc desc;
    desc.clientCount = ClientCount;
    desc.handshake.prefixBurst = 1'000;
    REQUIRE(meeting.Open(desc));
    NetConnectionBed& bed = meeting.bed;
    bed.Run(10);
    const uint64 pings = meeting.Stall(3 * TicksPerSecond);
    CHECK((pings % ClientCount == 0 && pings >= (3 * PingsPerSecond - 1) * ClientCount));
    CHECK(meeting.client.unstable == 0);
    bed.Run(2);
    detail::NetConnectionTestAccess::UseUpNumbers(meeting.ServerSide(3));
    const uint64 fewer = meeting.Stall(TicksPerSecond);
    CHECK((fewer != 0 && fewer % (ClientCount - 1) == 0));
    bed.Run(TicksPerSecond);
    CHECK((meeting.server.closed == 1 && meeting.server.reason == NetCloseReason::InternalError));
}

// 서버가 스스로 건 연결은 받는 쪽이 살린다.
TEST(NetLaneKeepAlive_OutgoingConnectionsAreNotKept) {
    Meeting meeting;
    REQUIRE(meeting.Open({}));
    NetConnectionBed& bed = meeting.bed;
    REQUIRE(bed.Server().TryConnect(bed.Server().LocalAddress(), bed.Server().PublicKey()));
    REQUIRE(bed.RunUntil([&]() noexcept { return meeting.server.opened == 3; }, TicksPerSecond));
    bed.Run(10);
    // 받은 둘만 센다.
    CHECK(meeting.Stall(TicksPerSecond) == 2 * PingsPerSecond);
    bed.Run(2);
    CHECK(meeting.server.closed == 0);
}

// lane의 송신이 실패하면 읽기가 실패한 것과 같다. 다시 열면 이어진다.
TEST(NetLaneKeepAlive_SocketErrorsReachTheNextReceive) {
    Meeting meeting;
    REQUIRE(meeting.Open({}));
    NetConnectionBed& bed = meeting.bed;
    // 읽기는 되므로 여기서 나오는 오류는 lane이 보내다 만난 것이다.
    REQUIRE(bed.Network().SetSending(bed.Server().LocalAddress(), NetMemorySending::Failing));
    CHECK(meeting.Stall(TicksPerSecond) == 0);
    CHECK(bed.Server().Receive(bed.Tick()).Error() == ErrorCode::IoError);
    REQUIRE(bed.Server().TryRebind());
    CHECK(meeting.Stall(TicksPerSecond) != 0);
    CHECK(bed.Server().Receive(bed.Tick()));
}

namespace {

// 송신 도중에 다른 스레드의 lane이 읽는 것을 기다린다.
struct Holder final : public Party {
    bool WriteFrames(NetConnection&, NetPacketWriter&, uint32) noexcept override {
        if (endpoint == nullptr) {
            return false;
        }

        const uint64 pings = endpoint->LaneTotal(StatSocketLanePings);
        const uint8 raw[] = {200, 1};
        const NetSendDatagram datagram{endpoint->LocalAddress(), Span<const uint8>(raw)};
        for (uint32 round = 0; round < 50; ++round) {
            const uint64 received = endpoint->LaneTotal(StatSocketRecvDatagrams);
            network->Advance(5'000'000);
            CHECK(sender->TrySend(Span<const NetSendDatagram>(&datagram, 1), stats));
            hasRead = hasRead && WaitUntil([&]() noexcept {
                          return endpoint->LaneTotal(StatSocketRecvDatagrams) > received;
                      });
        }

        // 문을 쥐고 있으므로 하나도 끼어들지 못한다.
        CHECK(endpoint->LaneTotal(StatSocketLanePings) == pings);
        endpoint = nullptr;
        return false;
    }

    NetEndpoint* endpoint = nullptr;
    NetMemoryNetwork* network = nullptr;
    NetSocket* sender = nullptr;
    NetStatBlock stats;
    bool hasRead = true;
};

} // namespace

// 게임 스레드가 송신 안에서 멈추면 살리지는 못하지만 읽기는 이어진다.
TEST(NetLaneKeepAlive_ReadsOnWhileTheGateIsHeld) {
    Holder server;
    Party client;
    NetConnectionBed bed;
    NetConnectionBedDesc desc;
    desc.receiveMode = NetReceiveMode::Lane;
    desc.stallPingMs = 1;
    REQUIRE((bed.TryInitialize(desc, server, client) && bed.TryConnectAll()));
    REQUIRE(bed.RunUntil([&]() noexcept { return server.opened == 1; }, TicksPerSecond));
    NetSocketDesc socketDesc;
    socketDesc.memoryNetwork = &bed.Network();
    auto sender = NetSocket::TryOpen(socketDesc);
    REQUIRE(sender);
    server.network = &bed.Network();
    server.sender = &sender.Value();
    server.endpoint = &bed.Server();
    REQUIRE(bed.Server().TryResumeReceiving());
    REQUIRE(bed.Server().Send(bed.Tick()));
    CHECK((server.hasRead && server.endpoint == nullptr));
    // 놓으면 다시 나선다.
    const uint64 pings = bed.Server().LaneTotal(StatSocketLanePings);
    bed.Network().Advance(5'000'000);
    CHECK(
        WaitUntil([&]() noexcept { return bed.Server().LaneTotal(StatSocketLanePings) > pings; }));
    bed.Server().PauseReceiving();
}

// 게임 스레드가 쉬지 않고 보내고 받고 연결을 더하고 없애는 동안 lane이 1 ms마다 나선다. 번호가
// 겹치면 복호가 실패하거나 중복으로 버려진다.
TEST(NetLaneKeepAlive_SharesTheGateWithTheGameThread) {
    constexpr uint32 ClientCount = 6;
    constexpr uint32 Rounds = 60;
    constexpr uint32 Turns = 40;
    Meeting meeting;
    NetConnectionBedDesc desc;
    desc.clientCount = ClientCount;
    desc.stallPingMs = 1;
    desc.handshake.prefixPerSecond = 100'000;
    desc.handshake.prefixBurst = 100'000;
    REQUIRE(meeting.Open(desc));
    NetConnectionBed& bed = meeting.bed;
    NetEndpoint& server = bed.Server();
    meeting.server.isWriting = true;
    meeting.client.isWriting = true;
    REQUIRE(server.TryResumeReceiving());
    uint64 failed = 0;
    uint64 violations = 0;
    const auto count = [&](NetEndpoint& endpoint) noexcept {
        failed += endpoint.LaneTotal(StatCryptoOpenFailed);
        failed += endpoint.LaneTotal(StatCryptoReplayRejected);
    };
    for (uint32 round = 0; round < Rounds; ++round) {
        for (uint32 turn = 0; turn < Turns; ++turn) {
            for (uint32 index = 0; index < ClientCount; ++index) {
                NetEndpoint& client = bed.Client(index);
                REQUIRE(client.TryResumeReceiving());
                client.PauseReceiving();
                REQUIRE((client.Receive(bed.Tick()) && client.Send(bed.Tick())));
            }

            REQUIRE((server.Receive(bed.Tick()) && server.Send(bed.Tick())));
            bed.Network().Advance(2'000'000);
        }

        const uint64 pings = meeting.Pings();
        bed.Network().Advance(5'000'000);
        REQUIRE(WaitUntil([&]() noexcept { return meeting.Pings() > pings; }));
        server.ForEachConnection([&](NetConnection& connection) noexcept {
            violations += connection.Stats().Total(StatConnViolations);
        });

        // 하나가 나가고 다시 들어온다.
        const uint32 leaver = round % ClientCount;
        if (NetConnection* connection = bed.ClientConnection(leaver)) {
            CHECK(connection->Stats().Total(StatPacketLate) == 0);
            connection->Close(round % 2 == 0 ? NetCloseReason::Quit : NetCloseReason::Timeout);
        }

        REQUIRE(bed.Client(leaver).TryConnect(server.LocalAddress(), server.PublicKey()));
    }

    server.PauseReceiving();
    count(server);
    for (uint32 index = 0; index < ClientCount; ++index) {
        count(bed.Client(index));
    }

    CHECK((failed == 0 && violations == 0));
    CHECK((meeting.server.opened > ClientCount + Rounds / 2 && meeting.client.frames > 1'000));
}

TEST(NetLaneKeepAlive_OpeningFailsWithoutMemory) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    const ScopedNetAllocatorOverride scope(failing);
    REQUIRE(TryRegisterNetTransportStats());
    const auto open = [](NetEndpoint& endpoint, NetMemoryNetwork& network, Party& party,
                         uint32 stallPingMs, rocks::test::NFailAllocator* failAt,
                         uint64 attempt) noexcept {
        auto keyId = crypto::TryNewKeyId();
        auto key = crypto::ChannelServerKey::TryGenerate(keyId.Value());
        NetEndpointDesc desc;
        desc.socket.memoryNetwork = &network;
        desc.receiveMode = NetReceiveMode::Lane;
        desc.receiveQueueCapacity = 32;
        desc.serverKey = Move(key.Value());
        desc.stallPingMs = stallPingMs;
        if (failAt != nullptr) {
            failAt->FailOnAttempt(attempt);
        }

        return endpoint.TryInitialize(Move(desc), party);
    };
    bool isFinished = false;
    for (uint64 attempt = 1; attempt < 200 && !isFinished; ++attempt) {
        Party party;
        NetMemoryNetwork network;
        REQUIRE(network.TryInitialize({}));
        NetEndpoint endpoint;
        auto opened = open(endpoint, network, party, 250, &failing, attempt);
        isFinished = failing.Attempts() < attempt;
        failing.DisableFailure();
        CHECK(isFinished == opened.IsOk());
        CHECK((isFinished || opened.Error() == ErrorCode::OutOfMemory));
        CHECK((isFinished || !endpoint.Receive(NetTick{1})));
    }

    CHECK(isFinished);
    Party party;
    NetMemoryNetwork network;
    REQUIRE(network.TryInitialize({}));
    NetEndpoint endpoint;
    CHECK(open(endpoint, network, party, 0, nullptr, 0).Error() == ErrorCode::InvalidArgument);
}

} // namespace net_lane_keep_alive_tests_file
} // namespace rocks::net::test
