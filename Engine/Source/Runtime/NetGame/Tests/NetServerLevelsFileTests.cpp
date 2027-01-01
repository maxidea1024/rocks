#include "NetGameTestSupport.h"
#include "NetWorldLevelTestSupport.h"

#include <Base/InitializerList.h>
#include <NetBase/NetTime.h>
#include <Core/FileRead.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <NetDiagnostics/Tests/NetMetricsTestSupport.h>
#include <NetReplication/NetLevelRoster.h>
#include <Platform/Clock.h>
#include <Platform/Path.h>
#include <Platform/Thread.h>
#include <TestSupport/NFailAllocator.h>

// 전용 서버가 내보낸 레벨의 명단을 파일에 둔다(net.levels.file, Docs/Design/GameNetworking 7.58절).
namespace rocks::net::test::net_server_levels_file_tests_file {

using namespace net_game;
using metrics::PatientMs;
using rocks::test::config::ScratchTree;

namespace {

struct Server {
    explicit Server(NetMode mode = NetMode::DedicatedServer) noexcept : table(mode) {
        REQUIRE(scratch.Make());
        (void)path.TryAppendFormat("{}/levels.json", StringView(scratch.root, scratch.length));
        settings.Set("net.levels.file", path.View());
        // 명단은 지표의 간격과 무관하다.
        settings.Set("net.metrics.interval_ms", "0");
        table.config.settings = &settings.fixture.Context();
    }

    // 파일이 없으면 거짓이다.
    bool Read(NetLevelRoster& roster) noexcept {
        Array<uint8> bytes(NetAllocator());
        bool existed = false;
        if (!ReadWholeFile(platform::PhysicalFileSystem(), path.View(), usize{1} << 20, bytes,
                           existed) ||
            !existed) {
            return false;
        }

        // 언제 읽어도 온전한 문서다.
        CHECK(ReadNetLevelRoster(
            StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()), roster));
        return true;
    }

    // 다른 스레드가 sequence번째나 그 뒤의 것을 쓸 때까지 기다린다.
    void WaitFor(uint32 sequence, NetLevelRoster& roster) noexcept {
        const uint64 begin = platform::MonotonicNanoseconds();
        while (!Read(roster) || roster.sequence < sequence) {
            REQUIRE(platform::MonotonicNanoseconds() - begin < NetMsToNs(PatientMs));
            platform::SleepFor(1);
        }
    }

    ScratchTree scratch;
    StringBuilder<> path{NetAllocator()};
    SettingsTable settings;
    Table table;
};

} // namespace

// 읽는 쪽이 "레벨이 없다"와 "아직 모른다"를 가린다.
TEST(NetServerLevelsFile_EveryWorldWritesOne) {
    Server server;
    Table& table = server.table;
    REQUIRE(table.Start());
    table.Run(1);
    NetLevelRoster roster;
    server.WaitFor(1, roster);
    const NetSessionServer& session = *table.Host().ServerSession();
    CHECK(roster.run == session.Instance() && roster.run != 0);
    CHECK(roster.worldNumber == session.WorldNumber() && roster.sequence == 1);
    CHECK(roster.isComplete && roster.levels.IsEmpty() && roster.waitingLevels == 0);

    const uint32 before = session.WorldNumber();
    REQUIRE(table.Open("Next"));
    table.Run(Second);
    server.WaitFor(2, roster);
    CHECK(roster.worldNumber == session.WorldNumber() && roster.worldNumber != before);
    CHECK(roster.isComplete && roster.levels.IsEmpty());
    // 바뀌지 않으면 다시 쓰지 않는다.
    table.Run(3 * Second);
    table.Stop();
    REQUIRE(server.Read(roster));
    CHECK(roster.sequence == 2);
}

TEST(NetServerLevelsFile_FollowsTheLevels) {
    Server server;
    Table& table = server.table;
    REQUIRE(table.Start());
    table.Run(Second);
    SavedLevel saved(table.allocator, table.engine->Types(), nullptr, nullptr);
    World& world = *table.Current();
    const ObjectHandle level = saved.Open(world, table.engine->Types());
    REQUIRE(!level.IsNull());
    table.Run(1);
    NetLevelRoster roster;
    server.WaitFor(2, roster);
    REQUIRE(roster.levels.Size() == 1);
    Array<NetLevelRosterItem> published(NetAllocator());
    REQUIRE(table.Host().ServerReplication()->Levels().TryListPublished(published));
    REQUIRE(published.Size() == 1);
    CHECK(roster.levels[0].key == world.GetLevelNetKey(level));
    CHECK(roster.levels[0].rosterHash == published[0].rosterHash);
    CHECK(roster.levels[0].memberCount == published[0].memberCount);
    CHECK(roster.levels[0].name.View() == StringView("Placed") && roster.isComplete);

    // 줄지어 바뀌어도 tick마다 쓰지 않는다. 마지막 것은 늦더라도 쓴다.
    REQUIRE(world.DestroyLevel(level));
    table.Run(Second);
    server.WaitFor(3, roster);
    CHECK(roster.levels.IsEmpty());
    ObjectHandle last;
    for (uint32 round = 0; round < 5; ++round) {
        last = saved.Open(world, table.engine->Types());
        REQUIRE(!last.IsNull());
        table.Run(1);
        if (round < 4) {
            REQUIRE(world.DestroyLevel(last));
            table.Run(1);
        }
    }

    table.Run(Second);
    table.Stop();
    REQUIRE(server.Read(roster));
    CHECK(roster.sequence == 5 && roster.levels.Size() == 1);
}

// 명단을 복사할 메모리가 없었으면 다음 tick에 다시 한다.
TEST(NetServerLevelsFile_SurvivesAllocationFailure) {
    bool failed = true;
    for (uint64 attempt = 1; failed; ++attempt) {
        REQUIRE(attempt < 400);
        rocks::test::NFailAllocator allocator(NetAllocator());
        const ScopedNetAllocatorOverride scope(allocator);
        Server server;
        Table& table = server.table;
        REQUIRE(table.Start());
        table.Run(Second);
        SavedLevel saved(table.allocator, table.engine->Types(), nullptr, nullptr);
        REQUIRE(!saved.Open(*table.Current(), table.engine->Types()).IsNull());
        allocator.FailOnAttempt(attempt);
        table.Run(1);
        failed = allocator.Attempts() >= attempt;
        allocator.DisableFailure();
        table.Run(Second);
        table.Stop();
        NetLevelRoster roster;
        REQUIRE(server.Read(roster));
        CHECK(roster.levels.Size() == 1 && roster.isComplete);
    }
}

// 지표와 같은 파일을 주면 명단을 쓰지 않는다. 지표의 줄을 지우지 않는다. 글이 달라도 같은 파일이다.
TEST(NetServerLevelsFile_NeedsItsOwnFile) {
    enum class Spelling : uint8 {
        Same,
        Dotted,
        Absolute,
        Upper,
    };
    for (const Spelling spelling :
         {Spelling::Same, Spelling::Dotted, Spelling::Absolute, Spelling::Upper}) {
        if (spelling == Spelling::Upper && Path::HostStyle() != PathStyle::Windows) {
            continue; // 다른 파일이다
        }

        Server server;
        Table& table = server.table;
        StringBuilder<> file(NetAllocator());
        if (spelling == Spelling::Dotted) {
            REQUIRE(file.TryAppendFormat("././/{}", server.path.View()));
        } else if (spelling == Spelling::Absolute) {
            char working[1'024];
            usize bytes = 0;
            REQUIRE(platform::GetStandardDirectory(platform::StandardDirectory::Working, working,
                                                   sizeof(working), bytes));
            REQUIRE(file.TryAppendFormat("{}/{}", StringView(working, bytes), server.path.View()));
        } else {
            String name(NetAllocator());
            REQUIRE(name.TryAssign(server.path.View()));
            if (spelling == Spelling::Upper) {
                name.ToUpperAscii();
            }

            REQUIRE(file.TryAppend(name.View()));
        }

        server.settings.Set("net.metrics.file", file.View());
        server.settings.Set("net.metrics.interval_ms", "1000");
        REQUIRE(table.Start());
        table.Run(3 * Second);
        table.Stop();
        const metrics::Lines lines(server.path.View());
        CHECK(lines.Count() >= 3 && lines.broken == 0);
        CHECK(lines.Has(0, "seq") && lines.Has(lines.Count() - 1, "final"));
    }
}

// 서로 다른 파일이면 둘 다 쓴다.
TEST(NetServerLevelsFile_LivesBesideTheMetrics) {
    Server server;
    Table& table = server.table;
    StringBuilder<> file(NetAllocator());
    REQUIRE(file.TryAppendFormat("{}l", server.path.View())); // levels.jsonl
    server.settings.Set("net.metrics.file", file.View());
    server.settings.Set("net.metrics.interval_ms", "1000");
    REQUIRE(table.Start());
    table.Run(3 * Second);
    table.Stop();
    NetLevelRoster roster;
    CHECK(server.Read(roster) && roster.isComplete);
    const metrics::Lines lines(file.View());
    CHECK(lines.Count() >= 3 && lines.broken == 0);
}

TEST(NetServerLevelsFile_ClientsWriteNone) {
    Server server(NetMode::Client);
    REQUIRE(server.table.Start());
    server.table.Run(Second);
    server.table.Stop();
    NetLevelRoster roster;
    CHECK(!server.Read(roster));
}

} // namespace rocks::net::test::net_server_levels_file_tests_file
