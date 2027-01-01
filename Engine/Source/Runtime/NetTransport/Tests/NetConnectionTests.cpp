#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <TestSupport/Test.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetTransportStats.h>

namespace rocks::net::test {
namespace net_connection_tests_file {
namespace {

constexpr uint64 Millisecond = 1'000'000;
constexpr uint32 TicksPerSecond = 60;
constexpr uint32 ItemNumber = 5;
constexpr uint8 RawTestKind = 200;

// 번호가 늘어나는 Datagram frame을 보내고, 받은 것과 결말을 센다.
struct Session final : public NetConnectionClient {
    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind kind,
                            NetBitReader& reader) noexcept override {
        if (retryFrames != 0) {
            --retryFrames;
            reader.MarkFailed(); // 실패한 reader여도 위반이 아니다
            return NetFrameOutcome::Retry;
        }

        const uint32 value = static_cast<uint32>(reader.ReadBits(32));
        ordered = ordered && value > lastValue;
        lastValue = value;
        ++frames;
        return kind == NetFrameKind::Datagram && !rejectFrames ? NetFrameOutcome::Accepted
                                                               : NetFrameOutcome::Rejected;
    }

    bool WriteFrames(NetConnection&, NetPacketWriter& packet, uint32) noexcept override {
        if (sendRemaining == 0) {
            return false;
        }

        --sendRemaining;
        NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Datagram);
        bits.WriteBits(++sentValue, 32);
        for (uint32 item = 0; item < itemsPerPacket; ++item) {
            packet.Track({.kind = ItemNumber, .id = 1, .first = sentValue});
        }

        written += packet.EndFrame() ? 1 : 0;
        return burst && sendRemaining != 0;
    }

    void OnPacketFate(NetConnection&, const NetPacketFate& fate) noexcept override {
        if (rawEndpoint != nullptr) {
            const uint8 raw[] = {RawTestKind, 1, 2, 3};
            CHECK(rawEndpoint->TrySendRaw(rawTarget, Span<const uint8>(raw)));
        }

        for (const NetPacketItem& item : fate.items) {
            fatesValid = fatesValid && item.kind == ItemNumber && item.id == 1;
        }

        (fate.delivered ? delivered : lost) += static_cast<uint32>(fate.items.Size());
    }

    void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override {
        opened += state == NetConnectionState::Open ? 1 : 0;
        if (state == NetConnectionState::Closed) {
            ++closed;
            reason = connection.CloseReason();
            byPeer = connection.IsClosedByPeer();
            reject = connection.RejectReason();
            textMatches = connection.CloseText() == expectedText;
        }
    }

    void OnStabilityChanged(NetConnection&, bool unstable) noexcept override {
        (unstable ? unstableCount : stableCount) += 1;
    }

    uint32 frames = 0;
    uint32 lastValue = 0;
    uint32 sentValue = 0;
    uint32 written = 0;
    uint32 sendRemaining = 0;
    uint32 itemsPerPacket = 1;
    uint32 delivered = 0;
    uint32 lost = 0;
    uint32 opened = 0;
    uint32 closed = 0;
    uint32 unstableCount = 0;
    uint32 stableCount = 0;
    NetEndpoint* rawEndpoint = nullptr;
    NetAddress rawTarget;
    StringView expectedText;
    NetCloseReason reason = NetCloseReason::None;
    NetRejectReason reject = NetRejectReason::None;
    bool byPeer = false;
    bool textMatches = false;
    bool ordered = true;
    bool fatesValid = true;
    bool burst = false;
    bool rejectFrames = false;
    uint32 retryFrames = 0;
};

struct RawCounter final : public NetRawDatagramHandler {
    bool OnRawDatagram(NetEndpoint&, const NetAddress&, Span<const uint8> datagram,
                       uint64) noexcept override {
        const bool matches = datagram.Size() == 4 && datagram[0] == RawTestKind && datagram[3] == 3;
        received += matches ? 1 : 0;
        return matches;
    }

    uint32 received = 0;
};

struct Pair {
    bool Start(const NetConnectionBedDesc& desc = {}) noexcept {
        return bed.TryInitialize(desc, server, client) && bed.TryConnectAll();
    }

    bool Open(const NetConnectionBedDesc& desc = {}) noexcept {
        return Start(desc) && bed.RunUntil(
                                  [this]() noexcept {
                                      return server.opened == bed.ClientCount() &&
                                             client.opened == bed.ClientCount();
                                  },
                                  6 * TicksPerSecond);
    }

    NetConnection* ServerConnection() noexcept {
        NetConnection* found = nullptr;
        bed.Server().ForEachConnection(
            [&](NetConnection& connection) noexcept { found = &connection; });
        return found;
    }

    Session server;
    Session client;
    NetConnectionBed bed; // session보다 먼저 없어진다
};

} // namespace

TEST(NetConnection_OpensAndExchangesFrames) {
    Pair pair;
    REQUIRE(pair.Open());
    NetConnection* client = pair.bed.ClientConnection(0);
    NetConnection* server = pair.ServerConnection();
    REQUIRE(client != nullptr && server != nullptr);
    CHECK(!client->IsAccepted() && server->IsAccepted());
    CHECK(server->RemoteAddress() == pair.bed.Client(0).LocalAddress());
    pair.client.sendRemaining = 100;
    pair.server.sendRemaining = 100;
    pair.bed.Run(3 * TicksPerSecond);
    CHECK(pair.client.frames == 100 && pair.server.frames == 100);
    CHECK(pair.client.ordered && pair.server.ordered);
    CHECK(pair.client.delivered == 100 && pair.client.lost == 0 && pair.client.fatesValid);
    CHECK(pair.server.delivered == 100 && pair.server.lost == 0);
    CHECK(client->Rtt().HasSample() && server->Rtt().HasSample());
    CHECK(client->LossPercent(pair.bed.NowNs()) == 0.0);
    CHECK(client->Stats().Total(StatPacketLost) == 0);
    CHECK(client->Stats().Total(StatConnViolations) == 0);
    CHECK(server->Stats().Total(StatConnViolations) == 0);
}

// 결말을 듣는 도중에 보낸 raw datagram도 나가고, 연결의 패킷과 섞이지 않는다.
TEST(NetConnection_RawDatagramsCanBeSentFromCallbacks) {
    Pair pair;
    REQUIRE(pair.Open());
    RawCounter raw;
    NetEndpoint& server = pair.bed.Server();
    server.SetRawHandler(&raw);
    pair.client.rawEndpoint = &pair.bed.Client(0);
    pair.client.rawTarget = server.LocalAddress();
    pair.client.sendRemaining = 100;
    pair.bed.Run(3 * TicksPerSecond);
    server.SetRawHandler(nullptr);
    CHECK(raw.received == 100);
    CHECK(pair.server.frames == 100 && pair.client.delivered == 100 && pair.client.lost == 0);
}

TEST(NetConnection_IdleConnectionStaysQuietAndAlive) {
    Pair pair;
    REQUIRE(pair.Open());
    pair.bed.Run(TicksPerSecond);
    NetConnection* client = pair.bed.ClientConnection(0);
    REQUIRE(client != nullptr);
    const uint64 before = client->Stats().Total(StatPacketSent);
    pair.bed.Run(20 * TicksPerSecond);
    client = pair.bed.ClientConnection(0);
    REQUIRE(client != nullptr && client->State() == NetConnectionState::Open);
    // keep-alive는 250 ms마다이고 받은 keep-alive의 ACK는 많아야 그만큼이다. 끝없이 주고받지
    // 않는다.
    const uint64 sent = client->Stats().Total(StatPacketSent) - before;
    CHECK(sent >= 40 && sent <= 180);
}

TEST(NetConnection_SurvivesABadNetwork) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.conditions = NetSimulationPresetConditions(NetSimulationPreset::Terrible);
    desc.conditions.corruptPercent = 2.0F;
    desc.conditions.reorderPercent = 5.0F;
    REQUIRE(pair.Open(desc));
    pair.client.sendRemaining = 1200;
    pair.server.sendRemaining = 1200;
    pair.bed.Run(25 * TicksPerSecond);
    CHECK(pair.client.closed == 0 && pair.server.closed == 0);
    CHECK(pair.client.ordered && pair.server.ordered);
    // 항목마다 결말이 꼭 하나다.
    CHECK(pair.client.written == 1200 &&
          pair.client.delivered + pair.client.lost == pair.client.written);
    CHECK(pair.server.delivered + pair.server.lost == pair.server.written);
    // 도착했다고 한 것은 정말 도착했다. 늦게 와서 버린 것은 손실로 안다.
    CHECK(pair.client.delivered <= pair.server.frames);
    CHECK(pair.server.delivered <= pair.client.frames);
    CHECK(pair.client.lost > 60 && pair.client.lost < 600);
    NetConnection* server = pair.ServerConnection();
    REQUIRE(server != nullptr);
    CHECK(server->Stats().Total(StatConnOpenFailed) > 0);
    CHECK(server->Stats().Total(StatPacketDuplicate) > 0);
    CHECK(server->Stats().Total(StatConnViolations) == 0);
    CHECK(server->Rtt().SmoothedNs() > 400 * Millisecond);
}

// 열린 뒤에 지연이 손실 시한보다 길어진다(회선이 바뀌거나 대기열이 찼다). 모두 손실로 보는 것은
// 잠깐이고 곧 새 지연에 맞춘다.
#if ROCKS_WITH_NET_SIMULATION
TEST(NetConnection_AdaptsWhenTheDelayGrows) {
    for (const float delayMs : {60.0F, 150.0F, 400.0F}) {
        Pair pair;
        REQUIRE(pair.Open());
        pair.bed.Run(3 * TicksPerSecond);
        NetSimulationConditions conditions;
        conditions.delayMs = delayMs;
        pair.bed.Client(0).Simulator()->SetConditions(conditions);
        pair.client.sendRemaining = 6 * TicksPerSecond;
        pair.server.sendRemaining = 6 * TicksPerSecond;
        // 표본 몇 개면 된다. 그 뒤에는 잃은 것이 없다.
        pair.bed.Run(3 * TicksPerSecond);
        const uint32 clientLost = pair.client.lost;
        const uint32 serverLost = pair.server.lost;
        pair.bed.Run(5 * TicksPerSecond);
        CHECK((pair.client.written == 6 * TicksPerSecond &&
               pair.client.delivered + pair.client.lost == pair.client.written));
        CHECK((pair.client.lost == clientLost && pair.server.lost == serverLost));
        // 왕복 하나와 표본 몇 개가 오는 동안 보낸 것까지다.
        const uint32 round = static_cast<uint32>(delayMs * 2.0F * TicksPerSecond / 1000.0F);
        CHECK((clientLost <= round + 15 && serverLost <= round + 15));
        const uint64 rtt = pair.bed.ClientConnection(0)->Rtt().SmoothedNs();
        CHECK(rtt > static_cast<uint64>(delayMs * 1.8F) * Millisecond);
        // 두 쪽이 자기 tick에만 받고 보내므로 방향마다 tick 두 개까지 더 걸린다.
        CHECK(rtt < static_cast<uint64>(delayMs * 2.0F + 70.0F) * Millisecond);

        // 다시 짧아져도 잃지 않는다.
        pair.bed.Client(0).Simulator()->SetConditions({});
        pair.client.sendRemaining = TicksPerSecond;
        pair.bed.Run(3 * TicksPerSecond);
        CHECK((pair.client.lost <= clientLost + round && pair.client.closed == 0));
    }
}
#endif

TEST(NetConnection_SameSeedGivesTheSameResult) {
    uint32 frames[2] = {};
    uint32 lost[2] = {};
    for (uint32 round = 0; round < 2; ++round) {
        Pair pair;
        NetConnectionBedDesc desc;
        desc.seed = 77;
        desc.conditions = NetSimulationPresetConditions(NetSimulationPreset::Mobile);
        REQUIRE(pair.Open(desc));
        pair.client.sendRemaining = 600;
        pair.bed.Run(12 * TicksPerSecond);
        frames[round] = pair.server.frames;
        lost[round] = pair.client.lost;
    }

    CHECK(frames[0] == frames[1] && lost[0] == lost[1] && lost[0] != 0);
}

TEST(NetConnection_CloseReachesThePeerWithItsText) {
    Pair pair;
    REQUIRE(pair.Open());
    pair.server.expectedText = "bye  now";
    pair.client.expectedText = "bye  now";
    pair.bed.ClientConnection(0)->Close(NetCloseReason::Quit, "bye\n\tnow");
    pair.bed.Run(5);
    CHECK(pair.server.closed == 1 && pair.server.reason == NetCloseReason::Quit);
    CHECK(pair.server.byPeer && pair.server.textMatches);
    CHECK(pair.client.closed == 1 && !pair.client.byPeer && pair.client.textMatches);
    CHECK(pair.bed.Server().ConnectionCount() == 0 && pair.bed.Client(0).ConnectionCount() == 0);
    const NetClosedConnection* closed = pair.bed.Server().ClosedConnection(0);
    REQUIRE(closed != nullptr);
    CHECK(closed->reason == NetCloseReason::Quit && closed->closedByPeer);
    CHECK(closed->receivedPackets != 0 && closed->events.Count() != 0);
    CHECK(pair.bed.Server().ClosedConnection(1) == nullptr);
}

TEST(NetConnection_ClosingIsNotLoss) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.conditions.delayMs = 100.0F;
    REQUIRE(pair.Open(desc));
    pair.client.sendRemaining = 1000;
    pair.bed.Run(TicksPerSecond);
    pair.bed.ClientConnection(0)->Close(NetCloseReason::Quit);
    pair.bed.Run(TicksPerSecond);
    const NetClosedConnection* closed = pair.bed.Client(0).ClosedConnection(0);
    REQUIRE(closed != nullptr);
    CHECK(closed->lostPackets == 0);
    for (uint32 index = 0; index < closed->events.Count(); ++index) {
        CHECK(closed->events.At(index).kind != NetConnectionEventKind::LossBurst);
    }

    // 그래도 실었던 것은 모두 결말을 듣는다.
    CHECK(pair.client.lost != 0);
    CHECK(pair.client.delivered + pair.client.lost == pair.client.written);
}

TEST(NetConnection_SlowServerTicksAreNotLoss) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.serverInterval = 3; // 20 Hz 서버와 60 Hz 클라이언트
    REQUIRE(pair.Open(desc));
    pair.bed.Run(30 * TicksPerSecond);
    NetConnection* client = pair.bed.ClientConnection(0);
    REQUIRE(client != nullptr);
    CHECK(client->Stats().Total(StatPacketLost) <= 1);
    CHECK(client->LossPercent(pair.bed.NowNs()) == 0.0);
}

// 서버의 frame이 길면 그 앞에 온 패킷은 소켓에서 기다린다. 표본은 마지막 패킷에서만 나오므로
// 기다린 시간이 드러나지 않는다.
TEST(NetConnection_LongServerFramesAreNotLoss) {
    for (const uint32 interval : {6U, 12U, 30U}) {
        for (const float delayMs : {0.0F, 10.0F}) {
            Pair pair;
            NetConnectionBedDesc desc;
            desc.serverInterval = interval; // 100, 200, 500 ms
            desc.conditions.delayMs = delayMs;
            REQUIRE(pair.Open(desc));
            pair.client.sendRemaining = 40 * TicksPerSecond;
            // 잰 것을 잊는 구간(10 s)을 여러 번 지난다.
            pair.bed.Run(42 * TicksPerSecond);
            CHECK((pair.client.lost == 0 && pair.client.written == 40 * TicksPerSecond));
            CHECK(pair.client.delivered == 40 * TicksPerSecond);
            CHECK(pair.bed.ClientConnection(0)->LossPercent(pair.bed.NowNs()) == 0.0);
        }
    }
}

// 받은 뒤 한참 있다가 보내는 서버다. ACK 지연의 상한(125 ms)보다 길다.
TEST(NetConnection_SlowServerWorkIsNotLoss) {
    constexpr uint32 Interval = 12;
    constexpr uint32 WorkTicks = 9; // 150 ms
    Pair pair;
    NetConnectionBedDesc desc;
    desc.serverInterval = 1'000'000; // 서버는 아래에서 직접 돌린다
    desc.conditions.delayMs = 10.0F;
    REQUIRE(pair.Start(desc));
    const auto run = [&pair](uint32 ticks) noexcept {
        for (uint32 count = 0; count < ticks; ++count) {
            const NetTick tick = pair.bed.Tick();
            if (tick.value % Interval == 0) {
                (void)pair.bed.Server().Receive(tick);
            } else if (tick.value % Interval == WorkTicks) {
                (void)pair.bed.Server().Send(tick);
            }

            pair.bed.Step();
        }
    };
    run(3 * TicksPerSecond);
    REQUIRE((pair.client.opened == 1 && pair.server.opened == 1));
    pair.client.sendRemaining = 40 * TicksPerSecond;
    run(42 * TicksPerSecond);
    CHECK((pair.client.lost == 0 && pair.client.delivered == 40 * TicksPerSecond));
}

#if ROCKS_WITH_NET_SIMULATION
// 왕복 시간이 장부가 덮는 시간보다 길면 ACK가 왔을 때 보낸 때를 알 수 없다.
TEST(NetConnection_AdaptsWhenTheLedgerIsShort) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.ledger.packetCapacity = 32; // 60 Hz로 0.53 s
    REQUIRE(pair.Open(desc));
    NetSimulationConditions conditions;
    conditions.delayMs = 400.0F;
    pair.bed.Client(0).Simulator()->SetConditions(conditions);
    pair.client.sendRemaining = 1'000'000;
    pair.server.sendRemaining = 1'000'000;
    pair.bed.Run(10 * TicksPerSecond);
    const uint32 clientLost = pair.client.lost;
    const uint32 clientDelivered = pair.client.delivered;
    pair.bed.Run(10 * TicksPerSecond);
    CHECK((pair.client.lost == clientLost && pair.client.delivered > clientDelivered + 100));
    CHECK(pair.bed.ClientConnection(0)->Rtt().SmoothedNs() > 700 * Millisecond);
    CHECK(pair.client.closed == 0);
}
#endif

TEST(NetConnection_CloseTextIsCutAtACharacter) {
    Pair pair;
    REQUIRE(pair.Open());
    char text[NetMaxCloseTextBytes + 2];
    for (char& value : text) {
        value = 'x';
    }

    text[NetMaxCloseTextBytes - 1] = static_cast<char>(0xEA);
    text[NetMaxCloseTextBytes] = static_cast<char>(0xB0);
    text[NetMaxCloseTextBytes + 1] = static_cast<char>(0x80);
    pair.server.expectedText = StringView(text, NetMaxCloseTextBytes - 1);
    pair.bed.ClientConnection(0)->Close(NetCloseReason::Kicked, StringView(text, sizeof(text)));
    pair.bed.Run(5);
    CHECK(pair.server.closed == 1 && pair.server.textMatches);
}

TEST(NetConnection_SilenceMakesItUnstableThenTimesOut) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.timeoutMs = 3'000;
    REQUIRE(pair.Open(desc));
    NetConditionSimulator* simulator = pair.bed.Client(0).Simulator();
    if (simulator == nullptr) {
        return;
    }

    NetSimulationConditions blocked;
    blocked.blocked = true;
    simulator->SetConditions(blocked);
    pair.bed.Run(2 * TicksPerSecond);
    CHECK(pair.client.unstableCount == 1 && pair.server.unstableCount == 1);
    simulator->SetConditions({});
    pair.bed.Run(TicksPerSecond);
    CHECK(pair.client.stableCount == 1 && pair.server.stableCount == 1);
    CHECK(pair.client.closed == 0);
    simulator->SetConditions(blocked);
    pair.bed.Run(4 * TicksPerSecond);
    CHECK(pair.client.closed == 1 && pair.client.reason == NetCloseReason::Timeout);
    CHECK(pair.server.closed == 1 && pair.server.reason == NetCloseReason::Timeout);
    CHECK(!pair.server.byPeer);
}

// 시각을 마음대로 옮기며 끝점 하나씩 돌린다. bed의 Step과 섞지 않는다.
struct ManualClock {
    explicit ManualClock(NetConnectionBed& target) noexcept : bed(target), tick(target.Tick()) {
    }

    void Advance(uint64 milliseconds) noexcept {
        bed.Network().SetTime(bed.NowNs() + milliseconds * Millisecond);
        ++tick;
    }

    void Turn(NetEndpoint& endpoint) noexcept {
        CHECK(endpoint.Receive(tick));
        CHECK(endpoint.Send(tick));
    }

    NetConnectionBed& bed;
    NetTick tick;
};

// 가장 나중의 그 사건에 적힌 첫 값이다. 없으면 0이다.
uint32 LastEventValue(const NetConnection& connection, NetConnectionEventKind kind) noexcept {
    const NetConnectionEventLog& events = connection.Events();
    for (uint32 index = events.Count(); index-- > 0;) {
        if (events.At(index).kind == kind) {
            return events.At(index).first;
        }
    }

    return 0;
}

// 서버가 30초 멈추는 두 자리다: 받기 앞, 받기와 보내기 사이.
void CheckStall(bool isBetweenReceiveAndSend) noexcept {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.timeoutMs = 1'000; // 1초로만 세어도 닫힌다
    REQUIRE(pair.Open(desc));
    NetConnection* connection = pair.ServerConnection();
    NetConditionSimulator* simulator = pair.bed.Server().Simulator();
    REQUIRE(connection != nullptr);
    if (simulator == nullptr) {
        return;
    }

    // 서버의 소켓이 붙잡았다가 내주면 받은 시각이 도착한 때로 적힌다. 수신 lane과 같다.
    NetSimulationConditions arriving;
    arriving.delayMs = 5.0F;
    simulator->SetConditions(arriving);
    ManualClock clock(pair.bed);
    clock.Turn(pair.bed.Server());
    clock.Advance(20);
    clock.Turn(pair.bed.Server()); // 받은 것이 없는 갱신이다
    pair.client.sendRemaining = 1;
    clock.Turn(pair.bed.Client(0));
    CHECK(pair.bed.Server().Receive(clock.tick)); // 소켓이 붙잡는다
    if (isBetweenReceiveAndSend) {
        CHECK(simulator->HeldCount() != 0);
        clock.Advance(30'000);
        CHECK(pair.bed.Server().Send(clock.tick));
        CHECK((pair.server.closed == 0 && pair.server.unstableCount == 0));
        clock.Advance(16);
    } else {
        CHECK(pair.bed.Server().Send(clock.tick));
        clock.Advance(30'000);
    }

    const uint32 frames = pair.server.frames;
    clock.Turn(pair.bed.Server());
    REQUIRE((pair.server.closed == 0 && pair.server.frames > frames));
    CHECK((pair.server.unstableCount == 0 && connection->SilenceNs() == 0));
    CHECK(connection->LastReceiveNs() + 29'000 * Millisecond < pair.bed.NowNs());
    // 그 뒤로 정말 조용하면 그때부터 세고, 갱신 하나만큼 늦게 안다.
    for (uint32 turn = 0; turn < 10; ++turn) {
        clock.Advance(100);
        clock.Turn(pair.bed.Server());
    }

    REQUIRE(pair.server.closed == 0);
    CHECK(connection->SilenceNs() == 900 * Millisecond);
    clock.Advance(100);
    clock.Turn(pair.bed.Server());
    CHECK((pair.server.closed == 1 && pair.server.reason == NetCloseReason::Timeout));
}

TEST(NetConnection_StallsAreNotTheSilenceOfThePeer) {
    CheckStall(false);
    CheckStall(true);
}

TEST(NetConnection_OpeningCountsAsHearing) {
    // 클라이언트가 Welcome을 읽고 보내기 앞에서 멈췄다. 서버는 아직 보낼 수도 없던 때다.
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.timeoutMs = 1'000;
    REQUIRE(pair.Start(desc));
    ManualClock clock(pair.bed);
    NetEndpoint& client = pair.bed.Client(0);
    for (uint32 turn = 0; turn < 20 && pair.client.opened == 0; ++turn) {
        clock.Turn(pair.bed.Server());
        clock.Advance(20);
        CHECK(client.Receive(clock.tick));
        if (pair.client.opened == 0) {
            CHECK(client.Send(clock.tick));
        }
    }

    REQUIRE(pair.client.opened == 1);
    clock.Advance(30'000);
    CHECK(client.Send(clock.tick));
    clock.Advance(16);
    CHECK(client.Send(clock.tick));
    CHECK((pair.client.closed == 0 && pair.client.unstableCount == 0));
}

TEST(NetConnection_AStallCountsAsOneSecondOfSilence) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.timeoutMs = 3'000;
    REQUIRE(pair.Open(desc));
    NetConnection* connection = pair.ServerConnection();
    REQUIRE(connection != nullptr);
    ManualClock clock(pair.bed);
    clock.Advance(300);
    clock.Turn(pair.bed.Client(0));
    clock.Turn(pair.bed.Server());
    REQUIRE(connection->SilenceNs() == 0);
    // 아무것도 오지 않은 채 멈출 때마다 1초로 세고, 다음 갱신에서 더한다. 네 번째에 시한이 된다.
    for (uint32 stall = 1; stall <= 4; ++stall) {
        CHECK(pair.server.closed == 0);
        clock.Advance(60'000);
        clock.Turn(pair.bed.Server());
        CHECK(pair.server.unstableCount == (stall == 1 ? 0U : 1U));
        // 네 번째에는 닫혀 연결이 없다. 1초째부터 불안정했던 것으로 센다.
        CHECK((stall == 4 || connection->SilenceNs() == (stall - 1) * 1'000 * Millisecond));
        CHECK((stall == 4 || connection->Stats().Total(StatConnUnstableSeconds) == stall - 1));
    }

    CHECK((pair.server.closed == 1 && pair.server.reason == NetCloseReason::Timeout));
}

TEST(NetConnection_LatePacketsDoNotEndTheSilence) {
    Pair pair;
    REQUIRE(pair.Open());
    NetConnection* connection = pair.ServerConnection();
    NetConditionSimulator* simulator = pair.bed.Server().Simulator();
    REQUIRE(connection != nullptr);
    if (simulator == nullptr) {
        return;
    }

    // 앞에 보낸 것이 뒤에 보낸 것보다 늦게 온다.
    ManualClock clock(pair.bed);
    clock.Turn(pair.bed.Server());
    NetSimulationConditions reordered;
    reordered.reorderPercent = 100.0F;
    simulator->SetConditions(reordered);
    pair.client.sendRemaining = 1;
    clock.Turn(pair.bed.Client(0));
    clock.Turn(pair.bed.Server());
    simulator->SetConditions({});
    clock.Advance(10);
    pair.client.sendRemaining = 1;
    clock.Turn(pair.bed.Client(0));
    clock.Turn(pair.bed.Server());
    CHECK((simulator->HeldCount() != 0 && connection->SilenceNs() == 0));
    const uint64 lateBefore = connection->Stats().Total(StatPacketLate);
    for (uint32 turn = 0; turn < 14; ++turn) {
        clock.Advance(100);
        clock.Turn(pair.bed.Server());
    }

    CHECK(connection->Stats().Total(StatPacketLate) > lateBefore);
    // 늦은 것이 온 때가 아니라 앞지른 것이 온 때부터 센다(마지막 갱신의 몫은 아직이다).
    CHECK((connection->SilenceNs() == 1'300 * Millisecond && connection->IsUnstable()));
    CHECK((pair.server.unstableCount == 1 && pair.server.stableCount == 0));
}

TEST(NetConnection_HearingAgainEndsTheSilence) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.timeoutMs = 3'000;
    REQUIRE(pair.Open(desc));
    NetConnection* connection = pair.ServerConnection();
    REQUIRE(connection != nullptr);
    ManualClock clock(pair.bed);
    // 2.5초 조용했다가 하나 받는 것을 되풀이해도 닫히지 않는다.
    for (uint32 round = 1; round <= 4; ++round) {
        clock.Advance(300); // 클라이언트가 keep-alive를 보낼 만큼 지난다
        clock.Turn(pair.bed.Client(0));
        clock.Turn(pair.bed.Server());
        CHECK((connection->SilenceNs() == 0 && !connection->IsUnstable()));
        CHECK(LastEventValue(*connection, NetConnectionEventKind::Stable) ==
              (round == 1 ? 0U : 2'400U));
        for (uint32 turn = 0; turn < 25; ++turn) {
            clock.Advance(100);
            clock.Turn(pair.bed.Server());
        }

        CHECK((connection->IsUnstable() && pair.server.unstableCount == round));
        CHECK(LastEventValue(*connection, NetConnectionEventKind::Unstable) == 1'000);
        CHECK(connection->Stats().Total(StatConnUnstableSeconds) == 2ULL * round);
        CHECK((pair.server.stableCount == round - 1 && pair.server.closed == 0));
    }
}

TEST(NetConnection_ZeroTimeoutNeverCloses) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.timeoutMs = 0;
    REQUIRE(pair.Open(desc));
    NetConditionSimulator* simulator = pair.bed.Client(0).Simulator();
    if (simulator == nullptr) {
        return;
    }

    NetSimulationConditions blocked;
    blocked.blocked = true;
    simulator->SetConditions(blocked);
    pair.bed.Run(60 * TicksPerSecond);
    CHECK(pair.client.closed == 0 && pair.server.closed == 0);
}

TEST(NetConnection_ConnectTimesOutWithoutAServer) {
    Pair pair;
    REQUIRE(pair.bed.TryInitialize({}, pair.server, pair.client));
    auto connecting =
        pair.bed.Client(0).TryConnect(NetAddress::Memory(999), pair.bed.Server().PublicKey());
    REQUIRE(connecting);
    CHECK(connecting.Value()->State() == NetConnectionState::Connecting);
    pair.bed.Run(4 * TicksPerSecond);
    CHECK(pair.client.closed == 0);
    pair.bed.Run(2 * TicksPerSecond);
    CHECK(pair.client.closed == 1 && pair.client.reason == NetCloseReason::Timeout);
    CHECK(pair.client.reject == NetRejectReason::None);
}

TEST(NetConnection_WrongServerKeyReportsTheRejection) {
    Pair pair;
    Pair other;
    REQUIRE(pair.bed.TryInitialize({}, pair.server, pair.client));
    REQUIRE(other.bed.TryInitialize({}, other.server, other.client));
    REQUIRE(pair.bed.Client(0).TryConnect(pair.bed.Server().LocalAddress(),
                                          other.bed.Server().PublicKey()));
    pair.bed.Run(6 * TicksPerSecond);
    CHECK(pair.client.closed == 1 && pair.client.opened == 0);
    // 두 서버의 KeyId가 같으면(시험대는 새로 만든다) 이 사유가 나오지 않는다.
    CHECK(pair.client.reject == NetRejectReason::UnknownServerKey);
}

TEST(NetConnection_ConnectsThroughCookies) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.clientCount = 20;
    desc.handshake.cookieHalfOpen = 0;
    REQUIRE(pair.Open(desc));
    CHECK(pair.bed.Server().ConnectionCount() == 20);
    CHECK(pair.bed.Server().Stats().Total(StatHandshakeCookieSent) >= 20);
    CHECK(pair.bed.Server().Stats().Total(StatHandshakeCompleted) == 20);
    CHECK(pair.bed.Server().HalfOpenCount() == 0);
}

TEST(NetConnection_OpensWhenFirstPacketsAreLost) {
    for (uint64 seed = 1; seed <= 20; ++seed) {
        Pair pair;
        NetConnectionBedDesc desc;
        desc.seed = seed * 100;
        desc.conditions.lossPercent = 40.0F;
        desc.conditions.delayMs = 30.0F;
        // 40% 손실에서는 5초 안에 붙지 못할 수도 있다. 붙거나 깨끗이 실패하면 된다.
        REQUIRE(pair.Start(desc));
        pair.bed.Run(20 * TicksPerSecond);
        CHECK(pair.client.opened + pair.client.closed >= 1);
        CHECK(pair.client.closed == 0 || pair.client.reason == NetCloseReason::Timeout);
        CHECK(pair.client.opened == 0 || pair.client.closed != 0 || pair.server.opened == 1);
    }
}

TEST(NetConnection_FullServerTellsTheClient) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.clientCount = 3;
    desc.maxConnections = 2;
    REQUIRE(pair.Start(desc));
    pair.bed.Run(TicksPerSecond);
    CHECK(pair.bed.Server().ConnectionCount() == 2);
    CHECK(pair.client.closed == 1 && pair.client.reason == NetCloseReason::ServerFull);
    CHECK(pair.client.byPeer);
}

TEST(NetConnection_ManyClientsStayApart) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.clientCount = 40;
    desc.conditions = NetSimulationPresetConditions(NetSimulationPreset::Average);
    REQUIRE(pair.Open(desc));
    pair.bed.Run(2 * TicksPerSecond);
    CHECK(pair.bed.Server().ConnectionCount() == 40);
    pair.bed.ClientConnection(7)->Close(NetCloseReason::Quit);
    pair.bed.Run(TicksPerSecond);
    CHECK(pair.bed.Server().ConnectionCount() == 39 && pair.server.closed == 1);
    pair.bed.Server().CloseAll(NetCloseReason::ServerShutdown, "maintenance");
    pair.bed.Run(TicksPerSecond);
    CHECK(pair.bed.Server().ConnectionCount() == 0);
    CHECK(pair.client.closed == 40 && pair.client.reason == NetCloseReason::ServerShutdown);
}

TEST(NetConnection_RejectedFramesCloseTheConnection) {
    Pair pair;
    REQUIRE(pair.Open());
    pair.server.rejectFrames = true;
    pair.client.sendRemaining = 5;
    pair.bed.Run(TicksPerSecond);
    NetConnection* server = pair.ServerConnection();
    REQUIRE(server != nullptr);
    CHECK(server->Stats().Total(StatConnViolations) == 5);
    // 거절한 패킷은 ACK하지 않으므로 보낸 쪽은 손실로 안다.
    CHECK(pair.client.delivered == 0 && pair.client.lost == 5);
    pair.client.sendRemaining = 10;
    pair.bed.Run(TicksPerSecond);
    CHECK(pair.server.closed == 1 && pair.server.reason == NetCloseReason::ProtocolViolation);
    CHECK(pair.client.closed == 1 && pair.client.byPeer);
}

TEST(NetConnection_RetriedFramesAreLostButNotViolations) {
    Pair pair;
    REQUIRE(pair.Open());
    pair.server.retryFrames = 3;
    pair.client.sendRemaining = 5;
    pair.bed.Run(TicksPerSecond);
    NetConnection* server = pair.ServerConnection();
    REQUIRE(server != nullptr);
    CHECK(server->Stats().Total(StatConnViolations) == 0);
    CHECK(server->Stats().Total(StatConnRecvRetried) == 3);
    CHECK(pair.client.delivered == 2 && pair.client.lost == 3 && pair.server.frames == 2);
}

TEST(NetConnection_SustainedFloodIsClosed) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.maxReceivePackets = 100;
    desc.connection.clientMaximumRate = 10'000'000;
    desc.connection.maxPacketsPerSend = 8;
    REQUIRE(pair.Open(desc));
    pair.client.burst = true;
    // 1초 동안의 급증은 버리기만 한다.
    pair.client.sendRemaining = 200;
    pair.bed.Run(3 * TicksPerSecond);
    NetConnection* server = pair.ServerConnection();
    REQUIRE(server != nullptr);
    CHECK(server->Stats().Total(StatConnRecvLimitDropped) > 0);
    CHECK(pair.server.closed == 0);
    pair.client.sendRemaining = 100'000;
    pair.bed.Run(8 * TicksPerSecond);
    CHECK(pair.server.closed == 1 && pair.server.reason == NetCloseReason::Flood);
}

TEST(NetConnection_SeparateBurstsAreNotAFlood) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.maxReceivePackets = 30;
    desc.connection.clientMaximumRate = 10'000'000;
    desc.connection.maxPacketsPerSend = 40;
    // 급증 사이에 keep-alive가 구간을 잇지 않게 한다.
    desc.connection.keepAliveMs = 4'000;
    REQUIRE(pair.Open(desc));
    pair.client.burst = true;
    for (uint32 round = 0; round < 6; ++round) {
        pair.client.sendRemaining = 40;
        pair.bed.Run(3 * TicksPerSecond);
    }

    NetConnection* server = pair.ServerConnection();
    REQUIRE(server != nullptr);
    CHECK(server->Stats().Total(StatConnRecvLimitDropped) > 0);
    CHECK(pair.server.closed == 0);
}

TEST(NetConnection_FullLedgerStopsRecordsButNotTheConnection) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.ledger.packetCapacity = 8;
    desc.conditions.delayMs = 200.0F;
    REQUIRE(pair.Open(desc));
    pair.client.sendRemaining = 100'000;
    pair.bed.Run(10 * TicksPerSecond);
    CHECK(pair.client.closed == 0 && pair.server.closed == 0);
    NetConnection* client = pair.bed.ClientConnection(0);
    REQUIRE(client != nullptr);
    CHECK(client->Stats().Total(StatPacketRecordPoolFull) > 0);
    CHECK(pair.client.delivered > 50 && pair.client.fatesValid);
}

// 가는 중인 것이 처음 가진 자리를 훌쩍 넘는다. 장부가 따라 늘어나 한 번도 차지 않는다.
TEST(NetConnection_TheLedgerGrowsWithWhatIsInFlight) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.ledger.firstItems = 1; // 연결이 한 tick 몫으로 올린다
    desc.conditions.delayMs = 200.0F;
    REQUIRE(pair.Open(desc));
    pair.client.itemsPerPacket = 200;
    pair.client.sendRemaining = 100'000;
    pair.bed.Run(3 * TicksPerSecond);
    NetConnection* client = pair.bed.ClientConnection(0);
    REQUIRE(client != nullptr);
    CHECK(client->Stats().Total(StatPacketRecordPoolFull) == 0);
    CHECK((pair.client.written == 3 * TicksPerSecond && pair.client.fatesValid));
    CHECK((pair.client.lost == 0 && pair.client.delivered > 100 * pair.client.itemsPerPacket));
}

TEST(NetConnection_ForeignDatagramsAreDroppedAndCounted) {
    Pair pair;
    REQUIRE(pair.Open());
    NetSocketDesc desc;
    desc.memoryNetwork = &pair.bed.Network();
    auto stranger = NetSocket::TryOpen(desc);
    REQUIRE(stranger);
    NetStatBlock stats;
    uint64 state = 5;
    for (uint32 round = 0; round < 2000; ++round) {
        uint8 bytes[80];
        for (uint8& value : bytes) {
            state = state * 6364136223846793005ULL + 1442695040888963407ULL;
            value = static_cast<uint8>(state >> 56);
        }

        bytes[0] = static_cast<uint8>(round % 8);
        const NetSendDatagram datagram{pair.bed.Server().LocalAddress(),
                                       Span<const uint8>(bytes, 1 + round % sizeof(bytes))};
        REQUIRE(stranger.Value().TrySend(Span<const NetSendDatagram>(&datagram, 1), stats));
        if (round % 50 == 0) {
            pair.bed.Step();
        }
    }

    pair.bed.Run(TicksPerSecond);
    CHECK(pair.bed.Server().ConnectionCount() == 1 && pair.server.closed == 0);
    CHECK(pair.bed.Server().Stats().Total(StatSocketUnknownType) > 0);
    CHECK(pair.bed.Server().Stats().Total(StatSocketUnknownIndex) > 0);
}

#if ROCKS_WITH_NET_CAPTURE
TEST(NetConnection_CapturesPlainPackets) {
    Pair pair;
    NetConnectionBedDesc desc;
    desc.connection.captureBytes = 64 << 10;
    REQUIRE(pair.Open(desc));
    pair.client.sendRemaining = 10;
    pair.bed.Run(TicksPerSecond);
    NetConnection* client = pair.bed.ClientConnection(0);
    REQUIRE(client != nullptr && client->Capture().Count() != 0);
    CHECK(client->Capture().TotalCount() ==
          client->Stats().Total(StatPacketSent) + client->Stats().Total(StatPacketRecv));
    const NetCapturedPacket first = client->Capture().At(0);
    CHECK(first.number == 0 && first.direction == NetCaptureDirection::Sent);
    CHECK(first.body[0] == static_cast<uint8>(NetFrameKind::Open));
}
#endif

TEST(NetConnection_RejectsUnusableDescriptions) {
    Session session;
    NetEndpoint endpoint;
    CHECK(endpoint.Receive(NetTick(1)).Error() == ErrorCode::InvalidArgument);
    CHECK(endpoint.Send(NetTick(1)).Error() == ErrorCode::InvalidArgument);
    CHECK(endpoint.TryConnect(NetAddress::Memory(1), {}).Error() == ErrorCode::InvalidArgument);
    NetEndpointDesc desc;
    desc.maxConnections = 0;
    CHECK(endpoint.TryInitialize(Move(desc), session).Error() == ErrorCode::InvalidArgument);
    Pair pair;
    NetConnectionBedDesc small;
    small.maxConnections = 1;
    REQUIRE(pair.bed.TryInitialize(small, pair.server, pair.client));
    NetEndpoint& client = pair.bed.Client(0);
    const NetAddress address = pair.bed.Server().LocalAddress();
    REQUIRE(client.TryConnect(address, pair.bed.Server().PublicKey()));
    CHECK(client.TryConnect(address, pair.bed.Server().PublicKey()).Error() ==
          ErrorCode::CapacityExceeded);
    CHECK(client.TryInitialize({}, session).Error() == ErrorCode::AlreadyExists);
}

} // namespace net_connection_tests_file
} // namespace rocks::net::test
