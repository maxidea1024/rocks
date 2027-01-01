#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetPacketWriter.h>
#include <NetTransport/NetTransportStats.h>
#include <TestSupport/Test.h>

// 이쪽이 멈춘 시간을 상대나 회선의 탓으로 돌리지 않는 것이다(Docs/Design/GameNetworking 7.54절).
namespace rocks::net::test {
namespace net_stall_tests_file {
namespace {

constexpr uint32 TicksPerSecond = 60;
constexpr double TickMs = 1000.0 / TicksPerSecond;
constexpr uint64 Millisecond = 1'000'000;
constexpr uint8 RawKind = 200;
constexpr NetReceiveMode Modes[] = {NetReceiveMode::Inline, NetReceiveMode::Stepped,
                                    NetReceiveMode::Lane};

// tick마다 datagram을 채운다.
struct Talker final : public NetConnectionClient {
    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader& reader) noexcept override {
        for (uint32 left = static_cast<uint32>(reader.ReadBits(16)); left != 0; --left) {
            (void)reader.ReadBits(8);
        }

        ++frames;
        return NetFrameOutcome::Accepted;
    }

    NetFrameOutcome OnMessage(NetConnection&, Span<const uint8>) noexcept override {
        ++messages;
        return NetFrameOutcome::Accepted;
    }

    // 한 송신에 packetsPerTick개까지 쓴다. 예산이 먼저 다하면 남은 것은 다음 송신에 쓴다.
    bool WriteFrames(NetConnection& connection, NetPacketWriter& packet, uint32) noexcept override {
        uint32& count = writtenNow[connection.Id() % MostConnections];
        if (count >= packetsPerTick) {
            count = 0;
            return false;
        }

        ++count;
        NetBitWriter& bits = packet.BeginFrame(NetFrameKind::Datagram);
        bits.WriteBits(fillBytes, 16);
        for (uint32 index = 0; index < fillBytes; ++index) {
            bits.WriteBits(index, 8);
        }

        packet.Track({.kind = 1, .id = 1, .first = 1});
        CHECK(packet.EndFrame());
        return true;
    }

    void OnPacketFate(NetConnection&, const NetPacketFate& fate) noexcept override {
        (fate.delivered ? delivered : lost) += static_cast<uint32>(fate.items.Size());
    }

    void OnStateChanged(NetConnection& connection, NetConnectionState state) noexcept override {
        opened += state == NetConnectionState::Open ? 1 : 0;
        if (state == NetConnectionState::Closed) {
            ++closed;
            reason = connection.CloseReason();
        }
    }

    static constexpr uint32 MostConnections = 8;
    uint32 writtenNow[MostConnections] = {};
    uint32 packetsPerTick = 0;
    uint32 fillBytes = 0;
    uint32 frames = 0;
    uint32 messages = 0;
    uint32 delivered = 0;
    uint32 lost = 0;
    uint32 opened = 0;
    uint32 closed = 0;
    NetCloseReason reason = NetCloseReason::None;
};

struct Scene {
    bool Start(const NetConnectionBedDesc& desc) noexcept {
        return bed.TryInitialize(desc, server, client) && bed.TryConnectAll();
    }

    bool HasOpened() const noexcept {
        return server.opened == bed.ClientCount() && client.opened == bed.ClientCount();
    }

    bool Open(const NetConnectionBedDesc& desc) noexcept {
        return Start(desc) &&
               bed.RunUntil([this]() noexcept { return HasOpened(); }, 6 * TicksPerSecond);
    }

#if ROCKS_WITH_NET_SIMULATION
    // 회선의 상태를 서버의 소켓에 걸고 연다. 클라이언트가 멈추는 장면의 것이다: 멈춘 쪽의 소켓에
    // 걸면 시뮬레이터가 쥔 패킷도 함께 멈춰, 멈추기 앞의 ACK가 회선에서 늦은 것이 된다.
    bool OpenWithLine(const NetConnectionBedDesc& desc,
                      const NetSimulationConditions& line) noexcept {
        if (!Start(desc)) {
            return false;
        }

        bed.Server().Simulator()->SetConditions(line);
        return bed.RunUntil([this]() noexcept { return HasOpened(); }, 6 * TicksPerSecond);
    }
#endif

    NetConnection& ServerSide() noexcept {
        NetConnection* found = nullptr;
        bed.Server().ForEachConnection([&](NetConnection& connection) noexcept {
            found = found == nullptr ? &connection : found;
        });
        return *found;
    }

    // 서버가 한 tick에 받고, ticks만큼 멈췄다가 보낸다.
    void StallServerBeforeSend(uint32 ticks) noexcept {
        bed.StallServer(1);
        CHECK(bed.Server().Receive(bed.Tick()));
        bed.StallServer(ticks);
        CHECK(bed.Server().Send(bed.Tick()));
    }

    Talker server;
    Talker client;
    NetConnectionBed bed; // 위의 둘보다 먼저 없어진다
};

bool HasEvent(const NetConnection& connection, NetConnectionEventKind kind) noexcept {
    const NetConnectionEventLog& events = connection.Events();
    for (uint32 index = 0; index < events.Count(); ++index) {
        if (events.At(index).kind == kind) {
            return true;
        }
    }

    return false;
}

// 끝점이 오래 멈춰도 침묵으로 끝나지 않는 연결이다. 여기서 보는 것은 다른 시한이다.
NetConnectionBedDesc QuietDesc(NetReceiveMode mode = NetReceiveMode::Inline) noexcept {
    NetConnectionBedDesc desc;
    desc.receiveMode = mode;
    desc.connection.timeoutMs = 0;
    desc.areClientsPatient = true;
    return desc;
}

} // namespace

// TryConnect 뒤에 멈추면 Hello를 하나도 보내지 못했다.
TEST(NetStall_ConnectingDoesNotCountTheStall) {
    for (const uint32 stepsBefore : {0U, 1U}) {
        // 서버가 접속을 지우는 때(5초)의 앞뒤를 촘촘히 본다.
        for (const uint32 ticks : {60U, 230U, 239U, 240U, 241U, 290U, 299U, 300U, 301U, 1'800U}) {
            Scene scene;
            REQUIRE(scene.Start(QuietDesc()));
            for (uint32 step = 0; step < stepsBefore; ++step) {
                scene.bed.Step();
            }

            scene.bed.StallClients(ticks);
            CHECK(scene.client.closed == 0);
            CHECK(scene.bed.RunUntil([&]() noexcept { return scene.HasOpened(); }, 30));
            CHECK(scene.client.closed == 0);
            // 멈춘 뒤에 처음 보낸 Hello의 답은 오래된 것이 아니다. 다시 시작했으면 앞의 접속이
            // 남는다.
            CHECK((stepsBefore != 0 || scene.bed.Server().HalfOpenCount() == 0));
        }
    }
}

// 답을 읽는 데 오래 걸리면 한 번은 처음부터 다시 하지만, 그다음 답은 쓴다. 4.5초에 한 번 도는
// 클라이언트도 열린다.
TEST(NetStall_RareTurnsStillConnect) {
    for (const uint32 ticks : {3 * TicksPerSecond, 9 * TicksPerSecond / 2}) {
        Scene scene;
        REQUIRE(scene.Start(QuietDesc()));
        uint32 turns = 0;
        for (; turns < 10 && !scene.HasOpened(); ++turns) {
            scene.bed.Step();
            scene.bed.StallClients(ticks - 1);
        }

        CHECK(turns == (ticks == 3 * TicksPerSecond ? 2 : 3));
        CHECK(scene.client.closed == 0);
    }
}

// 늦게 읽은 답으로 다시 시작한 접속은 시한도 처음부터 잰다.
TEST(NetStall_StartingOverStartsTheDeadline) {
    Scene scene;
    NetConnectionBedDesc desc = QuietDesc();
    desc.serverInterval = 1'000'000; // 서버는 부를 때만 돈다
    REQUIRE(scene.Start(desc));
    scene.bed.Run(7 * TicksPerSecond / 2);
    for (uint32 turn = 0; turn < 10 && scene.bed.Server().HalfOpenCount() == 0; ++turn) {
        CHECK(scene.bed.Server().Receive(scene.bed.Tick()));
        CHECK(scene.bed.Server().Send(scene.bed.Tick()));
        if (scene.bed.Server().HalfOpenCount() == 0) {
            scene.bed.Step();
        }
    }

    REQUIRE(scene.bed.Server().HalfOpenCount() == 1);
    scene.bed.StallClients(TicksPerSecond);
    const uint64 beginNs = scene.bed.NowNs();
    CHECK(scene.bed.RunUntil([&]() noexcept { return scene.client.closed == 1; },
                             30 * TicksPerSecond));
    const uint64 passedMs = (scene.bed.NowNs() - beginNs) / Millisecond;
    CHECK((scene.client.opened == 0 && passedMs >= 4'950 && passedMs <= 5'050));
}

namespace {

// 답이 없는 접속이 멈춘 뒤로 끝나기까지 걸린 ms다. 그 앞에 1초를 돈다.
uint64 MsUntilConnectingEnds(uint32 tickRate, uint32 stallSeconds) noexcept {
    Scene scene;
    NetConnectionBedDesc desc = QuietDesc();
    desc.tickRate = tickRate;
    desc.serverInterval = 1'000'000; // 서버는 돌지 않는다
    CHECK(scene.Start(desc));
    scene.bed.Run(tickRate);
    scene.bed.StallClients(stallSeconds * tickRate);
    const uint64 beginNs = scene.bed.NowNs();
    CHECK(scene.bed.RunUntil([&]() noexcept { return scene.client.closed == 1; }, 30 * tickRate));
    CHECK(scene.client.reason == NetCloseReason::Timeout);
    return (scene.bed.NowNs() - beginNs) / Millisecond;
}

} // namespace

// 답이 없으면 끝난다. 멈춘 동안은 세지 않고, 느리게 도는 끝점도 끝난다.
TEST(NetStall_ConnectingEndsWithoutAnAnswer) {
    const uint64 steadyMs = MsUntilConnectingEnds(TicksPerSecond, 0);
    CHECK((steadyMs >= 3'950 && steadyMs <= 4'050));
    // 멈춘 뒤의 첫 받기가 250 ms를 센다.
    const uint64 stalledMs = MsUntilConnectingEnds(TicksPerSecond, 30);
    CHECK((stalledMs >= 3'700 && stalledMs <= 4'050));
    const uint64 slowMs = MsUntilConnectingEnds(2, 0);
    CHECK((slowMs >= 4'000 && slowMs <= 11'000));
}

// Hello의 키를 합의한 뒤에 멈췄다. 클라이언트의 첫 패킷은 와 있다. 받기 앞에서 멈췄든 받기와 보내기
// 사이에서 멈췄든 그 항목이 남아 있어야 연결이 열린다.
TEST(NetStall_HalfOpenEntriesWaitForWhatHasArrived) {
    for (const NetReceiveMode mode : Modes) {
        for (const bool isBeforeSend : {false, true}) {
            Scene scene;
            REQUIRE(scene.Start(QuietDesc(mode)));
            REQUIRE(scene.bed.RunUntil(
                [&]() noexcept { return scene.bed.Server().HalfOpenCount() == 1; }, 60));
            scene.bed.StallServer(30 * TicksPerSecond);
            if (isBeforeSend) {
                CHECK(scene.bed.Server().Send(scene.bed.Tick()));
                CHECK(scene.bed.Server().HalfOpenCount() == 1);
            }

            scene.bed.Step();
            CHECK((scene.server.opened == 1 && scene.bed.Server().HalfOpenCount() == 0));
        }
    }
}

// 첫 패킷이 오지 않으면 지운다. 멈춘 동안은 세지 않는다.
TEST(NetStall_HalfOpenEntriesEndWithoutAnAnswer) {
    for (const uint32 stallSeconds : {0U, 30U}) {
        Scene scene;
        REQUIRE(scene.Start(QuietDesc()));
        // 답을 받은 클라이언트가 첫 패킷을 보내기 앞에 끊는다.
        for (uint32 tick = 0; tick < 60 && scene.bed.Server().HalfOpenCount() == 0; ++tick) {
            scene.bed.StallServer(1);
            scene.bed.StallClients(1);
        }

        REQUIRE(scene.bed.Server().HalfOpenCount() == 1);
        REQUIRE(scene.bed.Network().BreakSocket(scene.bed.Client(0).LocalAddress()));
        const uint64 beginNs = scene.bed.NowNs();
        for (uint32 tick = 0; tick < stallSeconds * TicksPerSecond; ++tick) {
            scene.bed.StallServer(1);
        }

        CHECK(scene.bed.RunUntil([&]() noexcept { return scene.bed.Server().HalfOpenCount() == 0; },
                                 10 * TicksPerSecond));
        const uint64 passedMs =
            (scene.bed.NowNs() - beginNs) / Millisecond - uint64{stallSeconds} * 1'000;
        CHECK((passedMs >= 4'700 && passedMs <= 5'100));
    }
}

// 마지막 메시지의 확인이 와 있다. 멈춘 시간을 세면 확인을 읽기 앞에 닫는다.
TEST(NetStall_ClosingAfterMessagesReadsTheConfirmation) {
    for (const NetReceiveMode mode : Modes) {
        Scene scene;
        REQUIRE(scene.Open(QuietDesc(mode)));
        scene.bed.Run(30);
        NetConnection& server = scene.ServerSide();
        const uint8 text[] = {1, 2, 3};
        REQUIRE(server.TrySendMessage(Span<const uint8>(text)));
        server.CloseAfterMessages(NetCloseReason::Kicked);
        CHECK(scene.bed.Server().Send(scene.bed.Tick()));
        CHECK(server.State() == NetConnectionState::Open);
        scene.bed.StallServer(30 * TicksPerSecond);
        CHECK(scene.client.messages == 1);
        CHECK(scene.bed.Server().Send(scene.bed.Tick()));
        CHECK(server.State() == NetConnectionState::Open);
        CHECK(scene.bed.Server().Receive(scene.bed.Tick()));
        CHECK(scene.bed.Server().Send(scene.bed.Tick()));
        CHECK(server.State() != NetConnectionState::Open);
        scene.bed.Run(10);
        CHECK((scene.client.closed == 1 && scene.client.reason == NetCloseReason::Kicked));
    }

    // 확인이 오지 않으면 2초 뒤에 닫는다.
    Scene scene;
    REQUIRE(scene.Open(QuietDesc()));
    scene.bed.Run(TicksPerSecond);
    REQUIRE(scene.bed.Network().BreakSocket(scene.bed.Client(0).LocalAddress()));
    const uint8 text[] = {1};
    REQUIRE(scene.ServerSide().TrySendMessage(Span<const uint8>(text)));
    scene.ServerSide().CloseAfterMessages(NetCloseReason::Kicked);
    scene.bed.Run(2 * TicksPerSecond - 4);
    CHECK(scene.ServerSide().State() == NetConnectionState::Open);
    scene.bed.Run(8);
    CHECK((scene.server.closed == 1 || scene.ServerSide().State() != NetConnectionState::Open));
}

// 새 주소를 확인하는 답이 와 있다.
TEST(NetStall_PathChecksReadTheAnswer) {
    for (const NetReceiveMode mode : Modes) {
        Scene scene;
        REQUIRE(scene.Open(QuietDesc(mode)));
        scene.client.packetsPerTick = 1;
        scene.bed.Run(30);
        REQUIRE(scene.bed.Client(0).TryRebind());
        const NetStatBlock& stats = scene.ServerSide().Stats();
        // 새 주소의 첫 패킷을 읽고 확인을 보낸 때다.
        REQUIRE(scene.bed.RunUntil(
            [&]() noexcept {
                return HasEvent(scene.ServerSide(), NetConnectionEventKind::PathProbe);
            },
            30));
        scene.bed.StallServer(30 * TicksPerSecond);
        CHECK(scene.bed.Server().Send(scene.bed.Tick()));
        CHECK(stats.Total(StatPathProbeFailed) == 0);
        scene.bed.Run(2);
        CHECK((stats.Total(StatPathProbeFailed) == 0 && stats.Total(StatPathMigrated) == 1));
    }
}

// 확인이 줄이나 소켓에 있는 것을 잃었다고 하지 않는다. 줄보다 많이 밀렸거나 lane이 함께 멈췄어도
// 같다.
TEST(NetStall_WaitingConfirmationsAreNotLosses) {
    for (const NetReceiveMode mode : Modes) {
        for (const uint32 capacity : {64U, 4096U}) {
            for (const bool isLaneAlive : {true, false}) {
                for (const uint32 ticks : {20U, 5 * TicksPerSecond, 30 * TicksPerSecond}) {
                    Scene scene;
                    NetConnectionBedDesc desc = QuietDesc(mode);
                    desc.receiveQueueCapacity = capacity;
                    desc.connection.receiveQueueCapacity = 4096;
                    desc.connection.maxReceivePackets = 100'000;
                    desc.connection.maxReceiveBytes = 100'000'000;
                    REQUIRE(scene.Open(desc));
                    scene.server.packetsPerTick = 2;
                    scene.client.packetsPerTick = 1;
                    scene.bed.Run(2 * TicksPerSecond);
                    for (uint32 round = 0; round < 3; ++round) {
                        const uint8 text[] = {1, 2, 3};
                        CHECK(scene.ServerSide().TrySendMessage(Span<const uint8>(text)));
                        scene.bed.Step();
                        scene.bed.StallServer(1);
                        CHECK(scene.bed.Server().Receive(scene.bed.Tick()));
                        scene.bed.StallServer(ticks, isLaneAlive);
                        CHECK(scene.bed.Server().Send(scene.bed.Tick()));
                        scene.bed.Run(TicksPerSecond);
                    }

                    const NetConnection& server = scene.ServerSide();
                    CHECK(scene.server.lost == 0);
                    CHECK(server.Stats().Total(StatReliableResent) == 0);
                    CHECK(scene.client.messages == 3);
                }
            }
        }
    }
}

// 한 번에 읽는 상한보다 많이 밀려 확인이 그 뒤에 있다. 다 읽기 앞에는 잃었다고 하지 않는다.
TEST(NetStall_ConfirmationsBehindTheLimitAreNotLosses) {
    constexpr uint32 Waiting = 9'000; // 한 번에 읽는 상한은 4,096개다
    for (const NetReceiveMode mode : Modes) {
        Scene scene;
        NetConnectionBedDesc desc = QuietDesc(mode);
        desc.receiveQueueCapacity = 65'536;
        REQUIRE(scene.Open(desc));
        scene.bed.Run(TicksPerSecond);
        const uint8 raw[] = {RawKind};
        for (uint32 index = 0; index < Waiting; ++index) {
            CHECK(scene.bed.Client(0).TrySendRaw(scene.bed.Server().LocalAddress(),
                                                 Span<const uint8>(raw)));
        }

        scene.server.packetsPerTick = 1;
        CHECK(scene.bed.Server().Send(scene.bed.Tick()));
        scene.server.packetsPerTick = 0;
        scene.bed.StallServer(3 * TicksPerSecond);
        for (uint32 turn = 0; turn < 3; ++turn) {
            CHECK(scene.server.delivered == 0);
            CHECK(scene.bed.Server().Receive(scene.bed.Tick()));
            CHECK(scene.bed.Server().Send(scene.bed.Tick()));
            CHECK(scene.server.lost == 0);
        }

        CHECK(scene.server.delivered == 1);
    }
}

// 정말 사라진 것은 읽고 나면 찾는다.
TEST(NetStall_RealLossesAreFoundAfterReading) {
    for (const NetReceiveMode mode : Modes) {
        Scene scene;
        REQUIRE(scene.Open(QuietDesc(mode)));
        scene.server.packetsPerTick = 1;
        scene.bed.Run(2 * TicksPerSecond);
        REQUIRE(scene.bed.Network().BreakSocket(scene.bed.Client(0).LocalAddress()));
        scene.bed.Run(1);
        scene.bed.StallServer(3 * TicksPerSecond);
        CHECK(scene.bed.Server().Send(scene.bed.Tick()));
        CHECK(scene.server.lost == 0);
        scene.bed.Run(2);
        CHECK(scene.server.lost != 0);
    }
}

// 한 상대가 비울 수 없을 만큼 쏟아부어도 다른 연결의 손실과 시한은 제 빠르기로 간다.
TEST(NetStall_FloodsDoNotHoldTheOthers) {
    constexpr uint32 TickRate = 10;
    constexpr uint32 PerTick = 4'200; // 한 번에 읽는 상한은 4,096개다
    for (const NetReceiveMode mode : Modes) {
        Scene scene;
        NetConnectionBedDesc desc = QuietDesc(mode);
        desc.clientCount = 2;
        desc.tickRate = TickRate;
        desc.receiveQueueCapacity = 65'536;
        REQUIRE(scene.Open(desc));
        scene.server.packetsPerTick = 1;
        scene.bed.Run(3 * TickRate);
        const uint32 lostBefore = scene.server.lost;
        REQUIRE(scene.bed.Network().BreakSocket(scene.bed.Client(1).LocalAddress()));
        const uint8 text[] = {1};
        NetConnection& broken = *scene.bed.Server().FindConnection(2);
        CHECK(broken.TrySendMessage(Span<const uint8>(text)));
        broken.CloseAfterMessages(NetCloseReason::Kicked);
        for (uint32 tick = 0; tick < 4 * TickRate; ++tick) {
            const uint8 raw[] = {RawKind};
            for (uint32 index = 0; index < PerTick; ++index) {
                CHECK(scene.bed.Client(0).TrySendRaw(scene.bed.Server().LocalAddress(),
                                                     Span<const uint8>(raw)));
            }

            // lane에게 모두 읽힌 뒤, 세우지 않고 받는다. 세워 둔 동안은 밀린 것으로 세지 않는다.
            NetEndpoint& server = scene.bed.Server();
            CHECK(server.TryResumeReceiving());
            server.PauseReceiving();
            CHECK(server.TryResumeReceiving());
            CHECK(server.Receive(scene.bed.Tick()));
            CHECK(server.Send(scene.bed.Tick()));
            scene.bed.StallServer(1, false);
            if (tick == TickRate) {
                CHECK(broken.State() == NetConnectionState::Open);
            }
        }

        CHECK(scene.server.lost > lostBefore);
        CHECK(scene.server.closed == 1);
        CHECK(scene.ServerSide().State() == NetConnectionState::Open);
    }
}

namespace {

// 왕복 시간이 어디까지 움직였는지다.
struct RttRange {
    void Add(const NetRttEstimator& rtt) noexcept {
        const double nowMs = static_cast<double>(rtt.SmoothedNs()) / 1e6;
        const double variation = static_cast<double>(rtt.VariationNs()) / 1e6;
        mostMs = math::Max(mostMs, nowMs);
        leastMs = math::Min(leastMs, static_cast<double>(rtt.MinimumNs()) / 1e6);
        mostVariationMs = math::Max(mostVariationMs, variation);
    }

    double mostMs = 0.0;
    double leastMs = 1e9;
    double mostVariationMs = 0.0;
};

enum class Stalled : uint8 {
    Server,
    ServerBeforeSend,
    Client
};

void Stall(Scene& scene, Stalled who, uint32 ticks) noexcept {
    if (who == Stalled::Client) {
        scene.bed.StallClients(ticks);
    } else if (who == Stalled::Server) {
        scene.bed.StallServer(ticks);
    } else {
        scene.StallServerBeforeSend(ticks);
    }
}

} // namespace

#if ROCKS_WITH_NET_SIMULATION
// 어느 쪽이 어디에서 멈춰도 양쪽이 재는 왕복 시간은 그대로다. 멈췄다고 알린 첫 ACK들이 사라져도
// 같다.
TEST(NetStall_RoundTripsStayTheSame) {
    constexpr uint32 StallTicks[] = {24, 54, 180, 60, 480}; // 0.4, 0.9, 3, 1, 8초
    for (const NetReceiveMode mode : Modes) {
        for (const Stalled who : {Stalled::Server, Stalled::ServerBeforeSend, Stalled::Client}) {
            for (const bool losesFirst : {false, true}) {
                Scene scene;
                NetConnectionBedDesc desc = QuietDesc(mode);
                desc.connection.receiveQueueCapacity = 4096;
                desc.connection.maxReceivePackets = 100'000;
                NetSimulationConditions line;
                line.delayMs = 20.0F;
                if (who == Stalled::Client) {
                    REQUIRE(scene.OpenWithLine(desc, line));
                } else {
                    desc.conditions = line;
                    REQUIRE(scene.Open(desc));
                }

                NetConditionSimulator& simulator =
                    *(who == Stalled::Client ? scene.bed.Server() : scene.bed.Client(0))
                         .Simulator();
                scene.server.packetsPerTick = 1;
                scene.client.packetsPerTick = 1;
                scene.bed.Run(5 * TicksPerSecond);
                RttRange before[2];
                RttRange after[2];
                const auto run = [&](uint32 ticks, RttRange(&ranges)[2]) noexcept {
                    for (uint32 tick = 0; tick < ticks; ++tick) {
                        scene.bed.Step();
                        ranges[0].Add(scene.ServerSide().Rtt());
                        ranges[1].Add(scene.bed.ClientConnection(0)->Rtt());
                    }
                };
                run(2 * TicksPerSecond, before);
                const uint32 lostBefore = scene.server.lost;
                for (const uint32 ticks : StallTicks) {
                    Stall(scene, who, ticks);
                    if (losesFirst) {
                        NetSimulationConditions blocked = line;
                        blocked.blocked = true;
                        simulator.SetConditions(blocked);
                        run(2, after);
                        simulator.SetConditions(line);
                    }

                    run(TicksPerSecond / 2, after);
                }

                run(2 * TicksPerSecond, after);
                for (uint32 side = 0; side < 2; ++side) {
                    CHECK(after[side].mostMs < before[side].mostMs + 4.0);
                    // 받기와 보내기 사이에서 멈추면 그 뒤로 받자마자 보내므로 한 tick 짧은 표본이
                    // 하나 나온다.
                    CHECK(after[side].leastMs > before[side].leastMs - TickMs - 0.1);
                    CHECK(after[side].mostVariationMs < before[side].mostVariationMs + TickMs / 2);
                }

                CHECK((who == Stalled::Client || losesFirst || scene.server.lost == lostBefore));
            }
        }
    }
}

// 늘 느리게 돌거나 자주 멈추는 상대와도 표본을 얻고, 잃지 않은 것을 잃었다고 하지 않는다.
TEST(NetStall_SlowEndpointsAreStillMeasured) {
    struct Way {
        uint32 firstTicks;
        uint32 secondTicks;
        uint32 awakeTicks; // 첫 간격으로 이만큼 돈 뒤에 둘째 간격으로 한 번 돈다
        float delayMs;
    };
    constexpr Way Ways[] = {{30, 30, 30, 10.0F},
                            {90, 90, 90, 10.0F},
                            {1, 18, 1, 10.0F},
                            {1, 24, 36, 25.0F},
                            {1, 24, 36, 450.0F}};
    for (const Way& way : Ways) {
        Scene scene;
        NetConnectionBedDesc desc = QuietDesc();
        desc.connection.receiveQueueCapacity = 4096;
        desc.connection.maxReceivePackets = 100'000;
        desc.conditions.delayMs = way.delayMs;
        REQUIRE(scene.Open(desc));
        scene.server.packetsPerTick = 1;
        scene.client.packetsPerTick = 1;
        uint32 lostEarly[2] = {};
        uint32 tick = 0;
        for (const uint32 endTick : {15 * TicksPerSecond, 60 * TicksPerSecond}) {
            while (tick < endTick) {
                for (uint32 awake = 0; awake < way.awakeTicks; awake += way.firstTicks) {
                    scene.bed.StallServer(way.firstTicks - 1);
                    scene.bed.Step();
                    tick += way.firstTicks;
                }

                scene.bed.StallServer(way.secondTicks - 1);
                scene.bed.Step();
                tick += way.secondTicks;
            }

            if (endTick != 60 * TicksPerSecond) {
                lostEarly[0] = scene.server.lost;
                lostEarly[1] = scene.client.lost;
            }
        }

        const NetConnection& client = *scene.bed.ClientConnection(0);
        CHECK((scene.ServerSide().Rtt().HasSample() && client.Rtt().HasSample()));
        CHECK(scene.server.lost == lostEarly[0]);
        // 확인에 걸리는 시간은 1초 남짓까지만 배운다. 그보다 드물게 도는 서버에 보낸 것은 차례마다
        // 앞의 몇이 손실로 보인다.
        const uint32 turns = (60 - 15) * TicksPerSecond / way.firstTicks;
        const uint32 most = way.firstTicks > TicksPerSecond ? turns * 14 : 0;
        CHECK(scene.client.lost - lostEarly[1] <= most);
    }
}

namespace {

// 서버가 초당 60 KB쯤 보내는 연결이다.
NetConnectionBedDesc LoadedDesc(uint32 waitingPackets = 4096) noexcept {
    NetConnectionBedDesc desc = QuietDesc();
    desc.connection.receiveQueueCapacity = waitingPackets;
    return desc;
}

NetSimulationConditions LoadedLine() noexcept {
    NetSimulationConditions line;
    line.delayMs = 20.0F;
    return line;
}

void Load(Scene& scene) noexcept {
    scene.server.packetsPerTick = 1;
    scene.server.fillBytes = 900;
    scene.client.packetsPerTick = 1;
}

} // namespace

// 맵을 읽느라 멈췄던 접속자에게 앞의 속도로 보낸다. 평가하는 주기의 어디에서 멈췄든 같다.
TEST(NetStall_TheRateComesBackWithThePeer) {
    for (const uint32 ticks : {18U, 60U, 180U, 1'800U}) {
        for (uint32 phase = 0; phase < 8; ++phase) {
            Scene scene;
            REQUIRE(scene.OpenWithLine(LoadedDesc(), LoadedLine()));
            Load(scene);
            scene.bed.Run(4 * TicksPerSecond + phase * 4);
            const uint32 before = scene.ServerSide().SendRate();
            CHECK(before == 64'000);
            scene.bed.StallClients(ticks);
            CHECK((ticks < 180 || scene.ServerSide().SendRate() < before));
            scene.bed.Run(TicksPerSecond / 4);
            for (uint32 tick = 0; tick < 3 * TicksPerSecond; ++tick) {
                CHECK(scene.ServerSide().SendRate() == before);
                scene.bed.Step();
            }
        }
    }
}

// 멈춘 동안 온 것이 상대의 자리를 넘쳐 버려졌다. 그것도 회선의 손실이 아니다.
TEST(NetStall_WhatTheStalledPeerDropsIsNotTheLine) {
    for (uint32 phase = 0; phase < 8; ++phase) {
        Scene scene;
        REQUIRE(scene.OpenWithLine(LoadedDesc(64), LoadedLine()));
        Load(scene);
        scene.bed.Run(4 * TicksPerSecond + phase * 4);
        const uint32 before = scene.ServerSide().SendRate();
        scene.bed.StallClients(5 * TicksPerSecond);
        scene.bed.Run(TicksPerSecond / 4);
        uint32 least = before;
        for (uint32 tick = 0; tick < 3 * TicksPerSecond; ++tick) {
            least = math::Min(least, scene.ServerSide().SendRate());
            scene.bed.Step();
        }

        CHECK(least == before);
    }
}

// 서버가 접속을 받은 뒤 멈췄다 연결을 열었다. 클라이언트는 그동안 속도를 낮췄고, 서버의 첫 ACK가
// 멈췄다고 알린다.
TEST(NetStall_NewConnectionsHearOfTheStall) {
    // 접속하는 동안 클라이언트가 여러 번 멈췄어도 같다.
    for (const uint32 hitches : {0U, 10U}) {
        Scene scene;
        NetConnectionBedDesc desc = LoadedDesc();
        desc.serverInterval = 1'000'000; // 서버는 부를 때만 돈다
        REQUIRE(scene.Start(desc));
        const auto turnServer = [&]() noexcept {
            CHECK(scene.bed.Server().Receive(scene.bed.Tick()));
            CHECK(scene.bed.Server().Send(scene.bed.Tick()));
        };
        scene.bed.Step();
        for (uint32 hitch = 0; hitch < hitches; ++hitch) {
            scene.bed.StallClients(11);
            scene.bed.Run(4);
        }

        scene.client.packetsPerTick = 1;
        scene.client.fillBytes = 900;
        for (uint32 turn = 0; turn < 10 && scene.client.opened == 0; ++turn) {
            turnServer();
            scene.bed.Step();
        }

        REQUIRE((scene.client.opened == 1 && scene.server.opened == 0));
        const NetConnection& client = *scene.bed.ClientConnection(0);
        const uint32 before = client.SendRate();
        scene.bed.Run(3 * TicksPerSecond);
        CHECK(client.SendRate() < before);
        for (uint32 tick = 0; tick < TicksPerSecond / 4; ++tick) {
            turnServer();
            scene.bed.Step();
        }

        CHECK((scene.server.opened == 1 && client.SendRate() == before));
        CHECK(HasEvent(client, NetConnectionEventKind::LossForgiven));
    }
}

// 멈춤이 끝난 뒤에 연 연결은 알릴 것이 없다. 첫 ACK부터 표본을 얻는다.
TEST(NetStall_LaterConnectionsAreMeasuredAtOnce) {
    Scene scene;
    NetConnectionBedDesc desc = QuietDesc();
    desc.clientCount = 2;
    REQUIRE(scene.bed.TryInitialize(desc, scene.server, scene.client));
    scene.client.packetsPerTick = 1;
    uint32 ticks[2] = {};
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(scene.bed.Client(index).TryConnect(scene.bed.Server().LocalAddress(),
                                                   scene.bed.Server().PublicKey()));
        const NetConnection& client = *scene.bed.ClientConnection(index);
        while (!client.Rtt().HasSample() && ticks[index] < TicksPerSecond) {
            scene.bed.Step();
            ++ticks[index];
        }

        scene.bed.StallServer(TicksPerSecond);
        scene.bed.Run(TicksPerSecond);
    }

    CHECK((ticks[0] == ticks[1] && ticks[0] < TicksPerSecond));
}

// 로드는 길고 짧은 멈춤이 잇따른다.
TEST(NetStall_TheRateSurvivesAStringOfStalls) {
    for (uint32 phase = 0; phase < 4; ++phase) {
        Scene scene;
        REQUIRE(scene.OpenWithLine(LoadedDesc(), LoadedLine()));
        Load(scene);
        scene.bed.Run(4 * TicksPerSecond + phase * 7);
        // 표본 없이 시작하는 구간의 상한(8)보다 여러 번이다.
        for (uint32 round = 0; round < 3; ++round) {
            for (const uint32 ticks : {24U, 54U, 180U, 60U, 480U}) {
                scene.bed.StallClients(ticks);
                scene.bed.Run(6);
            }
        }

        scene.bed.Run(TicksPerSecond / 4);
        CHECK(scene.ServerSide().SendRate() == 64'000);
    }
}

// 회선이 정말 끊겼거나, 멈춘 쪽이 이쪽이면 되돌리지 않는다.
TEST(NetStall_OutagesDoNotRestoreTheRate) {
    Scene scene;
    REQUIRE(scene.OpenWithLine(LoadedDesc(), LoadedLine()));
    Load(scene);
    scene.bed.Run(4 * TicksPerSecond);
    NetSimulationConditions blocked = LoadedLine();
    blocked.blocked = true;
    scene.bed.Server().Simulator()->SetConditions(blocked);
    scene.bed.Run(3 * TicksPerSecond);
    const uint32 lowered = scene.ServerSide().SendRate();
    CHECK(lowered < 40'000);
    scene.bed.Server().Simulator()->SetConditions(LoadedLine());
    scene.bed.Run(TicksPerSecond);
    CHECK(scene.ServerSide().SendRate() <= lowered);

    // 끊긴 동안 이쪽이 멈췄다.
    Scene own;
    REQUIRE(own.OpenWithLine(LoadedDesc(), LoadedLine()));
    Load(own);
    own.bed.Run(4 * TicksPerSecond);
    own.bed.Server().Simulator()->SetConditions(blocked);
    own.bed.Run(3 * TicksPerSecond);
    const uint32 ownLowered = own.ServerSide().SendRate();
    CHECK(ownLowered < 40'000);
    own.StallServerBeforeSend(TicksPerSecond);
    own.bed.Server().Simulator()->SetConditions(LoadedLine());
    own.bed.Run(TicksPerSecond / 4);
    CHECK(own.ServerSide().SendRate() <= ownLowered);
}

// 막힌 회선에서 자주 멈추는 상대다. 되돌리기가 막힘을 가리면 버리는 것이 늘어난다.
TEST(NetStall_CongestedLinesStayLow) {
    Scene scene;
    NetSimulationConditions line = LoadedLine();
    line.rateLimitBytesPerSecond = 20'000;
    REQUIRE(scene.OpenWithLine(LoadedDesc(), line));
    Load(scene);
    scene.bed.Run(10 * TicksPerSecond);
    const uint32 lostBefore = scene.server.lost;
    const uint32 deliveredBefore = scene.server.delivered;
    for (uint32 round = 0; round < 60; ++round) {
        scene.bed.StallClients(18);
        scene.bed.Run(36);
    }

    const uint32 lost = scene.server.lost - lostBefore;
    const uint32 delivered = scene.server.delivered - deliveredBefore;
    CHECK((lost * 100 < (lost + delivered) * 10 && delivered > 54 * 14));
}

// 막혀 있던 때에 상대가 멈췄으면 멈춘 동안 낮춘 속도를 되돌리지 않는다.
TEST(NetStall_CongestedRatesAreNotRestored) {
    Scene scene;
    REQUIRE(scene.OpenWithLine(LoadedDesc(), LoadedLine()));
    Load(scene);
    scene.bed.Run(4 * TicksPerSecond);
    NetSimulationConditions slow = LoadedLine();
    slow.rateLimitBytesPerSecond = 20'000;
    scene.bed.Server().Simulator()->SetConditions(slow);
    scene.bed.Run(TicksPerSecond);
    scene.bed.StallClients(3 * TicksPerSecond);
    const uint32 lowered = scene.ServerSide().SendRate();
    CHECK(lowered < 40'000);
    scene.bed.Run(TicksPerSecond / 4);
    CHECK(scene.ServerSide().SendRate() <= lowered);
}

// 상대가 멈춘 동안 회선이 잃은 것 가운데 아직 정하지 않은 것은, 멈춤이 끝난 뒤의 ACK가 드러내므로
// 센다.
TEST(NetStall_LossesTheAckRevealsCount) {
    Scene scene;
    REQUIRE(scene.OpenWithLine(QuietDesc(), LoadedLine()));
    scene.server.packetsPerTick = 4;
    scene.client.packetsPerTick = 1;
    scene.bed.Run(4 * TicksPerSecond);
    NetSimulationConditions blocked = LoadedLine();
    blocked.blocked = true;
    scene.bed.StallClients(5);
    scene.bed.Server().Simulator()->SetConditions(blocked);
    scene.bed.StallClients(3);
    scene.bed.Server().Simulator()->SetConditions(LoadedLine());
    scene.bed.StallClients(2); // 뒤의 것이 도착해 있어 앞의 것이 사라진 줄 안다
    scene.bed.Run(10);
    CHECK(scene.ServerSide().Stats().Value(StatConnLossPct) > 3.0);
}

// 멈춘 동안 잃었다고 본 것이 모두 도착해도 그 뒤의 진짜 손실을 가리지 않는다.
TEST(NetStall_LateArrivalsDoNotHideTheLosses) {
    Scene scene;
    REQUIRE(scene.OpenWithLine(QuietDesc(), LoadedLine()));
    scene.server.packetsPerTick = 4;
    scene.client.packetsPerTick = 1;
    scene.bed.Run(4 * TicksPerSecond);
    scene.bed.StallClients(3 * TicksPerSecond);
    NetSimulationConditions lossy = LoadedLine();
    lossy.lossPercent = 50.0F;
    scene.bed.Server().Simulator()->SetConditions(lossy);
    scene.bed.Run(TicksPerSecond / 2);
    CHECK(scene.ServerSide().Stats().Value(StatConnLossPct) > 30.0);
}

// 아주 오래 멈춘 상대가 처음 확인한 것은 장부에서 밀려난 번호다. 그것으로 손실 시한을 늘리지
// 않는다.
TEST(NetStall_ForgottenNumbersDoNotSlowTheLosses) {
    Scene scene;
    REQUIRE(scene.OpenWithLine(QuietDesc(), LoadedLine()));
    scene.server.packetsPerTick = 4;
    scene.client.packetsPerTick = 1;
    scene.bed.Run(4 * TicksPerSecond);
    const uint64 before = scene.ServerSide().Rtt().LossDelayNs(0);
    scene.bed.StallClients(TicksPerSecond * 60);
    for (uint32 tick = 0; tick < TicksPerSecond; ++tick) {
        scene.bed.Step();
        CHECK(scene.ServerSide().Rtt().LossDelayNs(0) < before + before / 2);
    }
}

// 막힌 회선에서 새 주소로 옮긴 바로 뒤에 멈췄다. 옛 길의 막힘은 새 길의 속도와 상관없다.
TEST(NetStall_ANewPathForgetsTheCongestion) {
    Scene scene;
    NetSimulationConditions line = LoadedLine();
    line.rateLimitBytesPerSecond = 20'000;
    REQUIRE(scene.OpenWithLine(LoadedDesc(), LoadedLine()));
    Load(scene);
    scene.bed.Run(4 * TicksPerSecond);
    scene.bed.Server().Simulator()->SetConditions(line);
    scene.bed.Run(TicksPerSecond);
    const NetStatBlock& stats = scene.ServerSide().Stats();
    REQUIRE(scene.bed.Client(0).TryRebind());
    REQUIRE(scene.bed.RunUntil([&]() noexcept { return stats.Total(StatPathMigrated) == 1; }, 120));
    scene.bed.Server().Simulator()->SetConditions(LoadedLine());
    const uint32 before = scene.ServerSide().SendRate();
    scene.bed.StallClients(3 * TicksPerSecond);
    const uint32 lowered = scene.ServerSide().SendRate();
    scene.bed.Run(TicksPerSecond / 4);
    CHECK((lowered < before && scene.ServerSide().SendRate() == before));
}

// 왕복 시간이 멈추는 간격만큼 긴 상대다. 재는 구간을 새로 시작해도 확인에 걸리는 시간은 이어서
// 배우므로, 처음 얼마 뒤로는 늦은 확인을 손실로 보지 않는다.
TEST(NetStall_ConfirmationsAreLearnedThroughStalls) {
    Scene scene;
    NetSimulationConditions line;
    line.delayMs = 450.0F;
    REQUIRE(scene.OpenWithLine(LoadedDesc(), line));
    scene.server.packetsPerTick = 1;
    scene.client.packetsPerTick = 1;
    scene.bed.Run(4 * TicksPerSecond);
    const auto stallFor = [&](uint32 seconds) noexcept {
        for (uint32 tick = 0; tick < seconds * TicksPerSecond; tick += 84) {
            scene.bed.StallClients(54);
            scene.bed.Run(30);
        }
    };
    stallFor(10);
    const uint32 lostEarly = scene.server.lost;
    stallFor(50);
    CHECK(scene.server.lost == lostEarly);
}
#endif

} // namespace net_stall_tests_file
} // namespace rocks::net::test
