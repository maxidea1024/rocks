#include "../Private/NetMetricsText.h"
#include "NetMetricsTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetStatPublisher.h>
#include <NetDiagnostics/NetMetrics.h>
#include <NetSocket/NetConditionSimulator.h>
#include <NetSocket/NetMachineName.h>
#include <NetSocket/NetSocket.h>
#include <NetSocket/NetSocketStats.h>
#include <NetTestFixtures/NetConnectionBed.h>
#include <NetTransport/NetTransportStats.h>
#include <Platform/Clock.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <math.h>

// 끝점 하나의 운영 지표를 가상 시각으로 돌린다(Docs/Design/GameNetworking 7.56·7.57절). 값은 쓴
// 파일에서 다시 읽어 견준다.
namespace rocks::net::test {
namespace net_metrics_tests_file {
namespace {

using metrics::GateFiles;
using metrics::Lines;
using metrics::PatientMs;
using rocks::test::config::ScratchTree;

constexpr uint32 TicksPerSecond = 60;
constexpr uint64 MsNs = 1'000'000;
// IPv4와 메모리 망의 주소는 datagram마다 IP와 UDP의 머리가 28 byte다.
constexpr double HeaderBytes = 28.0;

struct Quiet final : public NetConnectionClient {
    NetFrameOutcome OnFrame(NetConnection&, NetFrameKind, NetBitReader&) noexcept override {
        return NetFrameOutcome::Rejected;
    }

    bool WriteFrames(NetConnection&, NetPacketWriter&, uint32) noexcept override {
        return false;
    }
};

struct Watch {
    // clients의 수만큼 시험대를 만들고 connected개만 접속시킨다.
    bool Open(uint32 clients = 1, uint32 connected = 1) noexcept {
        NetConnectionBedDesc desc;
        desc.clientCount = clients;
        desc.connection.timeoutMs = 60'000;
        if (!scratch.Make() || !bed.TryInitialize(desc, quiet, quiet)) {
            return false;
        }

        for (uint32 index = 0; index < connected; ++index) {
            if (!Connect(index)) {
                return false;
            }
        }

        bed.Run(2 * TicksPerSecond);
        // Path::Combine 없이도 되는 짧은 이름이다.
        (void)path.TryAppendFormat("{}/metrics.jsonl", StringView(scratch.root, scratch.length));
        return bed.Server().ConnectionCount() == connected;
    }

    bool Connect(uint32 index) noexcept {
        return static_cast<bool>(
            bed.Client(index).TryConnect(bed.Server().LocalAddress(), bed.Server().PublicKey()));
    }

    Result<void> Start(uint32 intervalMs = 1'000, NetMetricsDesc desc = {}) noexcept {
        desc.settings.intervalMs = intervalMs;
        desc.settings.filePath = path.View();
        desc.settings.stopTimeoutMs = PatientMs;
        desc.maxPlayers = 4;
        desc.tickRate = TicksPerSecond;
        return metrics.TryStart(bed.Server(), desc);
    }

    void Step(uint64 tickNs = 0) noexcept {
        {
            // 서버 호스트처럼 끝점의 일을 단계로 잰다.
            const NetStageSpan span(bed.Server().Stages(), NetStage::ReceiveProcess);
            bed.Step();
        }

        Note(tickNs);
        metrics.Update({.world = "Arena", .players = bed.Server().ConnectionCount()});
    }

    void Note(uint64 tickNs) noexcept {
        NetStageClock& stages = bed.Server().Stages();
        stages.FinishTick();
        metrics.NoteTick(stages.Last(), tickNs);
    }

    void Run(uint32 ticks) noexcept {
        for (uint32 index = 0; index < ticks; ++index) {
            Step();
        }
    }

    void Finish() noexcept {
        metrics.Finish({.world = "Arena"});
    }

    uint64 Total(const NetStat& stat) noexcept {
        return bed.Server().Stats().LifetimeTotal(stat);
    }

    NetConnection* Link(uint32 index) noexcept {
        NetConnection* found = nullptr;
        uint32 seen = 0;
        bed.Server().ForEachConnection([&](NetConnection& connection) noexcept {
            found = seen++ == index ? &connection : found;
        });
        return found;
    }

    ScratchTree scratch;
    StringBuilder<> path{NetAllocator()};
    Quiet quiet;
    NetConnectionBed bed;
    NetMetrics metrics; // 끝점보다 먼저 없어진다
};

bool Near(double value, double expected) noexcept {
    // 줄에는 소수 넷째 자리까지 적고, 연결마다의 값은 float으로 모은다.
    return fabs(value - expected) <= 1e-3 + fabs(expected) * 1e-5;
}

} // namespace

// 간격마다 하나씩 나오고, 끝낼 때 하나 더 나온다. 구간의 수를 더하면 전체와 같다.
TEST(NetMetrics_BatchesFollowTheInterval) {
    Watch watch;
    REQUIRE(watch.Open());
    const uint64 sentBefore = watch.Total(StatSocketSentDatagrams);
    const uint64 bytesBefore = watch.Total(StatSocketSentWireBytes);
    REQUIRE(watch.Start(
        1'000, {.serverName = "eu-1", .build = "b7", .configuration = "Debug", .run = 0xAB}));
    CHECK(watch.Start().Error() == ErrorCode::Busy);
    watch.Run(150);
    watch.Finish();
    const uint64 sent = watch.Total(StatSocketSentDatagrams) - sentBefore;
    const uint64 bytes = watch.Total(StatSocketSentWireBytes) - bytesBefore;

    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 3);
    CHECK(lines.broken == 0);
    double seconds = 0.0;
    for (usize index = 0; index < 3; ++index) {
        CHECK(lines.Number(index, "v") == 1.0);
        CHECK(lines.Number(index, "seq") == static_cast<double>(index));
        CHECK(lines.Has(index, "final") == (index == 2));
        CHECK(lines.Find(index, "run").GetString() == StringView("00000000000000ab"));
        CHECK(lines.Find(index, "time").GetString().EndsWith("Z"));
        seconds += lines.Number(index, "seconds");
    }

    CHECK(Near(lines.Number(0, "seconds"), 1.0) || Near(lines.Number(0, "seconds"), 61.0 / 60.0));
    CHECK(Near(seconds, 150.0 / 60.0));
    CHECK(lines.Sum("tick.count") == 150.0);
    CHECK(sent != 0 && lines.Sum("traffic.sent_datagrams") == static_cast<double>(sent));
    CHECK(lines.Sum("traffic.sent_wire_bytes") == static_cast<double>(bytes));
    CHECK(lines.Sum("traffic.sent_bytes") + static_cast<double>(sent) * HeaderBytes ==
          static_cast<double>(bytes));
    CHECK(lines.Find(0, "server.name").GetString() == StringView("eu-1"));
    CHECK(lines.Find(0, "server.world").GetString() == StringView("Arena"));
    CHECK(lines.Find(0, "server.build").GetString() == StringView("b7"));
    CHECK(lines.Find(0, "server.configuration").GetString() == StringView("Debug"));
    CHECK(lines.Number(0, "server.max_players") == 4.0);
    CHECK(lines.Number(0, "players") == 1.0 && lines.Number(0, "connections") == 1.0);
    // 이 구간에 접속한 것이 없다. 서버 루프가 tick의 길이를 주지 않았다.
    CHECK(!lines.Has(0, "join") && !lines.Has(0, "tick.duration_ms"));
}

// 서버가 멈춰 여러 간격을 넘겨도 밀린 묶음을 몰아 내지 않는다.
TEST(NetMetrics_LateFrameMakesOneBatch) {
    Watch watch;
    REQUIRE(watch.Open());
    REQUIRE(watch.Start());
    watch.Run(30);
    watch.bed.StallServer(5 * TicksPerSecond);
    watch.Run(1 + TicksPerSecond + 10);
    watch.Finish();
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 3);
    CHECK(lines.Number(0, "seconds") > 5.4 && lines.Number(0, "seconds") < 5.6);
    CHECK(lines.Number(0, "tick.count") == 31.0);
    CHECK(lines.Number(0, "tick.hz") < 6.0);
    CHECK(lines.Number(1, "seconds") < 1.1);
}

// net.stats.reset은 지표에 닿지 않는다.
TEST(NetMetrics_IgnoresStatReset) {
    Watch watch;
    REQUIRE(watch.Open());
    const uint64 before = watch.Total(StatSocketSentDatagrams);
    REQUIRE(watch.Start());
    watch.Run(40);
    watch.bed.Server().Stats().Reset();
    watch.Run(40);
    watch.Finish();
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 2);
    CHECK(lines.Sum("traffic.sent_datagrams") ==
          static_cast<double>(watch.Total(StatSocketSentDatagrams) - before));
}

// 꺼 둔 동안의 것은 어느 묶음에도 들지 않는다. 채우던 묶음은 버린다.
TEST(NetMetrics_TurnsOffAndOnAgain) {
    Watch watch;
    REQUIRE(watch.Open());
    REQUIRE(watch.Start());
    // 묶음 하나를 내보내고 다음 것을 채우던 중에 끈다.
    watch.Run(90);
    REQUIRE(watch.metrics.BatchCount() == 1);
    watch.metrics.SetInterval(0);
    watch.Run(200);
    const uint64 before = watch.Total(StatSocketSentDatagrams);
    watch.metrics.SetInterval(1'000);
    watch.Run(90);
    // 짧은 간격으로 바꾸면 그 간격이 바로 쓰인다. 범위 밖이면 안으로 맞춘다.
    watch.metrics.SetInterval(1);
    watch.Run(35);
    watch.Finish();
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 4);
    CHECK(lines.Number(1, "seq") == 1.0);
    CHECK(lines.Number(1, "seconds") < 1.1);
    CHECK(lines.Sum("tick.count") - lines.Number(0, "tick.count") == 125.0);
    CHECK(lines.Sum("traffic.sent_datagrams") - lines.Number(0, "traffic.sent_datagrams") ==
          static_cast<double>(watch.Total(StatSocketSentDatagrams) - before));

    // 처음부터 꺼져 있으면 아무것도 쓰지 않는다.
    Watch off;
    REQUIRE(off.Open());
    REQUIRE(off.Start(0));
    off.Run(90);
    off.Finish();
    bool exists = true;
    CHECK(platform::PhysicalFileSystem().FileExists(off.path.View().Data(), off.path.ByteCount(),
                                                    exists));
    CHECK(!exists);
}

// 문제의 수는 그 구간의 것이고, 없던 것은 적지 않는다.
TEST(NetMetrics_FaultsBelongToTheirInterval) {
    Watch watch;
    REQUIRE(watch.Open());
    NetStatBlock& host = watch.bed.Server().Stats().Host();
    host.Add(StatHandshakeDroppedRate, 7); // 켜기 전의 것이다
    REQUIRE(watch.Start());
    host.Add(StatHandshakeDroppedRate, 2);
    watch.Run(70);
    REQUIRE(watch.metrics.BatchCount() == 1);
    host.Add(StatHandshakeDroppedRate, 3);
    host.Add(StatHandshakeDroppedFormat, 1);
    watch.Run(TicksPerSecond);
    REQUIRE(watch.metrics.BatchCount() == 2);
    watch.Finish();

    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 3);
    const auto count = [&lines](usize index, StringView name) noexcept {
        const auto found = lines.Find(index, "faults").Find(name);
        return found.IsValid() ? found.TryGetDouble().Value() : 0.0;
    };
    CHECK(count(0, "handshake.dropped.rate") == 2.0);
    CHECK(count(0, "handshake.dropped.format") == 0.0);
    CHECK(count(1, "handshake.dropped.rate") == 3.0);
    CHECK(count(1, "handshake.dropped.format") == 1.0);
    CHECK(count(2, "handshake.dropped.rate") == 0.0);
}

// 재지 않은 것은 0이 아니라 없는 칸이다.
TEST(NetMetrics_NoConnectionsHaveNoSpread) {
    Watch watch;
    REQUIRE(watch.Open(1, 0));
    REQUIRE(watch.Start());
    watch.Run(70);
    watch.Finish();
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 2);
    CHECK(!lines.Has(0, "conn") && !lines.Has(1, "conn"));
    CHECK(lines.Number(0, "connections") == 0.0);
    CHECK(lines.Has(0, "traffic") && lines.Has(0, "memory.net_bytes"));
}

// 연결마다의 양은 그 연결이 있던 시간으로 나눈다. 1초가 안 된 것과 나간 것은 분포에 없다.
TEST(NetMetrics_ConnectionRatesUseTheirOwnTime) {
    Watch watch;
    REQUIRE(watch.Open(4, 2));
    // 켜기 전에 한동안 거의 보내지 않았다. 접속한 때부터 나누면 값이 크게 작아진다.
    watch.bed.StallServer(6 * TicksPerSecond);
    REQUIRE(watch.bed.Server().ConnectionCount() == 2);
    REQUIRE(watch.Start(4'000));
    NetConnection* const first = watch.Link(0);
    NetConnection* const second = watch.Link(1);
    REQUIRE(first != nullptr && second != nullptr);
    NetConnection& stays = *first;
    const uint64 bytes = stays.Stats().Total(StatPacketSentBytes);
    const uint64 packets = stays.Stats().Total(StatPacketSent);
    const uint64 beginNs = watch.bed.NowNs();
    watch.Run(TicksPerSecond);
    second->Close(NetCloseReason::Kicked);
    watch.Run(TicksPerSecond / 2);
    REQUIRE(watch.bed.Server().ConnectionCount() == 1);
    REQUIRE(watch.Connect(2));
    watch.Run(TicksPerSecond + TicksPerSecond / 2 + 40);
    REQUIRE(watch.bed.Server().ConnectionCount() == 2);
    REQUIRE(watch.Connect(3));
    // 셋째는 이 구간에 접속해 1초를 넘긴다. 넷째는 묶음을 만들 때 1초가 안 됐다.
    REQUIRE(watch.bed.RunUntil([&]() noexcept { return watch.bed.Server().ConnectionCount() == 3; },
                               30));
    while (watch.bed.NowNs() - beginNs < 4'000 * MsNs) {
        watch.Step();
    }

    const NetConnection* const third = watch.Link(1);
    REQUIRE(third != nullptr);
    const NetConnection& joined = *third;
    const double joinedSeconds = static_cast<double>(watch.bed.NowNs() - joined.StartNs()) * 1e-9;
    const double joinedBps =
        (static_cast<double>(joined.Stats().Total(StatPacketSentBytes)) +
         static_cast<double>(joined.Stats().Total(StatPacketSent)) * HeaderBytes) *
        8.0 / joinedSeconds;
    const double seconds = static_cast<double>(watch.bed.NowNs() - beginNs) * 1e-9;
    const double staysPps =
        static_cast<double>(stays.Stats().Total(StatPacketSent) - packets) / seconds;
    const double staysBps = (static_cast<double>(stays.Stats().Total(StatPacketSentBytes) - bytes) +
                             staysPps * seconds * HeaderBytes) *
                            8.0 / seconds;
    watch.Finish();

    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 2);
    // 마지막 tick의 시각은 Step이 옮긴 뒤의 것이라 한 tick까지 어긋난다.
    const auto isClose = [](double value, double expected) noexcept {
        return fabs(value - expected) <= expected * 0.03;
    };
    const double low = joinedBps < staysBps ? joinedBps : staysBps;
    const double high = joinedBps < staysBps ? staysBps : joinedBps;
    CHECK(isClose(lines.Number(0, "conn.sent_bps.p50"), low));
    CHECK(isClose(lines.Number(0, "conn.sent_bps.max"), high));
    CHECK(isClose(lines.Number(0, "conn.sent_bps.mean"), (low + high) / 2.0));
    CHECK(lines.Has(0, "conn.recv_bps.p95") && lines.Has(0, "conn.recv_pps.p95"));
    CHECK(lines.Has(0, "conn.rtt_ms.p50") && lines.Has(0, "conn.loss_pct.max"));
    const double staysRate = static_cast<double>(stays.SendRate()) * 8.0;
    CHECK(Near(lines.Number(0, "conn.rate_bps.max"), staysRate) ||
          lines.Number(0, "conn.rate_bps.max") > staysRate);
    // 접속은 셋째와 넷째 둘이다. 세션이 없는 시험대라 join의 수는 세지 않는다.
    CHECK(lines.Number(0, "connections") == 3.0);
}

// 최댓값은 1초마다 본 것 가운데 가장 큰 것이고, 분위 값은 끝난 때의 것이다.
TEST(NetMetrics_KeepsTheWorstOfTheInterval) {
    Watch watch;
    REQUIRE(watch.Open());
    REQUIRE(watch.Start(5'000));
    NetConditionSimulator* const simulator = watch.bed.Server().Simulator();
    if (simulator == nullptr) {
        return; // 시뮬레이터가 빠진 구성이다
    }

    NetSimulationConditions worse;
    worse.delayMs = 400.0F;
    simulator->SetConditions(worse);
    watch.Run(2 * TicksPerSecond);
    simulator->SetConditions({});
    watch.Run(3 * TicksPerSecond + 10);
    watch.Finish();
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 2);
    CHECK(lines.Number(0, "conn.rtt_ms.max") > lines.Number(0, "conn.rtt_ms.p95") + 10.0);
}

// 단계 0(배포)에서도 단계의 CPU와 메모리, 연결의 값이 든다.
TEST(NetMetrics_WorksWithoutDetailedStats) {
    Watch watch;
    REQUIRE(watch.Open());
    watch.bed.Server().Stats().SetDetail(NetStatAlways);
    REQUIRE(watch.Start());
    watch.Run(70);
    watch.Finish();
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 2);
    CHECK(lines.Number(0, "cpu.network_s") > 0.0);
    // 단계의 이름에는 점이 들어 있다.
    const auto work = lines.Find(0, "cpu.stage").Find("receive.process").TryGetDouble();
    CHECK(work && work.Value() > 0.0);
    CHECK(lines.Number(0, "tick.network_ms.max") > 0.0);
    CHECK(lines.Number(0, "memory.net_bytes") > 0.0);
    CHECK(lines.Number(0, "memory.process_bytes") > 0.0);
    CHECK(lines.Has(0, "cpu.process_s"));
    CHECK(lines.Has(0, "conn.sent_bps.p50") && lines.Has(0, "conn.rate_bps.p50"));
}

// tick의 값은 히스토그램이 아니라 실제로 있던 값이다. 넘친 것은 최댓값에만 든다.
TEST(NetMetrics_TickTimesAreExact) {
    Watch watch;
    REQUIRE(watch.Open());
    REQUIRE(watch.Start());
    uint64 count = 0;
    while (watch.bed.NowNs() != 0 && count < 50) {
        ++count;
        watch.Step(count * MsNs);
    }

    watch.Finish();
    {
        const Lines lines(watch.path.View());
        REQUIRE(lines.Count() == 1);
        CHECK(lines.Number(0, "tick.duration_ms.p50") == 25.0);
        CHECK(lines.Number(0, "tick.duration_ms.p99") == 50.0);
        CHECK(lines.Number(0, "tick.duration_ms.max") == 50.0);
        CHECK(!lines.Has(0, "tick.unsampled"));
    }

    Watch crowded;
    REQUIRE(crowded.Open());
    REQUIRE(crowded.Start());
    for (uint32 index = 0; index < 1'000; ++index) {
        crowded.Note(index == 999 ? 700 * MsNs : 2 * MsNs);
    }

    crowded.Finish();
    const Lines lines(crowded.path.View());
    REQUIRE(lines.Count() == 1);
    CHECK(lines.Number(0, "tick.count") == 1'000.0);
    CHECK(lines.Number(0, "tick.unsampled") >= 1'000.0 - 2.0 * TicksPerSecond);
    CHECK(lines.Number(0, "tick.duration_ms.p99") == 2.0);
    CHECK(lines.Number(0, "tick.duration_ms.max") == 700.0);
}

// 켜면 파일의 줄에 tick마다의 값이 차례대로 들고, 줄의 나머지는 같다. 묶음은 10초까지다.
TEST(NetMetrics_SamplesKeepEveryTickInOrder) {
    for (const bool keepsSamples : {false, true}) {
        Watch watch;
        REQUIRE(watch.Open());
        NetMetricsDesc desc;
        desc.settings.keepsSamples = keepsSamples;
        REQUIRE(watch.Start(NetMetricsMaxIntervalMs, desc));
        for (uint32 index = 0; index < 11 * TicksPerSecond; ++index) {
            watch.Step((index % 7 + 1) * MsNs);
        }

        watch.Finish();
        const Lines lines(watch.path.View());
        CHECK(lines.broken == 0);
        REQUIRE(lines.Count() == (keepsSamples ? 2u : 1u));
        CHECK(lines.Has(0, "samples") == keepsSamples);
        uint32 tick = 0;
        for (usize line = 0; keepsSamples && line < lines.Count(); ++line) {
            const JsonValue durations = lines.Find(line, "samples.tick_ms");
            const JsonValue network = lines.Find(line, "samples.network_ms");
            REQUIRE((durations.IsValid() && network.IsValid()));
            CHECK(static_cast<double>(durations.Size()) == lines.Number(line, "tick.count"));
            CHECK(network.Size() == durations.Size());
            for (usize index = 0; index < durations.Size(); ++index, ++tick) {
                auto value = durations.At(index).TryGetDouble();
                CHECK((value && value.Value() == tick % 7 + 1));
            }
        }

        CHECK(tick == (keepsSamples ? 11 * TicksPerSecond : 0));
    }
}

// 실제로 연 포트를 적고, 이름의 앞을 정하지 않으면 기계 이름과 그 포트로 statsd에 보낸다.
TEST(NetMetrics_NamesTheRealPort) {
    ScratchTree scratch;
    REQUIRE(scratch.Make());
    StringBuilder<> path(NetAllocator());
    REQUIRE(path.TryAppendFormat("{}/metrics.jsonl", StringView(scratch.root, scratch.length)));
    NetSocketDesc socket;
    socket.bindAddress = NetAddress::Ipv4Loopback(0);
    auto receiver = NetSocket::TryOpen(socket);
    REQUIRE(receiver);
    Quiet quiet;
    NetEndpoint endpoint;
    NetEndpointDesc desc;
    desc.socket = socket;
    REQUIRE(endpoint.TryInitialize(Move(desc), quiet));
    const uint32 port = endpoint.LocalAddress().Port();
    REQUIRE(port != 0);

    StringBuilder<> statsd(NetAllocator());
    REQUIRE(statsd.TryAppendFormat("127.0.0.1:{}", receiver.Value().LocalAddress().Port()));
    NetMetrics metrics;
    REQUIRE(metrics.TryStart(endpoint, {.settings = {.intervalMs = 1'000,
                                                     .filePath = path.View(),
                                                     .statsd = statsd.View(),
                                                     .stopTimeoutMs = PatientMs}}));
    metrics.Finish({});

    const Lines lines(path.View());
    REQUIRE(lines.Count() == 1);
    CHECK(lines.Number(0, "server.port") == static_cast<double>(port));

    StringBuilder<> machine(NetAllocator());
    REQUIRE(AppendNetMachineName(machine));
    StringBuilder<> expected(NetAllocator());
    REQUIRE(expected.TryAppend("rocks."));
    // 기계 이름의 '.'은 statsd에서 층을 가르므로 바뀐다.
    REQUIRE(AppendStatsdName(expected, machine.View(), true));
    REQUIRE(expected.TryAppendFormat(".{}.", port));
    uint8 bytes[2'048];
    NetReceiveSlot slot;
    slot.buffer = Span<uint8>(bytes);
    NetStatBlock stats;
    for (uint32 attempt = 0; attempt < 100 && slot.byteCount == 0; ++attempt) {
        REQUIRE(receiver.Value().TryWaitReadable(1'000));
        REQUIRE(receiver.Value().TryReceive(Span<NetReceiveSlot>(&slot, 1), stats));
    }

    const StringView text(reinterpret_cast<const char*>(bytes), slot.byteCount);
    CHECK(text.StartsWith(expected.View()));
}

// 단계의 CPU는 혼자 한 시간과 나눠 한 일을 더한 것이고, 프로세스의 CPU는 구간마다의 것이다.
TEST(NetMetrics_CpuCountsTheSharedWork) {
    Watch watch;
    REQUIRE(watch.Open());
    uint64 beforeNs = 0;
    REQUIRE(platform::TryProcessCpuTime(beforeNs));
    REQUIRE(watch.Start());
    NetStageTimes times;
    constexpr auto Judge = static_cast<usize>(NetStage::SendJudge);
    // 10 ms 가운데 4 ms 동안 여럿이 12 ms의 일을 했다.
    times.elapsedNs[Judge] = 10 * MsNs;
    times.jobElapsedNs[Judge] = 4 * MsNs;
    times.workNs[Judge] = 12 * MsNs;
    // 구간마다 이만큼은 실제로 쓴다. 앞 구간의 것을 다시 세면 합이 전체를 크게 넘는다.
    constexpr uint64 BurnNs = 60 * MsNs;
    for (uint32 index = 0; index < 5 * TicksPerSecond; ++index) {
        if (index % TicksPerSecond == TicksPerSecond / 2) {
            uint64 startNs = 0;
            uint64 nowNs = 0;
            REQUIRE(platform::TryProcessCpuTime(startNs));
            do {
                REQUIRE(platform::TryProcessCpuTime(nowNs));
            } while (nowNs - startNs < BurnNs);
        }

        watch.bed.Step();
        watch.metrics.NoteTick(times, 0);
        watch.metrics.Update({.world = "Arena"});
    }

    watch.Finish();
    uint64 afterNs = 0;
    REQUIRE(platform::TryProcessCpuTime(afterNs));
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() >= 5);
    const double ticks = lines.Number(0, "tick.count");
    const auto judged = lines.Find(0, "cpu.stage").Find("send.judge").TryGetDouble();
    CHECK(judged && fabs(judged.Value() - ticks * 0.018) < 1e-3);
    CHECK(fabs(lines.Number(0, "cpu.network_s") - ticks * 0.018) < 1e-3);
    CHECK(lines.Number(0, "tick.network_ms.p50") == 10.0);
    // 묶음마다 소수 넷째 자리에서 반올림한다.
    const double most = static_cast<double>(afterNs - beforeNs) * 1e-9;
    const double sum = lines.Sum("cpu.process_s");
    CHECK(sum <= most + 1e-4 * static_cast<double>(lines.Count()));
    CHECK(sum >= 5.0 * static_cast<double>(BurnNs) * 1e-9 - 1e-3);
}

// 도는 중에 간격을 늘려도 모든 tick이 분위 값에 든다.
TEST(NetMetrics_LongerIntervalsKeepEveryTick) {
    Watch watch;
    REQUIRE(watch.Open());
    REQUIRE(watch.Start(1'000));
    watch.Run(30);
    watch.metrics.SetInterval(10'000);
    for (uint32 index = 0; index < 5 * TicksPerSecond; ++index) {
        watch.Step(MsNs);
    }

    watch.Finish();
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 1);
    CHECK(lines.Number(0, "tick.count") == 30.0 + 5.0 * TicksPerSecond);
    CHECK(!lines.Has(0, "tick.unsampled"));
}

// 월드가 없는 동안은 빈 이름이고, 끝낼 때의 것에는 마지막으로 있던 월드가 든다.
TEST(NetMetrics_FinalBatchNamesTheLastWorld) {
    Watch watch;
    REQUIRE(watch.Open());
    REQUIRE(watch.Start());
    watch.Run(70);
    for (uint32 index = 0; index < 70; ++index) {
        watch.bed.Step();
        watch.metrics.Update({});
    }

    watch.metrics.Finish({});
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 3);
    CHECK(lines.Find(0, "server.world").GetString() == StringView("Arena"));
    CHECK(lines.Find(1, "server.world").GetString().IsEmpty());
    CHECK(lines.Find(2, "server.world").GetString() == StringView("Arena"));
}

// 보낼 곳을 잘못 적어도 파일에는 쓴다.
TEST(NetMetrics_KeepsTheFileWhenStatsdIsWrong) {
    Watch watch;
    REQUIRE(watch.Open());
    StringBuilder<> longPrefix(NetAllocator());
    for (usize index = 0; index <= NetMetricsMaxPrefixBytes; ++index) {
        REQUIRE(longPrefix.TryAppend("a"));
    }

    const NetMetricsSettings wrong[] = {{.statsd = "localhost:8125"},
                                        {.statsd = "127.0.0.1"},
                                        {.statsd = "127.0.0.1:0"},
                                        {.statsd = "127.0.0.1:8125", .prefix = longPrefix.View()}};
    usize count = 0;
    for (const NetMetricsSettings& settings : wrong) {
        REQUIRE(watch.Start(1'000, {.settings = settings}));
        watch.Finish();
        ++count;
        CHECK(Lines(watch.path.View()).Count() == count);
    }
}

// 게임 스레드의 할당이 어디에서 실패해도 그 값만 빠지고, 메모리가 돌아오면 온전한 줄이 나온다.
TEST(NetMetrics_SurvivesAllocationFailure) {
    uint32 failures = 0;
    for (uint64 attempt = 1; attempt < 200; ++attempt) {
        rocks::test::NFailAllocator allocator(NetAllocator());
        Watch watch;
        REQUIRE(watch.Open(2, 2));
        // 끝점은 자기 allocator로 돌고, 지표만 실패한다. 쓰는 스레드는 할당하지 않는다.
        const auto run = [&]() noexcept {
            for (uint32 index = 0; index < 3 * TicksPerSecond; ++index) {
                watch.bed.Step();
                const ScopedNetAllocatorOverride scope(allocator);
                watch.Note(MsNs);
                watch.metrics.Update({.world = "Arena", .players = 2});
            }
        };
        bool isStarted = false;
        {
            const ScopedNetAllocatorOverride scope(allocator);
            allocator.FailFromAttempt(attempt);
            isStarted = static_cast<bool>(watch.Start());
        }

        run();
        const uint64 failed = allocator.Attempts();
        allocator.DisableFailure();
        run();
        watch.Finish();
        if (isStarted) {
            const Lines lines(watch.path.View());
            CHECK(lines.broken == 0);
            REQUIRE(lines.Count() >= 2);
            const usize last = lines.Count() - 2; // 마지막 것은 짧다
            CHECK(lines.Number(last, "tick.count") >= 60.0 && !lines.Has(last, "tick.unsampled"));
            CHECK(lines.Has(last, "conn.sent_bps.p50") && lines.Has(last, "conn.rtt_ms.p50"));
            CHECK(lines.Number(last, "traffic.sent_datagrams") < 1e6);
        }

        failures += failed >= attempt ? 1 : 0;
        if (failed < attempt) {
            CHECK(isStarted && failures > 10);
            return;
        }
    }

    CHECK(false); // 끝까지 실패했다
}

// 끝낸 뒤 다시 켜면 처음부터다.
TEST(NetMetrics_StartsAgainAfterFinish) {
    Watch watch;
    REQUIRE(watch.Open());
    watch.metrics.Finish({}); // 켜지 않았으면 아무 일도 없다
    REQUIRE(watch.Start());
    watch.Run(70);
    watch.Finish();
    CHECK(!watch.metrics.IsStarted());
    watch.Run(30);
    const uint64 before = watch.Total(StatSocketSentDatagrams);
    REQUIRE(watch.Start());
    watch.Run(40);
    watch.Finish();
    const Lines lines(watch.path.View());
    REQUIRE(lines.Count() == 3);
    CHECK(lines.Number(2, "seq") == 0.0 && lines.Has(2, "final"));
    CHECK(lines.Number(2, "tick.count") == 40.0);
    CHECK(lines.Number(2, "traffic.sent_datagrams") ==
          static_cast<double>(watch.Total(StatSocketSentDatagrams) - before));
}

// 디스크가 막히면 게임 스레드는 기다리지 않고 버린다. 버린 구간의 값은 다음 묶음에 섞이지 않는다.
TEST(NetMetrics_DropsWhenTheWriterIsBehind) {
    GateFiles files;
    Watch watch;
    REQUIRE(watch.Open());
    files.Shut();
    REQUIRE(watch.Start(1'000, {.files = &files}));
    // 자리가 다 차고 나서 셋을 버릴 때까지다. 간격은 1초이고, 한 tick씩 밀릴 수 있다.
    constexpr uint32 MostTicks = (NetMetricsWriter::MaxBatches + 4) * (TicksPerSecond + 1);
    for (uint32 tick = 0; tick < MostTicks && watch.metrics.DroppedBatches() < 3; ++tick) {
        watch.Step();
    }

    REQUIRE(watch.metrics.DroppedBatches() == 3);

    files.Release();
    // 밀린 것을 모두 쓰면 다시 빌려준다.
    files.WaitForOpens(static_cast<uint32>(NetMetricsWriter::MaxBatches));
    const uint64 dropped = watch.metrics.DroppedBatches();
    watch.Run(3 * TicksPerSecond);
    watch.Finish();
    const uint64 droppedAfter = watch.metrics.DroppedBatches();
    CHECK(droppedAfter >= dropped && droppedAfter <= dropped + 1);

    const Lines lines(watch.path.View());
    CHECK(lines.broken == 0);
    REQUIRE(lines.Count() > NetMetricsWriter::MaxBatches);
    constexpr usize Last = NetMetricsWriter::MaxBatches - 1;
    CHECK(lines.Number(Last, "seq") == static_cast<double>(Last));
    CHECK(lines.Number(Last + 1, "seq") == static_cast<double>(Last + 1 + droppedAfter));
    CHECK(lines.Number(Last + 1, "tick.count") <= 62.0);
    CHECK(lines.Number(Last + 1, "seconds") < 1.1);
}

// 정상 상태에서는 묶음을 만드는 tick에도 할당하지 않는다.
TEST(NetMetrics_SteadyTicksDoNotAllocate) {
    for (const bool keepsSamples : {false, true}) {
        GateFiles files;
        Watch watch;
        REQUIRE(watch.Open(2, 2));
        NetMetricsDesc desc;
        desc.settings.keepsSamples = keepsSamples;
        desc.files = &files;
        REQUIRE(watch.Start(1'000, desc));
        // 쓰는 스레드를 세워 묶음의 자리를 넉넉히 만든다.
        files.Shut();
        for (uint32 index = 0; index < 6 * TicksPerSecond; ++index) {
            watch.Step(MsNs);
        }

        files.Release();
        while (watch.metrics.BatchCount() < 10) {
            watch.Step(MsNs);
            // 쓰는 스레드는 언제나 한 묶음 안에서 따라온다.
            files.WaitForClosed(static_cast<uint32>(watch.metrics.BatchCount()));
        }

        // 쓰는 스레드가 60초의 요약을 처음 채우고 내보내는 동안에도 그렇다.
        uint64 made = 0;
        for (uint32 index = 0; index < 65 * TicksPerSecond; ++index) {
            watch.bed.Step();
            const uint64 before = NetAllocationStats().totalAllocations;
            watch.Note(MsNs);
            watch.metrics.Update({.world = "Arena", .players = 2});
            files.WaitForClosed(static_cast<uint32>(watch.metrics.BatchCount()));
            made += NetAllocationStats().totalAllocations - before;
        }

        watch.Finish();
        CHECK(made == 0);
    }
}

} // namespace net_metrics_tests_file
} // namespace rocks::net::test
