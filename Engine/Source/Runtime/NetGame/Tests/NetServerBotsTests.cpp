#include "../Private/NetServerBots.h"
#include "NetGameTestSupport.h"

#include <Base/Compiler.h>
#include <Core/FileRead.h>
#include <NetBase/NetTime.h>
#include <NetDiagnostics/Tests/NetMetricsTestSupport.h>
#include <NetReplication/NetLevelRoster.h>
#include <NetTransport/NetProtocol.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>

// 전용 서버가 자기 프로세스에서 돌리는 봇이다(net.bots.count, Docs/Design/GameNetworking 7.58절).
// 봇은 OS 소켓과 자기 스레드를 쓰므로 실제 시간이 흐른다. 시한은 시험이 멈추지 않게 할 뿐이다.
#if ROCKS_WITH_NET_BOTS
namespace rocks::net::test::net_server_bots_tests_file {

using namespace net_game;
using metrics::PatientMs;
using rocks::test::config::ScratchTree;

namespace {

struct Server {
    explicit Server(StringView bots) noexcept : table(NetMode::DedicatedServer) {
        settings.Set("net.bots.count", bots);
        settings.Set("net.metrics.interval_ms", "0");
        table.config.settings = &settings.fixture.Context();
        table.state.host.memoryNetwork = nullptr;
        table.state.host.bindAddress = NetAddress::Ipv4Loopback(0);
        table.state.host.port = 0;
    }

    template <class Done>
    bool RunUntil(Done&& done) noexcept {
        const uint64 begin = platform::MonotonicNanoseconds();
        while (!done()) {
            if (platform::MonotonicNanoseconds() - begin > NetMsToNs(PatientMs)) {
                return false;
            }

            CHECK(table.engine->RunFrame().IsOk());
            platform::SleepFor(1);
        }

        return true;
    }

    uint32 CountPlaying() noexcept {
        uint32 playing = 0;
        table.Host().ServerSession()->ForEachPlayer([&](NetSessionPlayer& player) noexcept {
            playing += player.State() == NetPlayerState::Playing ? 1 : 0;
        });
        return playing;
    }

    SettingsTable settings;
    Table table;
};

} // namespace

// 봇은 사람과 같은 길로 들어와 시작하고, 월드가 바뀌면 따라온다.
TEST(NetServerBots_JoinAndFollowTheWorld) {
    Server server("3");
    Table& table = server.table;
    REQUIRE(table.Start());
    REQUIRE(server.RunUntil([&]() noexcept { return server.CountPlaying() == 3; }));
    CHECK(table.state.logins == 3 && table.ControllerCount() == 3);

    REQUIRE(table.Open("Harbor"));
    REQUIRE(server.RunUntil(
        [&]() noexcept { return table.state.starts == 6 && server.CountPlaying() == 3; }));
    CHECK(table.Current()->Name() == StringView("Harbor"));
    CHECK(table.Host().ServerFailure() == ErrorCode::None);
    table.Stop();
}

// 지표가 접속자 가운데 봇이 몇인지 알린다.
TEST(NetServerBots_AreCountedInTheMetrics) {
    Server server("2");
    Table& table = server.table;
    ScratchTree scratch;
    REQUIRE(scratch.Make());
    StringBuilder<> path(NetAllocator());
    REQUIRE(path.TryAppendFormat("{}/metrics.jsonl", StringView(scratch.root, scratch.length)));
    server.settings.Set("net.metrics.file", path.View());
    server.settings.Set("net.metrics.interval_ms", "1000");
    REQUIRE(table.Start());
    REQUIRE(server.RunUntil([&]() noexcept {
        const metrics::Lines lines(path.View());
        return lines.Count() != 0 && lines.Number(lines.Count() - 1, "server.bots") == 2.0;
    }));
    const metrics::Lines lines(path.View());
    CHECK(lines.Number(lines.Count() - 1, "players") == 2.0);
    table.Stop();
}

// 정원을 넘긴 봇은 거절된다. 서버는 그대로 돈다.
TEST(NetServerBots_RespectThePlayerLimit) {
    Server server("4");
    Table& table = server.table;
    server.settings.Set("net.session.max_players", "2");
    REQUIRE(table.Start());
    NetSessionServer& session = *table.Host().ServerSession();
    REQUIRE(server.RunUntil([&]() noexcept {
        return server.CountPlaying() == 2 &&
               session.Endpoint().Stats().Host().Total(
                   NetSessionRejectedStat(NetCloseReason::ServerFull)) >= 2;
    }));
    CHECK(table.state.logins == 2);
    table.Stop();
}

// 명단 하나를 봇과 파일이 함께 받는다. 봇은 명단이 있어야 시작한다.
TEST(NetServerBots_ShareTheLevelsWithTheFile) {
    Server server("2");
    Table& table = server.table;
    ScratchTree scratch;
    REQUIRE(scratch.Make());
    StringBuilder<> path(NetAllocator());
    REQUIRE(path.TryAppendFormat("{}/levels.json", StringView(scratch.root, scratch.length)));
    server.settings.Set("net.levels.file", path.View());
    REQUIRE(table.Start());
    REQUIRE(server.RunUntil([&]() noexcept { return server.CountPlaying() == 2; }));
    table.Stop(); // 쓰던 것을 마친다

    Array<uint8> bytes(NetAllocator());
    bool existed = false;
    REQUIRE(
        ReadWholeFile(platform::PhysicalFileSystem(), path.View(), usize{1} << 20, bytes, existed));
    NetLevelRoster roster;
    REQUIRE((existed &&
             ReadNetLevelRoster(
                 StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), roster)));
    CHECK(roster.isComplete && roster.sequence != 0);
}

// 접속하는 도중에 서버를 끝내도 멈추지 않는다.
TEST(NetServerBots_EndWithTheServer) {
    for (uint32 frames = 0; frames < 40; frames += 8) {
        Server server("20");
        REQUIRE(server.table.Start());
        for (uint32 frame = 0; frame < frames; ++frame) {
            CHECK(server.table.engine->RunFrame().IsOk());
            platform::SleepFor(1);
        }

        server.table.Stop();
    }
}

// 모든 주소에서 듣는 소켓에는 그 종류의 loopback으로 붙는다.
TEST(NetServerBots_JoinAnAddressThatAnswers) {
    const auto joins = [](const NetAddress& local) noexcept {
        return NetServerBots::JoinAddressOf(local);
    };
    const auto parse = [](StringView text) noexcept { return NetAddress::TryParse(text).Value(); };
    const NetAddress v4 = NetAddress::Ipv4Loopback(7777);
    const NetAddress v6 = NetAddress::Ipv6Loopback(7777);
    CHECK((joins(v4) == v4 && joins(v6) == v6));
    CHECK(joins(parse("0.0.0.0:7777")) == v4);
    CHECK(joins(parse("[::]:7777")) == v6);
}

// 맵을 여는 동안 게임 스레드가 접속의 시한(5초)보다 오래 멈춰도 봇은 그 뒤에 들어온다.
TEST(NetServerBots_WaitForAServerThatIsBusy) {
    Server server("0");
    REQUIRE(server.table.Start());
    NetSessionServer& session = *server.table.Host().ServerSession();
    NetServerBots bots;
    bots.OpenWorld(session, {.count = 2});
    REQUIRE(bots.WantsLevels());
    const uint64 begin = platform::MonotonicNanoseconds();
    while (bots.Status().retries < 2) {
        REQUIRE(platform::MonotonicNanoseconds() - begin < NetMsToNs(PatientMs));
        platform::SleepFor(1);
        bots.Update(platform::MonotonicNanoseconds());
    }

    CHECK(bots.Status().failed == 0 && session.SeatCount() == 0);
    CHECK(server.RunUntil([&]() noexcept { return session.SeatCount() == 2; }));
    bots.Stop();
    server.table.Stop();
}

// 봇을 시작하지 못해도 서버는 그대로이고 다시 해 보지 않는다.
TEST(NetServerBots_StartOnlyOnce) {
    Server server("0");
    REQUIRE(server.table.Start());
    NetSessionServer& session = *server.table.Host().ServerSession();
    NetServerBots bots;
    bots.OpenWorld(session, {.count = 1, .buildId = "a\nb"});
    CHECK(!bots.WantsLevels());
    bots.OpenWorld(session, {.count = 1});
    CHECK(!bots.WantsLevels() && bots.PlayingCount() == 0);
    bots.Stop();
    server.table.Stop();
}

// 봇이 없으라고 했거나 OS 소켓이 아니면 들어오지 않는다.
TEST(NetServerBots_StayAwayWhenTheyCannotJoin) {
    {
        Server server("0");
        REQUIRE(server.table.Start());
        for (uint32 frame = 0; frame < 30; ++frame) {
            CHECK(server.table.engine->RunFrame().IsOk());
            platform::SleepFor(1);
        }

        CHECK(server.table.state.logins == 0);
        server.table.Stop();
    }

    {
        Server server("2");
        server.table.state.host.memoryNetwork = &server.table.network;
        server.table.state.host.port = GamePort;
        REQUIRE(server.table.Start());
        server.table.Run(Second);
        CHECK(server.table.state.logins == 0);
        server.table.Stop();
    }
}

} // namespace rocks::net::test::net_server_bots_tests_file
#endif
