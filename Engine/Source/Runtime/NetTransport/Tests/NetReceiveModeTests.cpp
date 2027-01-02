#include "NetJobTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Crypto/KeyId.h>
#include <NetBase/NetMemory.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetSocket/NetSocketStats.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetPacketWriter.h>
#include <TestSupport/NFailAllocator.h>

// 끝점이 수신 lane의 줄에서 꺼내 처리하는 것이다(Docs/Design/GameNetworking 7.52절). 소켓에서 바로
// 읽는 것과 같아야 하고, 서버가 멈췄다 풀려도 멈춘 시간을 상대나 회선의 탓으로 돌리지 않아야 한다.
namespace rocks::net::test {
namespace net_receive_mode_tests_file {
namespace {

constexpr uint32 TicksPerSecond = 60;
constexpr uint8 RawTestKind = 200;

struct Party final : public NetConnectionClient {
    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader& reader) noexcept override {
        (void)reader.ReadBits(32);
        ++frames;
        return NetFrameOutcome::Accepted;
    }

    NetFrameOutcome OnMessage(NetConnection& connection,
                              Span<const uint8> message) noexcept override {
        ++messages;
        if (refuses) {
            CHECK(connection.TrySendMessage(message));
            connection.CloseAfterMessages(NetCloseReason::Rejected);
        }

        return NetFrameOutcome::Accepted;
    }

    bool WriteFrames(NetConnection& connection, NetPacketWriter& packet, uint32) noexcept override {
        if (!isWriting) {
            return false;
        }

        const uint32 value = ++written[connection.Id() % MostConnections];
        packet.BeginFrame(NetFrameKind::Datagram).WriteBits(value, 32);
        packet.Track({.kind = 1, .id = connection.Id(), .first = value});
        CHECK(packet.EndFrame());
        return value % 3 != 0;
    }

    void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override {
        opened += state == NetConnectionState::Open ? 1 : 0;
        if (state == NetConnectionState::Open) {
            connection.KeepCapturedMessages(); // 받은 메시지의 내용까지 견준다
        }

        if (state == NetConnectionState::Closed) {
            ++closed;
            reason = connection.CloseReason();
        }
    }

    static constexpr uint32 MostConnections = 16;
    uint32 written[MostConnections] = {};
    uint32 frames = 0;
    uint32 messages = 0;
    uint32 opened = 0;
    uint32 closed = 0;
    NetCloseReason reason = NetCloseReason::None;
    bool isWriting = false;
    bool refuses = false;
};

struct Meeting {
    bool Open(const NetConnectionBedDesc& desc) noexcept {
        return bed.TryInitialize(desc, server, client) && bed.TryConnectAll() &&
               bed.RunUntil(
                   [this]() noexcept {
                       return server.opened == bed.ClientCount() &&
                              client.opened == bed.ClientCount();
                   },
                   6 * TicksPerSecond);
    }

    NetConnection& ServerSide() noexcept {
        return *bed.Server().FindConnection(1);
    }

    Party server;
    Party client;
    NetConnectionBed bed; // party보다 먼저 없어진다
};

NetConnectionBedDesc LaneDesc() noexcept {
    NetConnectionBedDesc desc;
    desc.receiveMode = NetReceiveMode::Lane;
    return desc;
}

} // namespace

#if ROCKS_WITH_NET_CAPTURE
// 세 방식이 같은 패킷을 같은 때에 보내고 받는다. 키가 난수라 봉인하기 앞의 것을 견준다.
TEST(NetReceiveMode_EveryModeGivesTheSameResult) {
    constexpr uint32 ClientCount = 6;
    // 다른 모듈의 변수라 Modular에서는 주소가 상수식이 아니다.
    const NetStat* const Totals[] = {&StatSocketRecvDatagrams, &StatSocketRecvBytes,
                                     &StatSocketSentDatagrams, &StatSocketSentBytes,
                                     &StatSocketUnknownIndex,  &StatSocketUnknownType,
                                     &StatCryptoOpenFailed,    &StatCryptoReplayRejected};
    uint64 expected = 0;
    // 넷째는 한 tick에 오는 것보다 작은 줄을 거듭 채운다.
    constexpr struct {
        NetReceiveMode mode;
        uint32 capacity;
    } Ways[] = {{NetReceiveMode::Inline, 1},
                {NetReceiveMode::Stepped, 4096},
                {NetReceiveMode::Lane, 4096},
                {NetReceiveMode::Stepped, 2}};
    for (const auto& way : Ways) {
        Meeting meeting;
        NetConnectionBedDesc desc;
        desc.clientCount = ClientCount;
        desc.seed = 77;
        desc.connection.captureBytes = 256 << 10;
        desc.receiveMode = way.mode;
        desc.receiveQueueCapacity = way.capacity;
#if ROCKS_WITH_NET_SIMULATION
        desc.conditions = NetSimulationPresetConditions(NetSimulationPreset::Mobile);
#endif
        REQUIRE(meeting.Open(desc));
        NetConnectionBed& bed = meeting.bed;
        const uint64 originNs = bed.NowNs();
        meeting.server.isWriting = true;
        meeting.client.isWriting = true;
        for (uint32 step = 0; step < 6; ++step) {
            bed.Server().ForEachConnection([](NetConnection& connection) noexcept {
                const uint8 message[400] = {static_cast<uint8>(connection.Id())};
                CHECK(connection.TrySendMessage(Span<const uint8>(message)));
            });
            bed.Run(TicksPerSecond / 2);
        }

        uint64 digest = meeting.client.messages;
        CHECK((meeting.client.messages > 30 && meeting.server.frames > 1'000));
        const auto add = [&](NetEndpoint& endpoint) noexcept {
            for (const NetStat* stat : Totals) {
                digest = digest * 31 + endpoint.LaneTotal(*stat);
            }

            endpoint.ForEachConnection([&](NetConnection& connection) noexcept {
                digest = DigestStats(connection.Stats(), digest);
                digest = DigestEvents(connection.Events(), originNs, digest);
                const NetCaptureRing& ring = connection.Capture();
                CHECK(ring.Count() > 100);
                for (uint32 index = 0; index < ring.Count(); ++index) {
                    const NetCapturedPacket packet = ring.At(index);
                    digest = digest * 31 + packet.timeNs - originNs;
                    digest = digest * 31 + packet.number;
                    digest = digest * 31 + static_cast<uint64>(packet.direction);
                    digest = digest * 31 + packet.body.Size();
                    if (packet.body[0] == static_cast<uint8>(NetFrameKind::Open)) {
                        continue; // 난수인 연결 번호가 들어 있다
                    }

                    for (const uint8 value : packet.body) {
                        digest = digest * 31 + value;
                    }
                }
            });
        };
        add(bed.Server());
        for (uint32 index = 0; index < ClientCount; ++index) {
            add(bed.Client(index));
        }

        expected = expected == 0 ? digest : expected;
        CHECK(digest == expected);
        CHECK((bed.Server().LaneTotal(StatSocketRecvQueueFull) != 0) == (way.capacity == 2));
    }
}
#endif

// 서버가 30초 멈춘 동안 줄이 넘치거나, 한 번에 다 처리하지 못할 만큼 쌓인다. 살아 있는 연결은
// 유지되고 그동안 끊긴 연결은 닫힌다.
TEST(NetReceiveMode_AStalledServerKeepsItsConnections) {
    for (const uint32 capacity : {1'024U, 16'384U}) {
        Meeting meeting;
        NetConnectionBedDesc desc = LaneDesc();
        desc.clientCount = 5;
        desc.areClientsPatient = true;
        desc.receiveQueueCapacity = capacity;
        REQUIRE(meeting.Open(desc));
        NetConnectionBed& bed = meeting.bed;
        meeting.client.isWriting = true;
        REQUIRE(bed.Network().BreakSocket(bed.Client(4).LocalAddress()));
        bed.StallServer(30 * TicksPerSecond);
        auto received = bed.Server().Receive(bed.Tick());
        REQUIRE(received);
        CHECK(received.Value() == (capacity < 4'096 ? capacity : 4'096U));
        REQUIRE(bed.Server().Send(bed.Tick()));
        bed.Run(8 * TicksPerSecond);
        CHECK((meeting.server.closed == 0 && bed.Server().ConnectionCount() == 5));
        CHECK(meeting.ServerSide().State() == NetConnectionState::Open);
        bed.Run(4 * TicksPerSecond);
        CHECK((meeting.server.closed == 1 && bed.Server().ConnectionCount() == 4));
        CHECK(meeting.server.reason == NetCloseReason::Timeout);
        const uint32 frames = meeting.server.frames;
        bed.Run(TicksPerSecond);
        CHECK(meeting.server.frames > frames + 4 * 30);
    }
}

// 도착 시각은 직전 송신보다 이르다. 서버가 늦게 처리한 시간이 왕복 시간에 들어가지 않는다.
TEST(NetReceiveMode_ArrivalTimesMeasureTheNetwork) {
    double smoothedMs[2] = {};
    for (const bool hasLane : {false, true}) {
        Meeting meeting;
        NetConnectionBedDesc desc;
        desc.receiveMode = hasLane ? NetReceiveMode::Lane : NetReceiveMode::Inline;
        REQUIRE(meeting.Open(desc));
        meeting.client.isWriting = true;
        meeting.server.isWriting = true;
        for (uint32 round = 0; round < 60; ++round) {
            meeting.bed.StallServer(9);
            meeting.bed.Step();
        }

        const NetConnection& server = meeting.ServerSide();
        smoothedMs[hasLane ? 1 : 0] = static_cast<double>(server.Rtt().SmoothedNs()) / 1e6;
        CHECK(server.ReceivedBytesPerSecond(meeting.bed.NowNs()) > 60 * 20);
        CHECK(server.LossPercent(meeting.bed.NowNs()) == 0.0);
        CHECK(meeting.server.closed == 0);
        const NetConnectionEventLog& events = server.Events();
        for (uint32 index = 0; hasLane && index < events.Count(); ++index) {
            CHECK(events.At(index).kind != NetConnectionEventKind::RttSpike);
        }
    }

    CHECK((smoothedMs[0] > 100.0 && smoothedMs[1] < 40.0));
}

// 초당 한도는 도착한 시각으로 센다. 멈춘 동안 고르게 온 것은 몰려 온 것이 아니다. 넘었다고 알리는
// 이벤트는 처리한 시각이다.
TEST(NetReceiveMode_ReceiveLimitsFollowTheArrivals) {
    constexpr uint32 PerSecond = 3 * TicksPerSecond; // 한 tick에 패킷 셋을 쓴다
    for (const uint32 most : {PerSecond + 20, PerSecond / 2}) {
        Meeting meeting;
        NetConnectionBedDesc desc = LaneDesc();
        desc.connection.maxReceivePackets = most;
        desc.connection.receiveQueueCapacity = 1'024;
        desc.connection.floodSeconds = 100;
        REQUIRE(meeting.Open(desc));
        meeting.client.isWriting = true;
        meeting.bed.StallServer(5 * TicksPerSecond);
        const uint64 nowNs = meeting.bed.NowNs();
        NetConnection& server = meeting.ServerSide();
        REQUIRE(meeting.bed.Server().Receive(meeting.bed.Tick()));
        const bool isOver = most < PerSecond;
        CHECK((server.Stats().Total(StatConnRecvLimitDropped) != 0) == isOver);
        // 처리한 시각으로 세면 한 초의 한도를 넘는 수다.
        CHECK((isOver || meeting.server.frames > most + 50));
        uint32 limited = 0;
        const NetConnectionEventLog& events = server.Events();
        for (uint32 index = 0; index < events.Count(); ++index) {
            const NetConnectionEvent& event = events.At(index);
            if (event.kind == NetConnectionEventKind::ReceiveLimited) {
                ++limited;
                CHECK(event.timeNs == nowNs);
            }
        }

        CHECK((limited != 0) == isOver);
        CHECK(server.State() == NetConnectionState::Open);
    }
}

// 멈춘 동안 온 요청을 거절한다. 거절하는 메시지를 보낼 시간은 멈춘 시간과 무관하다.
TEST(NetReceiveMode_RefusalsAfterAStallReachThePeer) {
    for (const NetReceiveMode mode : {NetReceiveMode::Inline, NetReceiveMode::Lane}) {
        for (const bool isLater : {false, true}) {
            Meeting meeting;
            NetConnectionBedDesc desc;
            desc.receiveMode = mode;
            REQUIRE(meeting.Open(desc));
            meeting.server.refuses = !isLater;
            const uint8 request[] = {1, 2, 3};
            REQUIRE(meeting.bed.ClientConnection(0)->TrySendMessage(Span<const uint8>(request)));
            meeting.bed.StallServer(5 * TicksPerSecond);
            if (isLater) {
                // 받기와 보내기 사이의 게임 코드가 멈췄다가 거절한다.
                CHECK(meeting.ServerSide().TrySendMessage(Span<const uint8>(request)));
                meeting.ServerSide().CloseAfterMessages(NetCloseReason::Rejected);
                REQUIRE(meeting.bed.Server().Send(meeting.bed.Tick()));
            }

            meeting.bed.Run(TicksPerSecond);
            CHECK(meeting.client.messages == 1);
            CHECK(
                (meeting.client.closed == 1 && meeting.client.reason == NetCloseReason::Rejected));
        }
    }
}

TEST(NetReceiveMode_PathChecksStartWhenTheyAreHandled) {
    Meeting meeting;
    REQUIRE(meeting.Open(LaneDesc()));
    meeting.client.isWriting = true;
    REQUIRE(meeting.bed.Client(0).TryRebind());
    meeting.bed.StallServer(3 * TicksPerSecond);
    meeting.bed.Run(TicksPerSecond);
    const NetStatBlock& stats = meeting.ServerSide().Stats();
    CHECK((stats.Total(StatPathProbeFailed) == 0 && stats.Total(StatPathMigrated) == 1));
    CHECK(meeting.ServerSide().RemoteAddress() == meeting.bed.Client(0).LocalAddress());
}

// 옮기라는 답은 직전 송신보다 먼저 도착했지만 뒤에 처리된다. 그 송신은 옛 주소로 나가 사라졌고, 새
// 길의 손실이 아니다.
TEST(NetReceiveMode_PacketsToTheOldAddressAreNotLossesOfTheNew) {
    Meeting meeting;
    REQUIRE(meeting.Open(LaneDesc()));
    meeting.client.isWriting = true;
    meeting.server.isWriting = true;
    NetConnectionBed& bed = meeting.bed;
    const auto turn = [&]() noexcept {
        bed.StallServer(1); // 클라이언트가 돌고 서버의 lane이 읽는다
        REQUIRE(bed.Server().Send(bed.Tick()));
        REQUIRE(bed.Server().Receive(bed.Tick()));
    };
    for (uint32 tick = 0; tick < TicksPerSecond; ++tick) {
        turn();
    }

    REQUIRE(bed.Client(0).TryRebind());
    for (uint32 tick = 0; tick < 2 * TicksPerSecond; ++tick) {
        turn();
        CHECK(meeting.ServerSide().Stats().Total(StatPathMigrated) == 0 ||
              meeting.ServerSide().LossPercent(bed.NowNs()) == 0.0);
    }

    const NetStatBlock& stats = meeting.ServerSide().Stats();
    CHECK((stats.Total(StatPathMigrated) == 1 && stats.Total(StatPacketLost) > 0));
}

#if ROCKS_WITH_NET_SIMULATION
// 멈춘 뒤의 첫 송신은 와 있는 ACK를 읽기 앞이다. 확인된 것을 손실로 세지 않는다. 순서가 바뀌어
// 상대가 버린 것은 손실로 세고 ACK가 알린 수만큼 뺀다. 뺀 것이 손실과 같은 때에 놓여야 손실률이
// 0이다.
TEST(NetReceiveMode_LateNewsIsCountedWhenItIsHandled) {
    Meeting meeting;
    NetConnectionBedDesc desc = LaneDesc();
    desc.conditions.reorderPercent = 30.0F;
    REQUIRE(meeting.Open(desc));
    meeting.client.isWriting = true;
    meeting.server.isWriting = true;
    NetConnectionBed& bed = meeting.bed;
    for (uint32 round = 0; round < 20; ++round) {
        bed.StallServer(2 * TicksPerSecond);
        REQUIRE(bed.Server().Send(bed.Tick()));
        REQUIRE(bed.Server().Receive(bed.Tick()));
        CHECK(meeting.ServerSide().LossPercent(bed.NowNs()) == 0.0);
    }

    CHECK(meeting.ServerSide().Stats().Total(StatPacketLost) != 0);
    CHECK(meeting.ServerSide().Stats().Total(StatPacketAckUnknown) == 0);
    CHECK(bed.ClientConnection(0)->Stats().Total(StatPacketLate) != 0);
}
#endif

// 5초 넘게 멈춘 동안 온 Hello다. 키를 합의한 항목이 같은 frame에 지워지지 않는다.
TEST(NetReceiveMode_HandshakesStartWhenTheyAreHandled) {
    Meeting meeting;
    NetConnectionBedDesc desc = LaneDesc();
    desc.connection.handshakeTimeoutMs = 30'000;
    REQUIRE(meeting.bed.TryInitialize(desc, meeting.server, meeting.client));
    REQUIRE(meeting.bed.TryConnectAll());
    meeting.bed.StallServer(6 * TicksPerSecond);
    meeting.bed.Step();
    CHECK(meeting.bed.Server().HalfOpenCount() == 1);
    CHECK(meeting.bed.RunUntil([&]() noexcept { return meeting.client.opened == 1; },
                               TicksPerSecond));
    CHECK(meeting.bed.RunUntil([&]() noexcept { return meeting.server.opened == 1; },
                               TicksPerSecond));
}

// 열린 때는 처리한 시각이다. 도착한 때로 적으면 이력의 시각이 뒤로 간다.
TEST(NetReceiveMode_ConnectionsOpenWhenTheyAreHandled) {
    Meeting meeting;
    NetConnectionBedDesc desc = LaneDesc();
#if ROCKS_WITH_NET_SIMULATION
    desc.conditions.delayMs = 5.0F; // tick 사이에 도착한다
#endif
    REQUIRE(meeting.bed.TryInitialize(desc, meeting.server, meeting.client));
    REQUIRE(meeting.bed.TryConnectAll());
    const auto openedNs = [](const NetConnection& connection) noexcept {
        const NetConnectionEventLog& events = connection.Events();
        for (uint32 index = 0; index < events.Count(); ++index) {
            const NetConnectionEvent& event = events.At(index);
            if (event.kind == NetConnectionEventKind::StateChanged &&
                event.first == static_cast<uint32>(NetConnectionState::Open)) {
                return event.timeNs;
            }
        }

        return uint64{0};
    };
    uint64 nowNs = 0;
    for (uint32 tick = 0; tick < TicksPerSecond && meeting.client.opened == 0; ++tick) {
        nowNs = meeting.bed.NowNs();
        meeting.bed.Step();
    }

    CHECK(openedNs(*meeting.bed.ClientConnection(0)) == nowNs);
    meeting.bed.StallServer(2 * TicksPerSecond);
    nowNs = meeting.bed.NowNs();
    meeting.bed.Step();
    REQUIRE(meeting.server.opened == 1);
    CHECK(openedNs(meeting.ServerSide()) == nowNs);
}

// 키 합의의 초당 한도는 처리한 시각으로 센다. CPU를 쓰는 것은 처리할 때다.
TEST(NetReceiveMode_HandshakeLimitsCountWhatIsHandled) {
    Meeting meeting;
    NetConnectionBedDesc desc = LaneDesc();
    desc.clientCount = 4;
    desc.connection.handshakeTimeoutMs = 30'000;
    desc.handshake.maxPerSecond = 1;
    REQUIRE(meeting.bed.TryInitialize(desc, meeting.server, meeting.client));
    NetEndpoint& server = meeting.bed.Server();
    for (uint32 index = 0; index < desc.clientCount; ++index) {
        REQUIRE(meeting.bed.Client(index).TryConnect(server.LocalAddress(), server.PublicKey()));
        meeting.bed.StallServer(2 * TicksPerSecond);
    }

    REQUIRE(server.Receive(meeting.bed.Tick()));
    CHECK(server.HalfOpenCount() == 1);
    CHECK(server.Stats().Host().Total(StatHandshakeDroppedRate) >= 3);
}

namespace {

struct RawCounter final : public NetRawDatagramHandler {
    bool OnRawDatagram(NetEndpoint& endpoint, const NetAddress&, Span<const uint8>,
                       uint64) noexcept override {
        ++received;
        if (pausesInside) {
            endpoint.PauseReceiving();
            CHECK(endpoint.TryResumeReceiving());
        }

        return true;
    }

    uint32 received = 0;
    bool pausesInside = false;
};

// 연결 없이 datagram만 받는 서버 끝점이다. lane은 저 혼자 돈다.
struct RawBed {
    Result<void> TryOpen(NetReceiveMode mode) noexcept {
        if (auto ready = TryRegisterNetTransportStats(); !ready) {
            return ready;
        }

        if (auto ready = network.TryInitialize({}); !ready) {
            return ready;
        }

        NetSocketDesc socketDesc;
        socketDesc.memoryNetwork = &network;
        auto opened = NetSocket::TryOpen(socketDesc);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        auto kept = UniquePtr<NetSocket>::TryMake(NetAllocator(), Move(opened.Value()));
        if (!kept) {
            return Result<void>::Failure(kept.Error());
        }

        sender = Move(kept.Value());
        NetEndpointDesc desc;
        desc.socket.memoryNetwork = &network;
        desc.receiveMode = mode;
        desc.receiveQueueCapacity = 32;
        endpoint.SetRawHandler(&counter);
        return endpoint.TryInitialize(Move(desc), party);
    }

    bool Send(uint32 count) noexcept {
        const uint8 raw[] = {RawTestKind, 1};
        const NetSendDatagram datagram{endpoint.LocalAddress(), Span<const uint8>(raw)};
        for (uint32 index = 0; index < count; ++index) {
            if (!sender->TrySend(Span<const NetSendDatagram>(&datagram, 1), stats)) {
                return false;
            }
        }

        return true;
    }

    // 와 있는 것을 모두 받는다.
    Result<uint32> ReceiveAll() noexcept {
        endpoint.PauseReceiving();
        auto received = endpoint.Receive(NetTick{1});
        (void)endpoint.TryResumeReceiving();
        return received;
    }

    Party party;
    RawCounter counter;
    NetMemoryNetwork network;
    UniquePtr<NetSocket> sender;
    NetStatBlock stats;
    NetEndpoint endpoint;
};

} // namespace

TEST(NetReceiveMode_BrokenSocketsReportAfterTheQueue) {
    for (const NetReceiveMode mode : {NetReceiveMode::Stepped, NetReceiveMode::Lane}) {
        RawBed bed;
        REQUIRE(bed.TryOpen(mode));
        REQUIRE(bed.Send(20));
        bed.endpoint.PauseReceiving();
        REQUIRE(bed.network.BreakSocket(bed.endpoint.LocalAddress()));
        REQUIRE(bed.endpoint.TryResumeReceiving());
        bed.endpoint.PauseReceiving();
        CHECK(bed.endpoint.Receive(NetTick{1}).Error() == ErrorCode::IoError);
        CHECK(bed.counter.received == 20);
        CHECK(bed.endpoint.Receive(NetTick{1}).Error() == ErrorCode::IoError);

        // 멈춘 채 다시 열면 멈춘 채로 남는다.
        REQUIRE(bed.endpoint.TryRebind());
        REQUIRE(bed.Send(4));
        auto received = bed.endpoint.Receive(NetTick{1});
        CHECK((received && received.Value() == 0));
        REQUIRE(bed.endpoint.TryResumeReceiving());
        received = bed.ReceiveAll();
        CHECK((received && received.Value() == 4));

        // 도는 채 다시 열면 이어서 읽는다. 줄에 있던 것도 처리한다.
        for (uint32 round = 0; round < 100; ++round) {
            REQUIRE(bed.Send(round % 5));
            REQUIRE(bed.endpoint.TryRebind());
            REQUIRE(bed.Send(3));
            received = bed.ReceiveAll();
            CHECK((received && received.Value() >= 3));
        }

        // 받는 중의 콜백이 멈추고 돌려도 된다.
        bed.counter.pausesInside = true;
        REQUIRE(bed.Send(25));
        const uint32 before = bed.counter.received;
        received = bed.ReceiveAll();
        CHECK((received && bed.counter.received == before + 25));
    }
}

// 다시 열기가 실패하면 옛 소켓으로 이어지고, 다시 읽지 못하면 다음 받기가 알린다.
TEST(NetReceiveMode_FailedRebindsKeepTheOldSocket) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    const ScopedNetAllocatorOverride scope(failing);
    RawBed bed;
    REQUIRE(bed.TryOpen(NetReceiveMode::Lane));
    Array<NetSocket> others(system);
    uint32 failedRebinds = 0;
    uint32 failedResumes = 0;
    for (uint32 round = 0; round < 100; ++round) {
        // 노드가 늘어 망의 표가 커질 때 다시 열기의 할당이 실패한다.
        NetSocketDesc desc;
        desc.memoryNetwork = &bed.network;
        auto other = NetSocket::TryOpen(desc);
        REQUIRE((other && others.TryPushBack(Move(other.Value()))));
        const NetAddress before = bed.endpoint.LocalAddress();
        failing.FailOnAttempt(1);
        const bool isRebound = bed.endpoint.TryRebind().IsOk();
        failing.DisableFailure();
        if (isRebound) {
            ++failedResumes;
            CHECK(bed.endpoint.Receive(NetTick{1}).Error() == ErrorCode::OutOfMemory);
            REQUIRE(bed.endpoint.TryRebind());
        } else {
            ++failedRebinds;
            CHECK(bed.endpoint.LocalAddress() == before);
        }

        REQUIRE(bed.Send(2));
        auto received = bed.ReceiveAll();
        CHECK((received && received.Value() == 2));
    }

    CHECK((failedRebinds != 0 && failedResumes != 0));

    // 망가진 소켓을 다시 열지 못한 채 끝난다.
    bool isStuck = false;
    while (!isStuck) {
        NetSocketDesc desc;
        desc.memoryNetwork = &bed.network;
        auto other = NetSocket::TryOpen(desc);
        REQUIRE((other && others.TryPushBack(Move(other.Value()))));
        REQUIRE(bed.network.BreakSocket(bed.endpoint.LocalAddress()));
        failing.FailOnAttempt(1);
        isStuck = !bed.endpoint.TryRebind();
        failing.DisableFailure();
        REQUIRE((isStuck || bed.endpoint.TryRebind()));
    }

    CHECK(bed.ReceiveAll().Error() == ErrorCode::IoError);
}

TEST(NetReceiveMode_OpeningFailsWithoutTheLane) {
    SystemAllocator system;
    rocks::test::NFailAllocator failing(system);
    const ScopedNetAllocatorOverride scope(failing);
    for (const NetReceiveMode mode : {NetReceiveMode::Stepped, NetReceiveMode::Lane}) {
        bool finished = false;
        for (uint64 attempt = 1; attempt < 200 && !finished; ++attempt) {
            RawBed bed;
            failing.FailOnAttempt(attempt);
            auto opened = bed.TryOpen(mode);
            finished = failing.Attempts() < attempt;
            failing.DisableFailure();
            CHECK(finished == opened.IsOk());
            CHECK((finished || opened.Error() == ErrorCode::OutOfMemory));
            // 실패한 끝점은 아무것도 하지 않는다.
            CHECK((finished || !bed.endpoint.Receive(NetTick{1})));
        }

        CHECK(finished);
    }

    RawBed bed;
    REQUIRE((TryRegisterNetTransportStats() && bed.network.TryInitialize({})));
    NetEndpointDesc desc;
    desc.socket.memoryNetwork = &bed.network;
    desc.receiveMode = NetReceiveMode::Lane;
    desc.receiveQueueCapacity = 0;
    CHECK(bed.endpoint.TryInitialize(Move(desc), bed.party).Error() == ErrorCode::InvalidArgument);
}

} // namespace net_receive_mode_tests_file
} // namespace rocks::net::test
