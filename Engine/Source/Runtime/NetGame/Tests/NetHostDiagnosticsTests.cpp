#include "NetHostTextTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <NetReplication/NetReplicationStats.h>
#include <Platform/File.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 복제를 들여다보는 콘솔 명령의 시험이다(Docs/Design/GameNetworking 6.42–6.44절): net.object,
// net.schemas, net.top, net.dump_state, net.rpcs. 7.31절의 net.why, net.scope, net.grid,
// net.filters도 여기서 본다. 글의 내용은 NetReplication의 NetServerWhy*Tests.cpp가 본다.
namespace rocks::net::test::net_host_diagnostics_tests_file {

using namespace net_game;
using world_fixture::ReplicatedActor;
using world_fixture::ReplicatedAimActor;
using world_fixture::ReplicatedPairActor;

namespace {

StringView AfterThreeLines(StringView text) noexcept {
    StringView line;
    for (uint32 at = 0; at < 3; ++at) {
        CHECK(text.Split("\n", line, text));
    }

    return text;
}

// 서버의 글 sent와 클라이언트의 글 received가 같은지다. 객체마다 정한 "처음에만 보내는 필드"는
// 서버만 알아서 서버만 값을 가린다(6.44절). 그런 줄의 수를 hidden에 둔다. 그 밖에는 한 글자도
// 달라서는 안 된다.
bool SameState(StringView sent, StringView received, uint32& hidden) noexcept {
    constexpr StringView Hidden = "(initial only)";
    hidden = 0;
    while (!sent.IsEmpty() || !received.IsEmpty()) {
        StringView one = sent;
        StringView other = received;
        sent = one.Split("\n", one, sent) ? sent : StringView();
        received = other.Split("\n", other, received) ? received : StringView();
        if (one == other) {
            continue;
        }

        if (!one.EndsWith(Hidden) ||
            !other.StartsWith(StringView(one.Data(), one.ByteCount() - Hidden.ByteCount()))) {
            printf("  \"%.*s\" is not \"%.*s\"\n", static_cast<int>(one.ByteCount()), one.Data(),
                   static_cast<int>(other.ByteCount()), other.Data());
            return false;
        }

        ++hidden;
    }

    return true;
}

// "wrote <경로>\n"의 파일을 읽는다.
void ReadWritten(StringView answer, StringBuilderBase& out) noexcept {
    REQUIRE((answer.StartsWith("wrote ") && answer.EndsWith("\n")));
    ReadWholeFile(answer.SliceBytes(6, answer.ByteCount() - 7), out);
}

struct Answer {
    StringView Object(NetHost& host, StringView target, uint32 connection = 0) noexcept {
        text.Clear();
        CHECK(host.DescribeObject(target, connection, text));
        return text.View();
    }

    StringView Traffic(NetHost& host, StringView view, uint32 connection = 0) noexcept {
        text.Clear();
        CHECK(host.DescribeTraffic(view, connection, text));
        return text.View();
    }

    StringView Why(NetHost& host, StringView target, uint32 connection = 0) noexcept {
        text.Clear();
        CHECK(host.DescribeWhy(target, connection, text));
        return text.View();
    }

    StringView Scope(NetHost& host, uint32 connection) noexcept {
        text.Clear();
        CHECK(host.DescribeScope(connection, text));
        return text.View();
    }

    StringView Grid(NetHost& host) noexcept {
        text.Clear();
        CHECK(host.DescribeGrid(text));
        return text.View();
    }

    StringView Filters(NetHost& host) noexcept {
        text.Clear();
        CHECK(host.DescribeFilters(text));
        return text.View();
    }

    StringView Dump(NetHost& host, uint32 connection = 0) noexcept {
        text.Clear();
        CHECK(host.DumpState(connection, text));
        return text.View();
    }

    StringBuilder<1024> text{NetAllocator()};
};

ObjectHandle SpawnPlain(Table& table, bool replicated) noexcept {
    auto made = table.Current()->SpawnActor<ReplicatedPairActor>({});
    CHECK(made);
    CHECK(made && table.Current()->With<Actor>(made.Value(), [&](Actor& value) noexcept {
        return value.SetReplicated(replicated);
    }));
    return made ? made.Value() : ObjectHandle{};
}

uint32 ConnectionIdAt(Table& table, uint32 index) noexcept {
    uint32 id = 0;
    table.WithNetPlayer(index, [&](NetPlayer& player) noexcept { id = player.ConnectionId(); });
    return id;
}

} // namespace

TEST(NetHostDiagnostics_WithoutAWorldTheySaySo) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    Answer answer;
    CHECK(Has(answer.Object(host, "Actor"), "no replicated world is open"));
    CHECK(Has(answer.Dump(host), "no replicated world is open"));
    CHECK(Has(answer.Traffic(host, "schemas"), "only a server"));
    CHECK(Has(answer.Why(host, "Actor"), "no replicated world is open"));
    CHECK(Has(answer.Scope(host, 1), "no replicated world is open"));
    CHECK(Has(answer.Grid(host), "no replicated world is open"));
    CHECK(Has(answer.Filters(host), "no replicated world is open"));
    answer.text.Clear();
    CHECK(host.DescribeSchemas(answer.text));
    CHECK(Has(answer.text.View(), "no replicated world is open"));
    answer.text.Clear();
    CHECK(host.DescribeRpcs({}, answer.text));
    CHECK(Has(answer.text.View(), "no replicated world is open"));
}

// 서버는 번호, 표시 이름, 클래스 이름으로 찾는다.
TEST(NetHostDiagnostics_ServerFindsObjects) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    const ObjectHandle actor = SpawnReplicated(table);
    const ObjectHandle plain = SpawnPlain(table, false);
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    REQUIRE(RunUntilSettled(table, LinkAt(table, 0)));
    const uint32 connection = ConnectionIdAt(table, 0);
    const NetObjectId id = host.ServerReplication()->Find(actor);
    REQUIRE(!id.IsNull());

    Answer answer;
    StringBuilder<64> expected(NetAllocator());
    CHECK(expected.TryAppendFormat("#{}.{} ReplicatedActor", id.Index(), id.Generation()));
    StringBuilder<64> known(NetAllocator());
    CHECK(known.TryAppendFormat("  conn {}: Present, ", connection));
    StringBuilder<32> targets[] = {
        StringBuilder<32>(NetAllocator()), StringBuilder<32>(NetAllocator()),
        StringBuilder<32>(NetAllocator()), StringBuilder<32>(NetAllocator())};
    CHECK(targets[0].TryAppendFormat("{}", id.Index()));
    CHECK(targets[1].TryAppendFormat("#{}", id.Index()));
    CHECK(targets[2].TryAppendFormat("#{}.{}", id.Index(), id.Generation()));
    CHECK(targets[3].TryAppend("replicatedactor"));
    for (const StringBuilder<32>& target : targets) {
        const StringView text = answer.Object(host, target.View());
        CHECK((text.StartsWith(expected.View()) && Has(text, known.View())));
        CHECK(Has(text, "(up to date)"));
        CHECK(!Has(text, "is gone"));
        // 코드의 이름(rocks::..., enabled_)이 아니라 도구 이름이다.
        CHECK((Has(text, " enabled = true") && !Has(text, "enabled_") && !Has(text, "::")));
    }

    CHECK(Has(answer.Object(host, targets[0].View(), connection), known.View()));
    CHECK(Has(answer.Object(host, targets[0].View(), 9999),
              "connection 9999 does not receive this world"));
    CHECK(Has(answer.Object(host, "123456"), "no object uses number 123456"));
    CHECK(Has(answer.Object(host, "No such \"thing\""),
              "no actor has the name or the class \"No such \\\"thing\\\"\""));
    StringBuilder<32> old(NetAllocator());
    CHECK(old.TryAppendFormat("#{}.{}", id.Index(), (id.Generation() + 1) % 256));
    CHECK(Has(answer.Object(host, old.View()), " is gone; the number is used again\n#"));

    // 복제하지 않는 것은 까닭을 말한다.
    CHECK(Has(answer.Object(host, "ReplicatedPairActor"), " is not replicated: Replicates is off"));
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(table.Current()->With<Actor>(
        actor, [](Actor& value) noexcept { return value.SetLabel("Main Door"); }));
    CHECK(Has(answer.Object(host, "main door"), "ReplicatedActor \"Main Door\" server"));
    // 수로만 된 이름은 묶는다. 묶지 않으면 객체 번호다.
    REQUIRE(table.Current()->With<Actor>(
        actor, [](Actor& value) noexcept { return value.SetLabel("123456"); }));
    CHECK(Has(answer.Object(host, "\"123456\""), "ReplicatedActor \"123456\" server"));
    CHECK(Has(answer.Object(host, "123456"), "no object uses number 123456"));
#endif

    // 여럿이면 목록이다.
    for (uint32 made = 0; made < 17; ++made) {
        (void)SpawnPlain(table, true);
    }

    table.Step();
    const StringView listed = answer.Object(host, "ReplicatedPairActor");
    CHECK((Has(listed, "- ReplicatedPairActor") && Has(listed, "\n2 more\n")));
    CHECK(!Has(listed, "part 0"));
    CHECK(!plain.IsNull());

    answer.text.Clear();
    CHECK(host.DescribeSchemas(answer.text));
    CHECK((Has(answer.text.View(), " ReplicatedActor: ") && Has(answer.text.View(), " classes, ")));
}

// 받는 까닭도 같은 방법으로 찾고, 접속자의 번호와 표시 이름으로 말한다.
TEST(NetHostDiagnostics_ServerTellsWhy) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    const ObjectHandle actor = SpawnReplicated(table);
    CHECK(!SpawnPlain(table, false).IsNull());
    for (uint32 at = 0; at < 2; ++at) {
        PeerClient& peer = table.Join(at);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    }

    REQUIRE((RunUntilSettled(table, LinkAt(table, 0)) && RunUntilSettled(table, LinkAt(table, 1))));
    const uint32 first = ConnectionIdAt(table, 0);
    const uint32 second = ConnectionIdAt(table, 1);
    Answer answer;
    StringBuilder<> each(NetAllocator());
    CHECK(each.TryAppendFormat("  conn {}: in scope: every connection receives it\n"
                               "  conn {}: in scope: every connection receives it\n",
                               first < second ? first : second, first < second ? second : first));
    CHECK(Has(answer.Why(host, "ReplicatedActor"), each.View()));
    StringBuilder<> title(NetAllocator());
    CHECK(title.TryAppendFormat(" -> connection {} (server pass ", second));
    const StringView one = answer.Why(host, "ReplicatedActor", second);
    CHECK((Has(one, title.View()) && Has(one, "  queue        nothing to send\n")));
    CHECK(!Has(one, " from ")); // 거리로 거르지 않으면 시점을 적지 않는다
    CHECK(Has(answer.Why(host, "ReplicatedActor", 9999),
              "connection 9999 does not receive this world"));
    CHECK(Has(answer.Why(host, "ReplicatedPairActor"), " is not replicated: Replicates is off"));
    CHECK(Has(answer.Why(host, "Nobody"), "no actor has the name or the class \"Nobody\""));
    StringBuilder<> scope(NetAllocator());
    CHECK(scope.TryAppendFormat("connection {} (server pass ", first));
    CHECK(answer.Scope(host, first).StartsWith(scope.View()));
    CHECK(Has(answer.text.View(), " ReplicatedActor: 1 always\n"));
    CHECK(Has(answer.Scope(host, 9999), "connection 9999 does not receive this world"));
    CHECK(Has(answer.Scope(host, 0), "connection 0 does not receive this world"));
    StringBuilder<> looks(NetAllocator());
    CHECK(looks.TryAppendFormat("  conn {}: ", second));
    CHECK((Has(answer.Grid(host), looks.View()) && Has(answer.text.View(), " have a place ")));
    CHECK(answer.Filters(host) == "no filter is registered and no actor asks for one\n");
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(table.Current()->With<Actor>(
        actor, [](Actor& value) noexcept { return value.SetLabel("Main Door"); }));
    CHECK(Has(answer.Why(host, "main door"), " ReplicatedActor \"Main Door\" (server pass "));
#endif
    CHECK(!actor.IsNull());
}

// 설정을 켜야 객체와 필드를 잰다.
TEST(NetHostDiagnostics_ServerMeasuresItsTraffic) {
    SettingsTable settings;
    Table table(NetMode::DedicatedServer);
    table.config.settings = &settings.fixture.Context();
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    const ObjectHandle actor = SpawnReplicated(table);
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const uint32 connection = ConnectionIdAt(table, 0);
    int32 score = 0;
    const auto play = [&]() noexcept {
        for (uint32 frame = 0; frame < 3 * Second; ++frame) {
            SetScore(*table.Current(), actor, ++score);
            table.Step();
        }
    };
    play();
    Answer answer;
    CHECK(Has(answer.Traffic(host, "schemas"), "ReplicatedActor\n"));
    CHECK(Has(answer.Traffic(host, "Objects"), "net.stats.fields is on"));
    settings.Set("net.stats.fields", "true");
    play();
    CHECK(Has(answer.Traffic(host, "objects"), " ReplicatedActor\n"));
    CHECK(Has(answer.Traffic(host, "fields"), "ReplicatedActor.score\n"));
    CHECK(Has(answer.Traffic(host, "fields", connection), "ReplicatedActor.score\n"));
    CHECK(Has(answer.Traffic(host, "objects", 9999), "connection 9999 does not receive"));
    settings.Set("net.stats.fields", "false");
    play();
    CHECK(Has(answer.Traffic(host, "fields"), "net.stats.fields is on"));
    const auto wrong = host.DescribeTraffic("bytes", 0, answer.text);
    CHECK((!wrong && wrong.Error() == ErrorCode::InvalidArgument));
}

// 서버는 연결을 골라 쓴다. 같은 때에 써도 파일이 겹치지 않는다.
TEST(NetHostDiagnostics_ServerWritesItsState) {
    Folder folder;
    Table table(NetMode::DedicatedServer);
    table.state.host.stateDirectory = folder.View();
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    (void)SpawnReplicated(table);
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    REQUIRE(RunUntilSettled(table, LinkAt(table, 0)));
    const uint32 connection = ConnectionIdAt(table, 0);
    Answer answer;
    CHECK(Has(answer.Dump(host), "net.dump_state <connection>"));
    CHECK(Has(answer.Dump(host, 9999), "connection 9999 does not receive"));
    StringBuilder<1024> first(NetAllocator());
    StringBuilder<1024> second(NetAllocator());
    ReadWritten(answer.Dump(host, connection), first);
    StringBuilder<128> path(NetAllocator());
    CHECK(path.TryAppend(answer.text.View()));
    CHECK(Has(path.View(), folder.View()));
    CHECK(Has(path.View(), "-server.txt"));
    ReadWritten(answer.Dump(host, connection), second);
    CHECK(!(path.View() == answer.text.View()));
    CHECK(first.View() == second.View());
    StringBuilder<64> head(NetAllocator());
    CHECK(head.TryAppendFormat("server, connection {}\n", connection));
    CHECK(first.View().StartsWith(head.View()));
    CHECK(Has(first.View(), " ReplicatedActor\n"));
}

// 쓰지 못하면 까닭을 말한다. 파일이 있는 자리는 폴더가 될 수 없다.
TEST(NetHostDiagnostics_UnwritableFoldersAreReported) {
    Folder folder;
    {
        platform::File file;
        REQUIRE(file.Open(folder.path, platform::FileOpenMode::CreateNew));
    }

    Table table(NetMode::DedicatedServer);
    table.state.host.stateDirectory = folder.View();
    REQUIRE(table.Start());
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    Answer answer;
    CHECK(answer.Dump(table.Host(), ConnectionIdAt(table, 0)).StartsWith("cannot write "));
    (void)platform::PhysicalFileSystem().Delete(folder.path, folder.length);
}

// 두 쪽에서 쓴 것은 머리만 다르다. 클라이언트는 자기 것과 놓인 것을 가린다.
TEST(NetHostDiagnostics_ClientWritesTheSameState) {
    Folder folder;
    Joined game;
    game.table.state.host.stateDirectory = folder.View();
    ServerWorld& server = game.world.server;
    const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
    SetScore(*server.world, actor, 31);
    game.Join();
    REQUIRE(game.Settle());
    NetHost& host = game.table.Host();
    Answer answer;
    StringBuilder<1024> received(NetAllocator());
    ReadWritten(answer.Dump(host), received);
    CHECK(Has(answer.text.View(), "-client.txt"));
    StringBuilder<1024> sent(NetAllocator());
    CHECK(server.Server().DescribeState(game.world.link, 1, sent));
    CHECK(Has(sent.View(), "not confirmed: none\n"));
    // 자리를 복제하지 않는 GameState의 placement와 velocity다.
    uint32 hidden = 0;
    CHECK(SameState(AfterThreeLines(sent.View()), AfterThreeLines(received.View()), hidden));
    CHECK(hidden == 2);
    CHECK(Has(received.View(), " score = 31\n"));
    CHECK(Has(answer.Dump(host, 1), "only the server knows about connections"));
    CHECK(Has(answer.Object(host, "ReplicatedActor", 1), "only the server knows"));
    CHECK(Has(answer.Traffic(host, "schemas"), "only a server"));
    CHECK(Has(answer.Why(host, "ReplicatedActor"), "only the server decides who receives"));
    CHECK(Has(answer.Scope(host, 1), "only the server decides who receives"));
    CHECK(Has(answer.Grid(host), "only the server decides who receives"));
    CHECK(Has(answer.Filters(host), "net.server.exec"));

    const StringView text = answer.Object(host, "ReplicatedActor");
    CHECK((Has(text, " client, pass ") && Has(text, " score = 31 @")));
    CHECK(!SpawnPlain(game.table, false).IsNull());
    CHECK(Has(answer.Object(host, "ReplicatedPairActor"),
              " is not replicated: it was created here, not by the server"));
    REQUIRE(server.Stop(actor, true));
    REQUIRE(game.Settle());
    game.Step();
    CHECK(Has(answer.Object(host, "ReplicatedActor"),
              " is not replicated: the server stopped replicating it and left it here"));
    answer.text.Clear();
    CHECK(host.DescribeSchemas(answer.text));
    CHECK(Has(answer.text.View(), " ReplicatedActor: "));
}

// 이쪽 코드의 쓰기와 적용 기록이다. 켠 것만 남고, 엔진이 스스로 하는 일은 세지 않는다.
TEST(NetHostDiagnostics_ClientWritesAreReported) {
    enum class From : uint8 {
        Off,
        Host, // NetHostDesc
        Variables,
    };
    for (const From from : {From::Off, From::Host, From::Variables}) {
        SettingsTable settings;
        GameLogCounter logs(NetAllocator());
        Joined game;
        const bool on = from != From::Off;
        if (from == From::Host) {
            game.table.state.host.replication.warnClientWrites = true;
            game.table.state.host.replication.logApply = true;
        } else if (from == From::Variables) {
            game.table.config.settings = &settings.fixture.Context();
            settings.Set("net.debug.warn_client_write", "true");
            settings.Set("net.debug.log_apply", "true");
        }

        ServerWorld& server = game.world.server;
        const ObjectHandle actor = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true);
        const ObjectHandle owned = server.Spawn(ObjectTypeIdOf<ReplicatedActor>(), true, actor);
        game.Join();
        REQUIRE(game.Settle());
        SetScore(*server.world, actor, 5);
        SetScore(*server.world, owned, 6);
        REQUIRE(server.SetOwner(owned, ObjectHandle{}));
        REQUIRE(game.Settle());
        const NetStatBlock& stats = game.table.Host().ClientSession()->Endpoint().Stats().Host();
        CHECK((stats.Total(StatReplClientWrites) == 0 && logs.replicationWarnings == 0));
        CHECK((logs.replicationNotes > 0) == on);

        SetScore(*game.table.Current(), game.Remote(actor), 40);
        CHECK(logs.replicationWarnings == (on ? 1u : 0u));
        game.Step();
        CHECK(stats.Total(StatReplClientWrites) == (on ? 1.0 : 0.0));
        SetScore(*server.world, actor, 7);
        REQUIRE(game.Settle());
        CHECK(ScoreOf(*game.table.Current(), game.Remote(actor)) == 7);
        CHECK((logs.replicationWarnings == (on ? 1u : 0u) && logs.replicationErrors == 0));

        if (from != From::Variables) {
            continue;
        }

        // 적용 기록은 도는 동안에도 끄고 켠다.
        for (const bool logged : {false, true}) {
            settings.Set("net.debug.log_apply", logged ? "true" : "false");
            game.Step();
            const uint32 notes = logs.replicationNotes;
            SetScore(*server.world, actor, logged ? 8 : 9);
            REQUIRE(game.Settle());
            CHECK((logs.replicationNotes > notes) == logged);
        }
    }
}

// 복제하지 않는 Actor를 오래 가리키는 필드를 알린다. 소유자와 원인 Actor는 그런 것이 흔하다.
TEST(NetHostDiagnostics_LastingMissingTargetsAreReported) {
    GameLogCounter logs(NetAllocator());
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    World& world = *table.Current();
    auto made = world.SpawnActor<ReplicatedAimActor>({});
    REQUIRE(made);
    const ObjectHandle actor = made.Value();
    const ObjectHandle hidden = SpawnPlain(table, false);
    REQUIRE(world.With<Actor>(actor, [hidden](Actor& value) noexcept {
        CHECK(value.SetReplicated(true));
        CHECK(value.SetOwner(hidden));
        CHECK(value.SetInstigator(hidden));
    }));
    table.Run(11 * Second);
    CHECK(!table.Host().ServerReplication()->Find(actor).IsNull());
    CHECK((logs.replicationWarnings == 0 && logs.errors == 0));

    REQUIRE(world.With<ReplicatedAimActor>(actor, [&](ReplicatedAimActor& value) noexcept {
        value.aim = WeakObjectRef<Actor>(hidden);
    }));
    MarkField(world, actor, "aim");
    table.Run(4 * Second);
    CHECK(logs.replicationWarnings == 0);
    table.Run(7 * Second);
    CHECK(logs.replicationWarnings == (IsReleaseBuild ? 0u : 1u));
    table.Run(6 * Second);
    CHECK(logs.replicationWarnings == (IsReleaseBuild ? 0u : 1u));
}

// 메모리가 없으면 오류이고, 다음에는 된다.
TEST(NetHostDiagnostics_SurviveFailedAllocations) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    (void)SpawnReplicated(table);
    table.Step();
    rocks::test::NFailAllocator failing(table.allocator);
    ScopedNetAllocatorOverride scope(failing);
    PeerClient& peer = table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const uint32 connection = ConnectionIdAt(table, 0);
    for (uint32 kind = 0; kind < 8; ++kind) {
        uint64 attempt = 1;
        for (;; ++attempt) {
            REQUIRE(attempt < 10'000);
            StringBuilder<16> text(failing);
            failing.FailOnAttempt(attempt);
            const auto described = kind == 0   ? host.DescribeObject("ReplicatedActor", 0, text)
                                   : kind == 1 ? host.DescribeSchemas(text)
                                   : kind == 2 ? host.DescribeRpcs({}, text)
                                   : kind == 3
                                       ? host.DescribeWhy("ReplicatedActor", connection, text)
                                   : kind == 4 ? host.DescribeScope(connection, text)
                                   : kind == 5 ? host.DescribeGrid(text)
                                   : kind == 6 ? host.DescribeFilters(text)
                                               : host.DescribeTraffic("schemas", 0, text);
            const bool reached = failing.Attempts() >= attempt;
            failing.DisableFailure();
            CHECK((described || (reached && described.Error() == ErrorCode::OutOfMemory)));
            if (!reached) {
                break;
            }
        }

        CHECK(attempt > 1);
    }
}

// 콘솔에서 준 인자를 나눈다.
TEST(NetHostDiagnostics_CommandsReadTheirArguments) {
    SettingsTable settings;
    config::ConfigContext& context = settings.fixture.Context();
    auto made = SharedPtr<ConsoleText>::TryMake(NetAllocator());
    REQUIRE(made);
    SharedPtr<ConsoleText> console = Move(made.Value());
    const auto run = [&](StringView line) noexcept {
        console->text.Clear();
        CHECK(context.ExecuteConsoleLine(line, console));
        CHECK(context.Sync());
        return console->text.View();
    };
    for (const StringView line :
         {"net.object 1", "net.schemas", "net.top", "net.dump_state", "net.player", "net.rpcs",
          "net.why 1", "net.scope 1", "net.grid", "net.filters"}) {
        CHECK(Has(run(line), "no game is running"));
    }

    Table table(NetMode::DedicatedServer);
    table.config.settings = &context;
    REQUIRE(table.Start());
    (void)SpawnReplicated(table);
    table.Step();
    CHECK(run("net.object").StartsWith("usage: net.object"));
    CHECK(run("net.object \"\"").StartsWith("usage: net.object"));
    CHECK(Has(run("net.object ReplicatedActor"), " server, pass "));
    CHECK(Has(run("net.object \"ReplicatedActor\""), " server, pass "));
    CHECK(Has(run("net.object ReplicatedActor 77"), "connection 77 does not receive"));
    CHECK(Has(run("net.object Big Door 77"), "connection 77 does not receive"));
    // 따옴표 안의 수는 이름의 것이다.
    CHECK(Has(run("net.object \"Big Door 77\""), "the class \"Big Door 77\""));
    CHECK(Has(run("net.object Big Door"), "the class \"Big Door\""));
    CHECK(Has(run("net.object 1"), " server, pass "));
    CHECK(Has(run("net.object \"1\""), "the class \"1\""));
    CHECK(Has(run("net.object \"1\" 77"), "connection 77 does not receive"));
    CHECK(run("net.why").StartsWith("usage: net.why"));
    CHECK(run("net.why \"\"").StartsWith("usage: net.why"));
    // 0번 연결은 없다. 모든 연결로 읽지 않는다.
    CHECK(run("net.why ReplicatedActor 0").StartsWith("usage: net.why"));
    CHECK(run("net.object 1 0").StartsWith("usage: net.object"));
    CHECK(Has(run("net.why ReplicatedActor"), " (server pass "));
    CHECK(Has(run("net.why ReplicatedActor 77"), "connection 77 does not receive"));
    CHECK(Has(run("net.why \"Big Door 77\""), "the class \"Big Door 77\""));
    CHECK(run("net.scope").StartsWith("usage: net.scope"));
    CHECK(run("net.scope 0").StartsWith("usage: net.scope"));
    CHECK(run("net.scope x").StartsWith("usage: net.scope"));
    CHECK(run("net.scope 99999999999").StartsWith("usage: net.scope"));
    CHECK(Has(run("net.scope 77"), "connection 77 does not receive"));
    CHECK(Has(run("net.grid"), " groups have a place "));
    CHECK(Has(run("net.filters"), "no filter is registered"));
    CHECK(Has(run("net.schemas"), " classes, "));
    CHECK(Has(run("net.rpcs"), "RPCs of this world were never used"));
    CHECK(Has(run("net.rpcs  RpcActor::Use "), "RpcActor::Use\n  called 0"));
    CHECK(run("net.rpcs Big Door") == "no RPC of this world starts with \"Big Door\"\n");
    CHECK(Has(run("net.top"), "nothing has been measured yet"));
    CHECK(Has(run("net.top fields 77"), "connection 77 does not receive"));
    CHECK(Has(run("net.top 77"), "connection 77 does not receive"));
    CHECK(run("net.top 99999999999").StartsWith("usage: net.top"));
    CHECK(run("net.top bytes").StartsWith("usage: net.top"));
    CHECK(run("net.dump_state x").StartsWith("usage: net.dump_state"));
    CHECK(run("net.dump_state 99999999999").StartsWith("usage: net.dump_state"));
    CHECK(Has(run("net.dump_state 77"), "connection 77 does not receive"));
    CHECK(run("net.player").StartsWith("game state #"));
    CHECK(run("net.player x").StartsWith("usage: net.player"));
    CHECK(run("net.player 99999999999").StartsWith("usage: net.player"));
    CHECK(Has(run("net.player 77"), "connection 77 does not receive"));
}

} // namespace rocks::net::test::net_host_diagnostics_tests_file
