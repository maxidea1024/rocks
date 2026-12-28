#include "../Private/NetRosterText.h"
#include "NetHostTextTestSupport.h"
#include "NetWorldLevelTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <World/Level.generated.h>
#include <World/SceneComponent.generated.h>

// 레벨에 놓인 Actor를 들여다보는 시험이다(Docs/Design/GameNetworking 6.57절): net.levels,
// net.object의 레벨과 까닭, 두 쪽의 내용이 다를 때 남기는 명단 파일.
namespace rocks::net::test::net_host_levels_tests_file {

using namespace net_game;

namespace {

struct Answer {
    StringView Levels(NetHost& host, StringView target = {}, uint32 connection = 0) noexcept {
        text.Clear();
        CHECK(host.DescribeLevels(target, connection, text));
        return text.View();
    }

    StringView Object(NetHost& host, NetObjectId id) noexcept {
        StringBuilder<32> target(NetAllocator());
        CHECK(target.TryAppendFormat("#{}.{}", id.Index(), id.Generation()));
        return Object(host, target.View());
    }

    StringView Object(NetHost& host, StringView target) noexcept {
        text.Clear();
        CHECK(host.DescribeObject(target, 0, text));
        return text.View();
    }

    StringBuilder<1024> text{NetAllocator()};
};

// 표시할 값을 끼운 글이다.
struct Line {
    template <class... Args>
    explicit Line(StringView format, const Args&... args) noexcept {
        CHECK(text.TryAppendFormat(format, args...));
    }

    StringView View() const noexcept {
        return text.View();
    }

    StringBuilder<96> text{NetAllocator()};
};

uint32 ConnectionIdOf(Table& table, uint32 index) noexcept {
    uint32 id = 0;
    table.WithNetPlayer(index, [&](NetPlayer& player) noexcept { id = player.ConnectionId(); });
    return id;
}

void Report(PeerWorld& view, PeerClient& peer) noexcept {
    REQUIRE(peer.session.Connection() != nullptr);
    SessionSender sender(*peer.session.Connection());
    view.client.receiver->SendLevelReports(sender, true);
}

// 클라이언트의 LevelPlain에만 component가 하나 더 있다.
void AddPart(World& author, SavedLevel& level, ObjectHandle) noexcept {
    CHECK(author.AddComponent<SceneComponent>(
        author.FindActorByEntityId(level.entities[LevelPlain])));
}

} // namespace

TEST(NetHostLevels_WithoutAWorldTheySaySo) {
    Table table(NetMode::Standalone);
    REQUIRE(table.Start());
    Answer answer;
    CHECK(Has(answer.Levels(table.Host()), "no replicated world is open"));
    CHECK(Has(answer.Levels(table.Host(), "Placed"), "no replicated world is open"));
}

// 서버는 연결마다 어디까지 아는지 적는다. 이름이나 key로 명단을 본다.
TEST(NetHostLevels_TheServerListsEachConnection) {
    PeerWorld view;
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    TypeRegistry& types = table.engine->Types();
    World& world = *table.Current();
    SavedLevel saved(table.allocator, view.client.types, nullptr, nullptr);
    const ObjectHandle level = saved.Open(world, types);
    REQUIRE(!level.IsNull());
    PeerClient& peer = table.peers[0];
    peer.state = &view;
    (void)table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const uint32 connection = ConnectionIdOf(table, 0);
    const Line key("{}", world.GetLevelNetKey(level));

    Answer answer;
    StringView text = answer.Levels(host);
    CHECK(
        Has(text, Line("level \"Placed\" {}: 3 actors, 3 as placed, 0 ended", key.View()).View()));
    CHECK(Has(text, Line("  conn {}: not loaded there\n", connection).View()));
    CHECK(Has(text, "  open on 0 connections\n"));

    REQUIRE(!saved.Open(*view.client.world, view.client.types).IsNull());
    Report(view, peer);
    const NetServerLevels& levels = host.ServerReplication()->Levels();
    const auto linkOf = [&]() noexcept {
        return levels.LinkOf(LinkAt(table, 0), world.GetLevelNetKey(level));
    };
    REQUIRE(table.RunUntil([&]() noexcept { return linkOf() == NetLevelLink::Open; }));
    text = answer.Levels(host);
    CHECK((Has(text, "  open on 1 connections\n") && !Has(text, "conn ")));
    // 연결을 고르면 열린 것도 적는다.
    CHECK(
        Has(answer.Levels(host, {}, connection), Line("  conn {}: open for ", connection).View()));
    CHECK(Has(answer.Levels(host, {}, 9999), "connection 9999 does not receive this world"));

    // 명단이다.
    const ObjectHandle plain = world.FindActorByEntityId(saved.entities[LevelPlain]);
    const NetObjectId id = host.ServerReplication()->Find(plain);
    for (const StringView target : {StringView("Placed"), StringView("pLaCeD"), key.View()}) {
        text = answer.Levels(host, target);
        CHECK((Has(text, " PlacedActor, ") && Has(text, " FlaggedArmActor, ") &&
               Has(text, " ReplicatedActor, ") && Has(text, " PlacedMount, ")));
        CHECK(Has(text, Line("{} PlacedActor", saved.entities[LevelPlain]).View()));
        CHECK(Has(text, Line(" #{}.{}\n", id.Index(), id.Generation()).View()));
        CHECK(!Has(text, Line("{}", saved.entities[LevelIdle]).View()));
    }

    CHECK(Has(answer.Levels(host, "Nowhere \"9\""),
              "no level with replicated actors has the name or the key \"Nowhere \\\"9\\\"\""));

    // 구성원이 없어지면 명단에는 남고 수가 바뀐다.
    REQUIRE(world.DestroyActor(plain));
    table.Run(3);
    CHECK(Has(answer.Levels(host, "Placed"), " gone\n"));
    CHECK(Has(answer.Levels(host), ": 3 actors, 2 as placed, 1 ended"));

    // 이름이 겹치면 key를 묻는다.
    LevelOpening copy;
    copy.instance = Guid{7, 7};
    const ObjectHandle second = saved.Open(world, types, copy);
    REQUIRE(!second.IsNull());
    table.Run(2);
    text = answer.Levels(host, "Placed");
    CHECK((Has(text, "several levels have this name") && Has(text, key.View())));
    const Line secondKey("{}", world.GetLevelNetKey(second));
    CHECK(Has(text, secondKey.View()));
    CHECK(Has(answer.Levels(host, secondKey.View()), " PlacedActor, "));

    // 연결이 아직 닫지 않은 레벨이다.
    REQUIRE(world.DestroyLevel(level));
    table.Run(2);
    CHECK(Has(answer.Levels(host), Line("\"Placed\" {}: ", secondKey.View()).View()));
}

// 서버에 없는 레벨을 올린 연결이다.
TEST(NetHostLevels_LevelsTheServerDoesNotHaveAreListed) {
    PeerWorld view;
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    SavedLevel saved(table.allocator, view.client.types, nullptr, nullptr);
    PeerClient& peer = table.peers[0];
    peer.state = &view;
    (void)table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    const ObjectHandle level =
        saved.Open(*view.client.world, view.client.types, {.serverContent = true});
    REQUIRE(!level.IsNull());
    Report(view, peer);
    Answer answer;
    const Line line(": level {} with 3 actors is not loaded here\n",
                    view.client.world->GetLevelNetKey(level));
    REQUIRE(
        table.RunUntil([&]() noexcept { return Has(answer.Levels(table.Host()), line.View()); }));
    CHECK(Has(answer.text.View(),
              Line("  conn {}: waiting for the numbers for ", ConnectionIdOf(table, 0)).View()));
}

// 클라이언트는 자기 레벨마다 한 줄이다. net.object도 레벨과 까닭을 적는다.
TEST(NetHostLevels_ClientsSayHowFarTheyAre) {
    Joined game;
    ServerWorld& server = game.world.server;
    SavedLevel saved(server.allocator, server.types, nullptr, nullptr);
    game.Join();
    NetHost& host = game.table.Host();
    World& client = *game.table.Current();
    const ObjectHandle level = saved.Open(client, game.table.engine->Types());
    REQUIRE(!level.IsNull());
    const ObjectHandle plain = client.FindActorByEntityId(saved.entities[LevelPlain]);
    Answer answer;
    CHECK(Has(answer.Levels(host), "3 actors, not reported to the server yet\n"));
    for (uint32 frame = 0; frame < 30; ++frame) {
        game.Step();
    }

    CHECK((Has(answer.Levels(host), "3 actors, waits for its numbers for ") &&
           Has(answer.text.View(), " s; 0 received\n")));
    CHECK(Has(answer.Object(host, "FlaggedArmActor"),
              "is not replicated: its level waits for the numbers of the server"));
    CHECK(Has(answer.Levels(host, "Placed"), " not replicated\n"));

    const ObjectHandle there = saved.Open(*server.world, server.types);
    REQUIRE(!there.IsNull());
    REQUIRE(game.RunUntil([&]() noexcept {
        return game.Remote(server.world->FindActorByEntityId(saved.entities[LevelPlain])) == plain;
    }));
    REQUIRE(game.Settle());
    CHECK(Has(answer.Levels(host), "3 actors, follows the server\n"));
    CHECK(Has(answer.Levels(host, {}, 1), "only the server knows about connections"));
    CHECK(Has(answer.Levels(host, "Placed"), " PlacedActor, "));
    const NetObjectId id =
        server.Find(server.world->FindActorByEntityId(saved.entities[LevelPlain]));
    CHECK(Has(answer.Object(host, id),
              "  placed in level \"Placed\"; no value has been received, so it is as it was "
              "placed\n"));
    MoveActor(*server.world, server.world->FindActorByEntityId(saved.entities[LevelPlain]),
              Vec3d(3.0, 0.0, 0.0));
    REQUIRE(game.Settle());
    game.Step();
    CHECK(Has(answer.Object(host, id), "  placed in level \"Placed\"\n"));
    // 복제를 끈 채 저장된 것은 받은 것이 아니다. 그래도 클래스가 복제하면 서버가 언제든 켤 수 있어
    // 이쪽에 권한이 없다.
    const ObjectHandle dormant = client.FindActorByEntityId(saved.entities[LevelDormant]);
    const ObjectHandle idle = client.FindActorByEntityId(saved.entities[LevelIdle]);
    CHECK((!client.IsActorReceived(dormant) && !client.HasActorAuthority(dormant)));
    CHECK((!client.IsActorReceived(idle) && !client.HasActorAuthority(idle)));

    // 서버가 먼저 내렸다.
    REQUIRE(server.world->DestroyLevel(there));
    REQUIRE(game.RunUntil([&]() noexcept {
        return Has(answer.Levels(host), "the server unloaded it; its actors no longer change\n");
    }));
    CHECK(Has(answer.Object(host, "FlaggedArmActor"),
              "is not replicated: the server unloaded its level"));
}

// 서버의 net.object는 자리와 보내는 까닭을 적는다.
TEST(NetHostLevels_ObjectsSayWhyTheyAreSent) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    World& world = *table.Current();
    PeerWorld view;
    SavedLevel saved(table.allocator, view.client.types, nullptr, nullptr);
    REQUIRE(!saved.Open(world, table.engine->Types()).IsNull());
    table.Run(2);
    const auto idOf = [&](uint32 member) noexcept {
        return host.ServerReplication()->Find(world.FindActorByEntityId(saved.entities[member]));
    };
    Answer answer;
    StringView text = answer.Object(host, idOf(LevelScored));
    CHECK((Has(text, "  placed in level \"Placed\", actor ") &&
           Has(text, "  as placed: its values are not sent\n")));
    SetScore(world, world.FindActorByEntityId(saved.entities[LevelScored]), 9);
    MoveActor(world, world.FindActorByEntityId(saved.entities[LevelPlain]), Vec3d(4.0, 0.0, 0.0));
    table.Run(2);
    CHECK(Has(answer.Object(host, idOf(LevelScored)),
              "  sent because a replicated field changed: part 0 ReplicatedActor.score\n"));
    CHECK(Has(answer.Object(host, idOf(LevelPlain)), "  sent because "));
    CHECK(Has(answer.Object(host, idOf(LevelFlagged)), "  as placed: "));
    // 저장할 때 복제가 꺼져 있던 것을 켰다.
    const ObjectHandle idle = world.FindActorByEntityId(saved.entities[LevelIdle]);
    REQUIRE(
        world.With<Actor>(idle, [](Actor& value) noexcept { return value.SetReplicated(true); }));
    table.Run(2);
    CHECK(Has(answer.Object(host, idOf(LevelIdle)), ", replication turned on after loading\n"));

    // 연결에 레벨이 열리지 않아 가지 못하는 것은 그 까닭을 적는다.
    PeerClient& peer = table.peers[0];
    peer.state = &view;
    (void)table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    table.Run(5);
    CHECK(Has(answer.Object(host, idOf(LevelScored)), "its level is not open there: not reported"));
}

// 서버는 다른 내용의 레벨마다 한 번 명단을 남긴다. 틀린 클라이언트가 거듭 와도 그렇다.
TEST(NetHostLevels_TheServerWritesItsRosterOnce) {
    Folder folder;
    PeerWorld views[2];
    Table table(NetMode::DedicatedServer);
    table.state.host.stateDirectory = folder.View();
    REQUIRE(table.Start());
    SavedLevel saved(table.allocator, views[0].client.types, nullptr, &AddPart);
    World& world = *table.Current();
    REQUIRE(!saved.Open(world, table.engine->Types()).IsNull());
    String name(NetAllocator());
    CHECK(folder.CountFiles("-server-levels.txt", name) == 0);
    for (uint32 index = 0; index < 2; ++index) {
        PeerWorld& view = views[index];
        PeerClient& peer = table.peers[index];
        peer.state = &view;
        (void)table.Join(index);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        REQUIRE(!saved.Open(*view.client.world, view.client.types).IsNull());
        Report(view, peer);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
        CHECK(peer.reason == NetCloseReason::ContentMismatch);
        CHECK(folder.CountFiles("-server-levels.txt", name) == 1);
    }

    StringBuilder<1024> written(NetAllocator());
    ReadWholeFile(Line("{}/{}", folder.View(), name.View()).View(), written);
    StringBuilder<1024> expected(NetAllocator());
    REQUIRE(DescribeNetRosters(world, expected));
    CHECK((written.View() == expected.View() && Has(written.View(), "level \"Placed\" ")));
}

// 다르다는 것을 안 프레임에 서버가 그 레벨을 내렸다. 쓸 것이 없어도 까닭을 알리고 닫는다.
TEST(NetHostLevels_UnloadedLevelsAreNotWritten) {
    struct Unload {
        static Result<void> Run(World& world, const TickContext&, void* user) noexcept {
            auto& self = *static_cast<Unload*>(user);
            const NetServerLevels& levels = self.table->Host().ServerReplication()->Levels();
            if (!self.done && levels.MismatchOf(LinkAt(*self.table, 0)) != nullptr) {
                self.done = true;
                CHECK(world.DestroyLevel(self.level));
            }

            return Result<void>::Success();
        }

        Table* table;
        ObjectHandle level;
        bool done = false;
    };
    Folder folder;
    PeerWorld view;
    Table table(NetMode::DedicatedServer);
    table.state.host.stateDirectory = folder.View();
    REQUIRE(table.Start());
    SavedLevel saved(table.allocator, view.client.types, nullptr, &AddPart);
    World& world = *table.Current();
    Unload unload{&table, saved.Open(world, table.engine->Types())};
    REQUIRE(!unload.level.IsNull());
    PeerClient& peer = table.peers[0];
    peer.state = &view;
    (void)table.Join(0);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
    REQUIRE(!saved.Open(*view.client.world, view.client.types).IsNull());
    // 받은 뒤, 보내기 앞이다.
    REQUIRE(world.SetEngineStage(EngineStage::LevelStreaming, &Unload::Run, &unload));
    Report(view, peer);
    REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
    world.ClearEngineStage(EngineStage::LevelStreaming);
    CHECK((unload.done && peer.reason == NetCloseReason::ContentMismatch));
    String name(NetAllocator());
    CHECK(folder.CountFiles("-server-levels.txt", name) == 0);
}

// 파일은 서버가 도는 동안 모두 16개까지다. World를 바꿔도 다시 세지 않는다.
TEST(NetHostLevels_RosterFilesHaveALimit) {
    constexpr uint32 LevelCount = 17;
    constexpr uint32 MaxFiles = 16;
    Folder folder;
    Table table(NetMode::DedicatedServer);
    table.state.host.stateDirectory = folder.View();
    REQUIRE(table.Start());
    PeerWorld types;
    SavedLevel saved(table.allocator, types.client.types, nullptr, &AddPart);
    // 인스턴스마다 다른 레벨이다.
    const auto openingOf = [](uint32 index) noexcept {
        return LevelOpening{.instance = Guid{0x105, uint64{index} + 1}};
    };
    const auto openAll = [&]() noexcept {
        for (uint32 index = 0; index < LevelCount; ++index) {
            REQUIRE(
                !saved.Open(*table.Current(), table.engine->Types(), openingOf(index)).IsNull());
        }
    };
    String name(NetAllocator());
    // 틀린 레벨 하나만 올린 상대가 들어왔다가 닫힌다.
    const auto visit = [&](uint32 index) noexcept {
        PeerWorld view;
        PeerClient peer;
        peer.state = &view;
        table.extra = &peer;
        table.Connect(peer);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        REQUIRE(!saved.Open(*view.client.world, view.client.types, openingOf(index)).IsNull());
        Report(view, peer);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
        CHECK(peer.reason == NetCloseReason::ContentMismatch);
        table.extra = nullptr;
    };
    openAll();
    for (uint32 index = 0; index < LevelCount; ++index) {
        visit(index);
        CHECK(folder.CountFiles("-server-levels.txt", name) ==
              (index < MaxFiles ? index + 1 : MaxFiles));
    }

    REQUIRE(table.Open("Harbor"));
    table.Run(2);
    REQUIRE(table.Current()->Name() == StringView("Harbor"));
    openAll();
    visit(0);
    visit(LevelCount - 1);
    CHECK(folder.CountFiles("-server-levels.txt", name) == MaxFiles);
}

// 클라이언트도 남긴다. 두 글은 달라진 Actor의 줄과 머리줄만 다르다.
TEST(NetHostLevels_ClientsWriteTheirRosters) {
    Folder folder;
    Joined game;
    game.table.state.host.stateDirectory = folder.View();
    ServerWorld& server = game.world.server;
    SavedLevel saved(server.allocator, server.types, nullptr, &AddPart);
    REQUIRE(!saved.Open(*server.world, server.types).IsNull());
    game.Join();
    REQUIRE(!saved.Open(*game.table.Current(), game.table.engine->Types()).IsNull());
    REQUIRE(game.RunUntil([&]() noexcept {
        return server.Server().Levels().MismatchOf(game.world.link) != nullptr;
    }));
    String name(NetAllocator());
    CHECK(folder.CountFiles("-client-levels.txt", name) == 0);
    game.world.Player()->Connection().Close(NetCloseReason::ContentMismatch);
    REQUIRE(game.RunUntilOffline());
    REQUIRE(folder.CountFiles("-client-levels.txt", name) == 1);

    StringBuilder<1024> here(NetAllocator());
    ReadWholeFile(Line("{}/{}", folder.View(), name.View()).View(), here);
    StringBuilder<1024> there(NetAllocator());
    REQUIRE(DescribeNetRosters(*server.world, there));
    // 빈 영구 레벨의 줄은 두 쪽이 다를 수 있어 놓인 레벨부터 견준다.
    const usize hereAt = here.View().Find("level \"Placed\"");
    const usize thereAt = there.View().Find("level \"Placed\"");
    REQUIRE((hereAt != IndexNone && thereAt != IndexNone));
    StringView left = here.View().SliceBytes(hereAt, here.View().ByteCount() - hereAt);
    StringView right = there.View().SliceBytes(thereAt, there.View().ByteCount() - thereAt);
    uint32 different = 0;
    uint32 lines = 0;
    StringView a;
    StringView b;
    while (left.Split("\n", a, left) && right.Split("\n", b, right)) {
        if (!(a == b)) {
            ++different;
            CHECK((lines == 0 || Has(a, Line("{}", saved.entities[LevelPlain]).View())));
        }

        ++lines;
    }

    CHECK((different == 2 && lines > 4 && left.IsEmpty() && right.IsEmpty()));
}

// 명단을 쓰지 못해도 까닭을 알리고 닫는다.
TEST(NetHostLevels_UnwritableFoldersDoNotKeepTheConnection) {
    Folder folder;
    {
        platform::File file;
        REQUIRE(file.Open(folder.path, platform::FileOpenMode::CreateNew));
    }

    {
        PeerWorld view;
        Table table(NetMode::DedicatedServer);
        table.state.host.stateDirectory = folder.View();
        REQUIRE(table.Start());
        SavedLevel saved(table.allocator, view.client.types, nullptr, &AddPart);
        REQUIRE(!saved.Open(*table.Current(), table.engine->Types()).IsNull());
        PeerClient& peer = table.peers[0];
        peer.state = &view;
        (void)table.Join(0);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.started == 1; }));
        REQUIRE(!saved.Open(*view.client.world, view.client.types).IsNull());
        Report(view, peer);
        REQUIRE(table.RunUntil([&]() noexcept { return peer.closed == 1; }));
        CHECK(peer.reason == NetCloseReason::ContentMismatch);
    }

    (void)platform::PhysicalFileSystem().Delete(folder.path, folder.length);
}

TEST(NetHostLevels_SurviveFailedAllocations) {
    Table table(NetMode::DedicatedServer);
    REQUIRE(table.Start());
    NetHost& host = table.Host();
    PeerWorld view;
    SavedLevel saved(table.allocator, view.client.types, nullptr, nullptr);
    REQUIRE(!saved.Open(*table.Current(), table.engine->Types()).IsNull());
    table.Run(2);
    rocks::test::NFailAllocator failing(table.allocator);
    ScopedNetAllocatorOverride scope(failing);
    for (const StringView target : {StringView(), StringView("Placed")}) {
        uint64 attempt = 1;
        for (;; ++attempt) {
            REQUIRE(attempt < 10'000);
            StringBuilder<16> text(failing);
            failing.FailOnAttempt(attempt);
            const auto described = host.DescribeLevels(target, 0, text);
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

// 콘솔에서 준 인자를 나눈다. 묶은 것은 수로 보여도 이름이다.
TEST(NetHostLevels_CommandsReadTheirArguments) {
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
    CHECK(Has(run("net.levels"), "no game is running"));
    PeerWorld view;
    Table table(NetMode::DedicatedServer);
    table.config.settings = &context;
    REQUIRE(table.Start());
    SavedLevel saved(table.allocator, view.client.types, nullptr, nullptr);
    REQUIRE(!saved.Open(*table.Current(), table.engine->Types()).IsNull());
    table.Run(2);
    CHECK(Has(run("net.levels"), "level \"Placed\" "));
    CHECK(Has(run("net.levels Placed"), " PlacedActor, "));
    CHECK(Has(run("net.levels \"Placed\""), " PlacedActor, "));
    CHECK(Has(run("net.levels 77"), "connection 77 does not receive"));
    CHECK(Has(run("net.levels \"77\""), "the name or the key \"77\""));
}

} // namespace rocks::net::test::net_host_levels_tests_file
