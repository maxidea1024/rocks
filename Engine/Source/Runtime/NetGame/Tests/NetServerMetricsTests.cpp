#include "NetGameTestSupport.h"

#include <Base/InitializerList.h>
#include <NetDiagnostics/Tests/NetMetricsTestSupport.h>
#include <NetDiagnostics/NetMetrics.h>
#include <NetTransport/NetTransportStats.h>
#include <TestSupport/NFailAllocator.h>
#include <math.h>

// 전용 서버가 스스로 내는 운영 지표다(Docs/Design/GameNetworking 7.56절).
namespace rocks::net::test {
namespace net_server_metrics_tests_file {
namespace {

using namespace net_game;
using metrics::Lines;
using rocks::test::config::ScratchTree;

struct Server {
    explicit Server(NetMode mode = NetMode::DedicatedServer) noexcept : table(mode) {
        REQUIRE(scratch.Make());
        (void)path.TryAppendFormat("{}/metrics.jsonl", StringView(scratch.root, scratch.length));
        settings.Set("net.metrics.file", path.View());
        settings.Set("net.metrics.interval_ms", "1000");
        table.config.settings = &settings.fixture.Context();
    }

    bool HasFile() noexcept {
        bool exists = false;
        return platform::PhysicalFileSystem().FileExists(path.View().Data(), path.ByteCount(),
                                                         exists) &&
               exists;
    }

    ScratchTree scratch;
    StringBuilder<> path{NetAllocator()};
    SettingsTable settings;
    Table table;
};

NetTickStats loopStats;

NetTickStats ReadLoop(void*) noexcept {
    loopStats.droppedTicks += 1;
    loopStats.overrunTicks += 2;
    loopStats.lastTickNs = 7'000'000;
    return loopStats;
}

} // namespace

TEST(NetServerMetrics_DescribesTheRunningServer) {
    Server server;
    Table& table = server.table;
    server.settings.Set("net.server.name", "eu-1");
    // 배포한 서버처럼 자세한 통계를 끈다.
    server.settings.Set("net.stats.detail", "0");
    table.state.host.buildId = "b7";
    REQUIRE(table.Start());
    loopStats = {};
    table.Host().SetTickStatsSource(&ReadLoop, nullptr);
    const uint64 instance = table.Host().ServerSession()->Instance();
    const uint32 mostPlayers = table.Host().ServerSession()->Limits().maxPlayers;
    CHECK(instance != 0);
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    table.Run(2 * Second);
    // 서버를 돌리는 동안 간격을 바꾼다.
    server.settings.Set("net.metrics.interval_ms", "3000");
    table.Run(3 * Second);
    CHECK(table.Host().ServerFailure() == ErrorCode::None);
    table.Stop();

    const Lines lines(server.path.View());
    CHECK(lines.broken == 0);
    REQUIRE(lines.Count() >= 4);
    const usize last = lines.Count() - 1;
    StringBuilder<> run(NetAllocator());
    REQUIRE(run.TryAppendFormat("{:016x}", instance));
    CHECK(lines.Find(0, "run").GetString() == run.View());
    CHECK(lines.Find(0, "server.name").GetString() == StringView("eu-1"));
    CHECK(lines.Find(0, "server.build").GetString() == StringView("b7"));
    CHECK(lines.Find(0, "server.world").GetString() == StringView("Arena"));
    CHECK(!lines.Find(0, "server.configuration").GetString().IsEmpty());
    // 메모리 망의 주소에는 포트가 없다. 실제 포트는 NetMetrics_NamesTheRealPort가 본다.
    CHECK(lines.Number(0, "server.port") == 0.0);
    CHECK(lines.Number(0, "server.tick_rate") == 60.0);
    CHECK(lines.Number(0, "server.max_players") == static_cast<double>(mostPlayers));
    CHECK(lines.Number(0, "server.workers") >= 1.0);
    CHECK(lines.Number(1, "players") == 1.0 && lines.Number(1, "connections") == 1.0);
    // PlayerController와 PlayerState, GameState가 복제된다.
    CHECK(lines.Number(1, "objects") >= 2.0);
    CHECK(lines.Number(0, "tick.duration_ms.p50") == 7.0);
    CHECK(lines.Number(1, "tick.overrun") == 2.0 * lines.Number(1, "tick.dropped"));
    CHECK(lines.Number(1, "tick.dropped") == lines.Number(1, "tick.count"));

    double accepted = 0.0;
    double finals = 0.0;
    for (usize index = 0; index <= last; ++index) {
        accepted += lines.Has(index, "join.accepted") ? lines.Number(index, "join.accepted") : 0.0;
        finals += lines.Has(index, "final") ? 1.0 : 0.0;
        CHECK(lines.Has(index, "join.accepted") == lines.Has(index, "join.sync_ms.p50"));
        CHECK(lines.Has(index, "join.accepted") == lines.Has(index, "join.handshake_ms.max"));
        CHECK(lines.Has(index, "join.accepted") == lines.Has(index, "join.sync_bytes.p95"));
    }

    CHECK(accepted == 1.0 && finals == 1.0);
    CHECK(lines.Has(last, "final"));
    CHECK(lines.Find(last, "server.world").GetString() == StringView("Arena"));
    CHECK(lines.Number(last, "connections") == 0.0);
    // 단계의 시간과 메모리, 연결의 값은 자세한 통계에 기대지 않는다.
    for (const StringView stage : {"receive.process", "send.prepare", "send.capture"}) {
        const auto seconds = lines.Find(0, "cpu.stage").Find(stage).TryGetDouble();
        CHECK(seconds && seconds.Value() > 0.0);
    }

    CHECK(lines.Number(1, "memory.net_bytes") > 0.0 && lines.Has(1, "conn.sent_bps.p50"));
    CHECK(lines.Has(1, "conn.rate_bps.p50") && lines.Has(1, "conn.starved.max"));
    // 접속을 모두 닫은 뒤의 것이다. 내보낸 까닭이 그 안에 있다.
    CHECK(lines.Number(last, "players") == 0.0);
    CHECK(lines.Find(last, "faults").Find("session.close.server_shutdown").IsValid());
}

// 접속에 든 시간과 양은 그 구간에 접속한 것만의 것이다.
TEST(NetServerMetrics_JoinsBelongToTheirInterval) {
    Server server;
    Table& table = server.table;
    REQUIRE(table.Start());
    PeerClient& first = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return first.started == 1; }));
    // 첫 접속이 유난히 오래 걸린 것으로 한다.
    table.Host().ServerSession()->Endpoint().Stats().Host().Record(StatHandshakeTimeMs, 5'000.0);
    table.Run(2 * Second);
    PeerClient& second = table.Join(1);
    REQUIRE(table.RunUntil([&]() noexcept { return second.started == 1; }));
    table.Run(2 * Second);
    table.Stop();

    const Lines lines(server.path.View());
    double most[2] = {};
    usize joined = 0;
    for (usize index = 0; index < lines.Count(); ++index) {
        if (lines.Has(index, "join.accepted")) {
            REQUIRE(joined < 2);
            CHECK(lines.Number(index, "join.accepted") == 1.0);
            most[joined++] = lines.Number(index, "join.handshake_ms.max");
        }
    }

    REQUIRE(joined == 2);
    CHECK(most[0] >= 5'000.0 && most[1] < 2'000.0);
}

// 소켓이 죽은 서버는 남은 것을 내보내고, 띄운 쪽이 까닭을 알 수 있다.
TEST(NetServerMetrics_LastBatchWhenTheSocketFails) {
    Server server;
    Table& table = server.table;
    REQUIRE(table.Start());
    table.Run(10);
    CHECK(table.Host().ServerFailure() == ErrorCode::None);
    REQUIRE(table.network.BreakSocket(table.Host().ServerSession()->Endpoint().LocalAddress()));
    table.Step();
    CHECK(table.Host().ServerFailure() != ErrorCode::None);
    CHECK(table.engine->IsExitRequested());
    const Lines lines(server.path.View());
    REQUIRE(lines.Count() == 1);
    CHECK(lines.Has(0, "final"));
    table.Stop();
    CHECK(Lines(server.path.View()).Count() == 1);
}

// 엔진이 스스로 끝난 뒤에도 GameInstance가 있어 띄운 쪽이 까닭을 읽는다. RunDedicatedServer가
// 이것으로 종료 코드를 정한다.
TEST(NetServerMetrics_FailureIsReadableAfterTheEngineRuns) {
    Server server;
    Table& table = server.table;
    REQUIRE(table.Start());
    table.Run(10);
    REQUIRE(table.network.BreakSocket(table.Host().ServerSession()->Endpoint().LocalAddress()));
    REQUIRE(table.engine->Run());
    CHECK(table.Host().ServerFailure() == ErrorCode::IoError);
    table.Stop();
}

// 도는 중에 켠다. 켜기 전에 끝난 tick은 첫 묶음에 들지 않는다.
TEST(NetServerMetrics_TurnOnWhileRunning) {
    Server server;
    Table& table = server.table;
    server.settings.Set("net.metrics.interval_ms", "0");
    REQUIRE(table.Start());
    table.Run(Second);
    CHECK(!server.HasFile());
    server.settings.Set("net.metrics.interval_ms", "1000");
    table.Run(2 * Second);
    table.Stop();
    const Lines lines(server.path.View());
    REQUIRE(lines.Count() >= 2);
    CHECK(lines.Number(0, "seq") == 0.0);
    CHECK(fabs(lines.Number(0, "tick.count") - lines.Number(0, "seconds") * 60.0) < 0.5);
}

// 지표를 켤 메모리가 없어도 서버는 돈다.
TEST(NetServerMetrics_ServerRunsWithoutThem) {
    enum class Outcome {
        NoMetrics,
        HasMetrics
    };
    bool isStarted = false;
    uint64 attempts = 0;
    // attempt번째 할당 하나가 실패하는 서버다. 지표를 켰으면 서버가 뜨지 못해도 마지막 줄을 쓴다.
    const auto run = [&](uint64 attempt) noexcept {
        rocks::test::NFailAllocator allocator(NetAllocator());
        const ScopedNetAllocatorOverride scope(allocator);
        Server server;
        if (attempt != 0) {
            allocator.FailOnAttempt(attempt); // 여기서부터 다시 센다
        }

        const uint64 before = allocator.Attempts();
        isStarted = static_cast<bool>(server.table.Start());
        attempts = allocator.Attempts() - before;
        allocator.DisableFailure();
        if (isStarted) {
            PeerClient& peer = server.table.Join(0);
            CHECK(server.table.RunUntil([&]() noexcept { return peer.started == 1; }));
            server.table.Run(2 * Second);
        }

        server.table.Stop();
        return server.HasFile() ? Outcome::HasMetrics : Outcome::NoMetrics;
    };
    CHECK(run(0) == Outcome::HasMetrics);
    REQUIRE(isStarted);

    // 켠 뒤의 것이 실패하면 줄이 있고, 켜는 동안이나 그 앞의 것이면 없다. 그 경계를 찾는다.
    uint64 without = 1;
    uint64 with = attempts;
    REQUIRE((run(without) == Outcome::NoMetrics && run(with) == Outcome::HasMetrics));
    while (with - without > 1) {
        const uint64 middle = without + (with - without) / 2;
        (run(middle) == Outcome::HasMetrics ? with : without) = middle;
    }

    // 켜는 동안의 마지막 할당이다.
    CHECK(run(without) == Outcome::NoMetrics);
    CHECK(isStarted);
}

// 클라이언트는 지표를 내지 않는다.
TEST(NetServerMetrics_ClientsWriteNone) {
    Server server(NetMode::Client);
    Table& table = server.table;
    REQUIRE(table.Start());
    table.Run(2 * Second);
    CHECK(table.Host().ServerFailure() == ErrorCode::None);
    table.Stop();
    CHECK(!server.HasFile());
}

} // namespace net_server_metrics_tests_file
} // namespace rocks::net::test
