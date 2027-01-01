#include "NetHostTextTestSupport.h"
#include "NetPlayerTestSupport.h"
#include "NetWorldLevelTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetServerReplication.h>
#include <TestSupport/NFailAllocator.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 서버가 접속자를 시작시키는 시험이다(Docs/Design/GameNetworking 6.68절). 올린 레벨을 다 알리고
// 처음 상태가 다 도착한 뒤여야 하고, 무엇이 끼어들어도 끝없이 기다리지 않아야 한다.
namespace rocks::net::test::net_server_start_tests_file {

using namespace net_game;
using player::PlayedController;
using world_fixture::ReplicatedActor;

namespace {

// 서버 엔진 하나와, 받은 상태를 실제로 읽는 접속자다.
struct Lobby {
    explicit Lobby(uint32 timeoutMs = NetDefaultServerStartTimeoutMs) noexcept
        : table(NetMode::DedicatedServer) {
        table.state.host.serverStartTimeoutMs = timeoutMs;
    }

    void Step() noexcept {
        table.Step();
        if (view.client.receiver) {
            view.client.Frame();
            view.client.receiver->Settle(nullptr, view.client.nowNs);
        }
    }

    void Run(uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            Step();
        }
    }

    template <class Done>
    bool RunUntil(Done&& done, uint32 maxFrames = 5 * Second) noexcept {
        for (uint32 frame = 0; frame < maxFrames && !done(); ++frame) {
            Step();
        }

        return done();
    }

    // 접속해서 로그인할 때까지 돈다. 무엇을 막을지는 부르기 전에 정한다.
    void Enter() noexcept {
        First().state = &view;
        (void)table.Join(0);
        REQUIRE(RunUntil([&]() noexcept { return table.state.logins == 1; }));
    }

    bool RunUntilStarted() noexcept {
        return RunUntil([&]() noexcept { return First().started == 1; });
    }

    // net.player가 하는 말이다.
    bool Says(StringView part) noexcept {
        text.Clear();
        CHECK(table.Host().DescribePlayers(0, text));
        return Has(text.View(), part);
    }

    // 접속자의 World가 올린 레벨을 알린다. 더 올릴 것은 없다.
    void ReportLevels() noexcept {
        REQUIRE(First().session.Connection() != nullptr);
        SessionSender sender(*First().session.Connection());
        view.client.receiver->SendLevelReports(sender, true);
    }

    ObjectHandle Remote(ObjectHandle actor) noexcept {
        return view.client.Find(table.Host().ServerReplication()->Find(actor));
    }

    PeerClient& First() noexcept {
        return table.peers[0];
    }

    NetStatBlock& Stats() noexcept {
        return table.Host().ServerSession()->Endpoint().Stats().Host();
    }

    World& Server() noexcept {
        return *table.Current();
    }

    PeerWorld view;
    Table table;
    StringBuilder<1024> text{NetAllocator()};
};

struct FakePrefabs final : public NetPrefabSource {
    Result<SharedPtr<const PrefabArchetype>> Find(const Guid&) noexcept override {
        return Result<SharedPtr<const PrefabArchetype>>::Failure(ErrorCode::NotReady);
    }

    PrefabWorld* Prefabs() const noexcept override {
        return nullptr;
    }
};

NetHost& CurrentHost() noexcept {
    NetHost* host = nullptr;
    CHECK(rules->client->WithInstance([&](GameInstance& game) noexcept {
        host = &game.GetSubsystem<NetInstanceSubsystem>()->Host();
    }));
    return *host;
}

// 시작한 사람이나 그 밖의 사람을 내보낸다.
template <bool Self>
void KickPlayer(World&, ObjectHandle started) noexcept {
    NetHost& host = CurrentHost();
    for (uint32 index = 0; index < host.PlayerCount(); ++index) {
        const ObjectHandle player = host.PlayerAt(index);
        CHECK(rules->client->WithInstance([&](GameInstance& game) noexcept {
            return game.WithPlayer<NetPlayer>(player, [&](NetPlayer& value) noexcept {
                if ((value.PlayerControllerHandle() == started) == Self) {
                    CHECK(host.TryKick(value.ConnectionId(), "bye"));
                }
            });
        }));
    }
}

} // namespace

// 레벨을 알리고 처음 상태가 도착했다는 것까지 알아야 시작한다. 무엇을 기다리는지 말하고, 게임에는
// 한 번 알린다.
TEST(NetServerStart_WaitsForTheReportAndTheState) {
    for (const bool hasState : {true, false}) {
        Lobby lobby;
        Table& table = lobby.table;
        table.state.controllerType = ObjectTypeIdOf<PlayedController>();
        REQUIRE(table.Start());
        const ObjectHandle early = SpawnReplicated(table);
        PeerClient& peer = lobby.First();
        peer.reportsReady = false;
        peer.refusesFrames = true;
        PlayedController::makesState = hasState;
        lobby.Enter();
        PlayedController::makesState = true;
        lobby.Run(Second);
        CHECK((peer.started == 0 && table.state.starts == 0));
        CHECK((lobby.Says("  not started for ") &&
               lobby.Says("; waits for the client to report the levels it loaded\n")));

        // 받지 못한 것은 도착한 것이 아니다.
        peer.ReportReady();
        lobby.Run(Second);
        CHECK((peer.started == 0 && table.state.starts == 0 && peer.refused != 0));
        CHECK((lobby.Says(" objects to arrive (") && lobby.Says("ReplicatedActor")));
        CHECK(lobby.Remote(early).IsNull());
        CHECK(lobby.Stats().Distribution(StatInitialSyncMs).Count() == 0);

        peer.refusesFrames = false;
        REQUIRE(lobby.RunUntilStarted());
        CHECK((!lobby.Remote(early).IsNull() && peer.hasPlayerState == hasState));
        CHECK((table.state.starts == 1 && table.state.startedController == ControllerAt(table, 0)));
        CHECK(!lobby.Says("not started for "));
        lobby.Run(Second);
        CHECK((peer.started == 1 && table.state.starts == 1 && peer.closed == 0));

        const NetStatBlock& stats = lobby.Stats();
        CHECK(stats.Distribution(StatInitialSyncLevelsMs).Count() == 1);
        CHECK(stats.Distribution(StatInitialSyncLevelsMs).Mean() >= 900.0);
        CHECK(stats.Distribution(StatInitialSyncMs).Mean() >= 900.0);
        CHECK(stats.Distribution(StatInitialSyncBytes).Mean() > 0.0);
        // GameState, PlayerController, 이 Actor가 적어도 있다.
        CHECK(stats.Distribution(StatInitialSyncObjects).Mean() >= 3.0);
        CHECK((stats.Total(StatInitialSyncBlocked) == 0 &&
               stats.Total(StatInitialSyncTimeouts) == 0));
    }
}

// 받을 객체의 자리를 잡지 못한 접속자는 InternalError로 끝난다. 적지 못한 것은 남은 것으로 세지
// 않으므로 다 받은 것처럼 보이는데, 그래도 시작시키지 않는다. 서버는 그대로 돈다. 보고가 오는
// frame의 앞뒤 모두에서 실패시킨다.
TEST(NetServerStart_NoMemoryForItsObjectsEndsThePlayer) {
    bool hasStarted = false;
    for (uint32 delay = 0; !hasStarted; ++delay) {
        REQUIRE(delay < Second);
        SystemAllocator system;
        rocks::test::NFailAllocator failing(system);
        ScopedNetAllocatorOverride memory(failing);
        GameLogCounter logs(system);
        Lobby lobby;
        Table& table = lobby.table;
        REQUIRE(table.Start());
        World& world = lobby.Server();
        // 접속할 때 잡아 두는 것보다 많다.
        constexpr uint32 Count = 300;
        Array<ObjectHandle> actors(system);
        const auto setFilter = [&world](ObjectHandle actor, NetFilterKind filter) noexcept {
            CHECK(world.With<Actor>(actor, [filter](Actor& value) noexcept {
                return value.SetReplicationFilter(filter);
            }));
        };
        for (uint32 at = 0; at < Count; ++at) {
            const ObjectHandle actor = SpawnReplicated(table);
            setFilter(actor, NetFilterKind::OwnerOnly);
            REQUIRE(actors.TryPushBack(actor));
        }

        PeerClient& peer = lobby.First();
        peer.reportsReady = false;
        lobby.Enter();
        lobby.Run(Second); // 받을 것은 다 받았다
        peer.ReportReady();
        lobby.Run(delay);
        hasStarted = table.state.starts != 0;
        const uint32 link = LinkAt(table, 0);
        const NetServerReplication& replication = *table.Host().ServerReplication();
        CHECK((link != 0 && !replication.HasFailed(link) && logs.errors == 0));
        failing.FailFromAttempt(1);
        for (const ObjectHandle actor : actors) {
            setFilter(actor, NetFilterKind::Always);
        }

        failing.DisableFailure();
        CHECK(replication.HasFailed(link));
        CHECK(lobby.RunUntil([&]() noexcept { return peer.closed == 1; }));
        CHECK(peer.reason == NetCloseReason::InternalError);
        lobby.Run(Second);
        CHECK(table.state.starts == (hasStarted ? 1U : 0U));
        CHECK(peer.started <= table.state.starts);
        CHECK(logs.errors == 1);
        CHECK(StringView(logs.last).Contains("there was no memory to track an object",
                                             StringComparison::CaseSensitive));
        CHECK((table.Host().PlayerCount() == 0 && table.Current() != nullptr));
    }
}

// 연결 하나가 가질 수 있는 자리를 넘게 받는 접속자도 끝난다. 메모리가 아니라 그 한계를 말한다.
TEST(NetServerStart_TooManyObjectsEndThePlayer) {
    SystemAllocator system;
    ScopedNetAllocatorOverride memory(system);
    GameLogCounter logs(system);
    Lobby lobby;
    Table& table = lobby.table;
    REQUIRE(table.Start());
    World& world = lobby.Server();
    PeerClient& peer = lobby.First();
    lobby.Enter();
    REQUIRE(lobby.RunUntilStarted());
    NetServerReplication& replication = *table.Host().ServerReplication();
    const uint32 link = LinkAt(table, 0);
    replication.LimitPages(1);
    CHECK((link != 0 && !replication.HasFailed(link) && logs.errors == 0));

    // page 하나에 객체 넷이 들고, 묶음 하나는 page 32개다.
    for (uint32 at = 0; at < 300; ++at) {
        const ObjectHandle actor = SpawnReplicated(table);
        CHECK(world.With<Actor>(actor, [](Actor& value) noexcept {
            return value.SetReplicationFilter(NetFilterKind::Always);
        }));
    }

    CHECK(lobby.RunUntil([&]() noexcept { return peer.closed == 1; }));
    CHECK(peer.reason == NetCloseReason::InternalError);
    CHECK(logs.errors == 1);
    CHECK(StringView(logs.last).Contains("receives more objects than one connection can track",
                                         StringComparison::CaseSensitive));
    lobby.Run(Second);
    CHECK((table.Host().PlayerCount() == 0 && table.Current() != nullptr));
}

// 두 쪽에 있는 레벨은 열리고 달라진 것이 도착해야 하고, 서버에 없는 레벨은 기다리지 않는다.
TEST(NetServerStart_WaitsForLevelsBothSidesHave) {
    Lobby lobby;
    Table& table = lobby.table;
    REQUIRE(table.Start());
    TypeRegistry& here = lobby.view.client.types;
    SavedLevel shared(table.allocator, here, nullptr, nullptr);
    SavedLevel unknown(table.allocator, here, nullptr, nullptr, 2);
    World& server = lobby.Server();
    const ObjectHandle level = shared.Open(server, table.engine->Types());
    REQUIRE(!level.IsNull());
    const ObjectHandle scored = server.FindActorByEntityId(shared.entities[LevelScored]);
    SetScore(server, scored, 9);
    PeerClient& peer = lobby.First();
    peer.reportsReady = false;
    lobby.Enter();
    World& client = *lobby.view.client.world;
    REQUIRE(!shared.Open(client, here).IsNull());
    const ObjectHandle other = unknown.Open(client, here, {.cell = 7, .serverContent = true});
    REQUIRE(!other.IsNull());
    // 그동안 받은 것은 레벨 밖의 것뿐이다.
    lobby.Run(Second);
    CHECK((peer.started == 0 && lobby.Remote(scored).IsNull()));
    lobby.ReportLevels();
    REQUIRE(lobby.RunUntilStarted());
    const NetServerLevels& levels = table.Host().ServerReplication()->Levels();
    const uint32 link = LinkAt(table, 0);
    CHECK(levels.LinkOf(link, server.GetLevelNetKey(level)) == NetLevelLink::Open);
    const ObjectHandle mine = client.FindActorByEntityId(shared.entities[LevelScored]);
    CHECK((lobby.Remote(scored) == mine && ScoreOf(client, mine) == 9));
    CHECK(levels.LinkOf(link, client.GetLevelNetKey(other)) == NetLevelLink::Waiting);
}

// 복제하지 않는 PlayerState를 있다고 하면 상대가 끝없이 기다린다.
TEST(NetServerStart_UnsentPlayerStatesAreNotPromised) {
    Lobby lobby;
    Table& table = lobby.table;
    table.state.onPostLogin = [](World& world, ObjectHandle controller) noexcept {
        auto state = world.With<PlayerController>(
            controller, [](PlayerController& value) noexcept { return value.PlayerStateHandle(); });
        REQUIRE((state && !state.Value().IsNull()));
        CHECK(world.With<Actor>(state.Value(),
                                [](Actor& value) noexcept { return value.SetReplicated(false); }));
    };
    REQUIRE(table.Start());
    lobby.Enter();
    REQUIRE(lobby.RunUntilStarted());
    CHECK(!lobby.First().hasPlayerState);
}

// 시작하라는 말보다 처음 상태가 먼저 온다. 그래서 상대는 그때 읽고 있는 에셋이 무엇인지
// 안다(6.67절).
TEST(NetServerStart_ClientsKnowTheirAssetsWhenTheyStart) {
    FakePrefabs prefabs;
    Lobby lobby;
    Table& table = lobby.table;
    REQUIRE(table.Start());
    auto floor = lobby.Server().SpawnActor<ReplicatedActor>();
    REQUIRE(floor);
    table.Run(2);
    auto id = table.Host().ServerReplication()->Register(
        {.root = floor.Value(), .origin = {.prefab = Guid{0x4e535354, 1}}}, {});
    REQUIRE(id);

    PeerClient& peer = lobby.First();
    peer.refusesFrames = true;
    lobby.Enter();
    REQUIRE(lobby.view.client.receiver);
    lobby.view.client.receiver->SetPrefabSource(prefabs);
    lobby.Run(10);
    peer.refusesFrames = false;
    REQUIRE(lobby.RunUntilStarted());
    Array<NetObjectId> waiting(NetAllocator());
    CHECK(lobby.view.client.receiver->Replication().ListWaitingForAsset(waiting));
    CHECK((waiting.Size() == 1 && waiting[0] == id.Value()));
}

// 시한까지 준비하지 못한 사람은 무엇을 기다렸는지 남기고 내보낸다. 0이면 기다린다.
TEST(NetServerStart_RemovesPlayersThatTakeTooLong) {
    for (const bool reports : {false, true}) {
        Lobby lobby(1000);
        REQUIRE(lobby.table.Start());
        GameLogCounter logs(NetAllocator());
        PeerClient& peer = lobby.First();
        peer.reportsReady = reports;
        peer.refusesFrames = true;
        lobby.Enter();
        lobby.Run(Second / 2);
        CHECK((peer.closed == 0 && logs.warnings == 0));
        REQUIRE(lobby.RunUntil([&]() noexcept { return peer.closed == 1; }, Second));
        lobby.Run(10); // 서버도 닫기를 마친다
        CHECK((peer.reason == NetCloseReason::StartTimeout && peer.started == 0));
        CHECK((logs.warnings == 1 && logs.errors == 0));
        CHECK(Has(StringView(logs.last), "did not start within 1000 ms"));
        CHECK(Has(StringView(logs.last),
                  reports ? " objects to arrive (" : "the client to report the levels it loaded"));
        CHECK(lobby.Stats().Total(StatInitialSyncTimeouts) == 1);
        CHECK(lobby.Stats().Distribution(StatInitialSyncMs).Count() == 0);
        CHECK((lobby.table.state.starts == 0 && lobby.table.state.logouts == 1));
        CHECK(lobby.table.Host().PlayerCount() == 0);
    }

    {
        // 멈춘 시간은 들지 않는다.
        Lobby stalled(1000);
        REQUIRE(stalled.table.Start());
        stalled.First().refusesFrames = true;
        stalled.Enter();
        stalled.Run(Second / 2);
        stalled.table.network.Advance(uint64{30 * Second} * FrameNs);
        stalled.Run(10);
        CHECK(stalled.First().closed == 0);
        CHECK(stalled.RunUntil([&]() noexcept { return stalled.First().closed == 1; }, Second / 2));
    }

#if !ROCKS_BUILD_RELEASE
    Lobby patient(0);
    REQUIRE(patient.table.Start());
    patient.First().reportsReady = false;
    patient.Enter();
    patient.Run(150 * Second); // 기본값보다 길다
    CHECK((patient.First().closed == 0 && patient.First().started == 0));
    patient.First().ReportReady();
    CHECK(patient.RunUntilStarted());
#endif
}

// 기다리는 동안 PlayerController가 없어지면 상대는 준비를 마칠 수 없다. 바로 내보낸다. 시작한 뒤의
// 것은 게임의 일이다.
TEST(NetServerStart_RemovesPlayersWithoutAController) {
    enum class When : uint8 {
        Reporting,
        Syncing,
        Started
    };
    for (const When when : {When::Reporting, When::Syncing, When::Started}) {
        Lobby lobby;
        REQUIRE(lobby.table.Start());
        GameLogCounter logs(NetAllocator());
        PeerClient& peer = lobby.First();
        peer.reportsReady = when != When::Reporting;
        peer.refusesFrames = when == When::Syncing;
        lobby.Enter();
        lobby.Run(Second / 2);
        CHECK(peer.started == (when == When::Started ? 1u : 0u));
        REQUIRE(lobby.Server().DestroyActor(ControllerAt(lobby.table, 0)));
        lobby.Run(Second / 2);
        if (when == When::Started) {
            CHECK((peer.closed == 0 && logs.warnings == 0));
            continue;
        }

        CHECK((peer.closed == 1 && peer.reason == NetCloseReason::Kicked && peer.started == 0));
        CHECK((logs.warnings == 1 && lobby.table.state.starts == 0));
        CHECK(Has(StringView(logs.last), "lost its player controller before it started"));
    }
}

// 새 객체가 끊이지 않고 패킷을 자주 잃어도 시작한다. 시작한 때에는 들어올 때 있던 것이 모두 와
// 있다.
TEST(NetServerStart_BusyWorldsAndLossDoNotHoldPlayers) {
    Lobby lobby;
    Table& table = lobby.table;
    REQUIRE(table.Start());
    constexpr uint32 Count = 60;
    ObjectHandle early[Count];
    for (ObjectHandle& actor : early) {
        actor = SpawnReplicated(table);
    }

    PeerClient& peer = lobby.First();
    peer.refusesFrames = true;
    lobby.Enter();
    ObjectHandle spawned;
    for (uint32 frame = 0; frame < 10 * Second && peer.started == 0; ++frame) {
        // 셋 가운데 둘을 잃는다. 만들고 바로 없애기도 한다.
        peer.refusesFrames = frame % 3 != 0;
        if (frame % 2 == 1) {
            CHECK(lobby.Server().DestroyActor(spawned));
        }

        spawned = SpawnReplicated(table);
        lobby.Step();
    }

    REQUIRE(peer.started == 1);
    for (const ObjectHandle actor : early) {
        CHECK(lobby.view.client.IsLive(lobby.Remote(actor)));
    }
}

// 시작을 알리는 동안 게임이 그 사람이나 아직 기다리는 다른 사람을 내보내도 된다.
TEST(NetServerStart_GamesMayRemovePlayersWhileTheyStart) {
    for (const bool self : {true, false}) {
        Lobby lobby;
        Table& table = lobby.table;
        table.state.onPlayerStarted = self ? &KickPlayer<true> : &KickPlayer<false>;
        REQUIRE(table.Start());
        PeerClient& first = lobby.First();
        PeerClient& second = table.peers[1];
        first.refusesFrames = true;
        second.refusesFrames = true;
        lobby.Enter();
        (void)table.Join(1);
        REQUIRE(lobby.RunUntil([&]() noexcept { return table.state.logins == 2; }));
        lobby.Run(10);
        CHECK(table.state.starts == 0);
        first.refusesFrames = false;
        PeerClient& gone = self ? first : second;
        PeerClient& kept = self ? second : first;
        REQUIRE(lobby.RunUntil([&]() noexcept { return gone.closed == 1; }));
        CHECK((gone.reason == NetCloseReason::Kicked && table.state.starts == 1));
        CHECK((kept.closed == 0 && second.started == 0));
        table.state.onPlayerStarted = nullptr;
        second.refusesFrames = false;
        CHECK(lobby.RunUntil([&]() noexcept { return kept.started == 1; }));
        lobby.Run(10);
        CHECK((table.state.starts == (self ? 2u : 1u) && table.state.logouts == 1));
        CHECK(table.Host().PlayerCount() == 1);
    }
}

// 시작을 알리는 동안이나 아직 기다리는 동안 World를 바꿔도 된다. 그 접속은 끝나고, 새 World에서
// 다시 처음부터 기다린다.
TEST(NetServerStart_WorldsMayChangeWhilePlayersStart) {
    for (const bool waiting : {false, true}) {
        Lobby lobby;
        Table& table = lobby.table;
        table.state.onPlayerStarted = [](World&, ObjectHandle) noexcept {
            MapDesc map;
            map.name = "Harbor";
            CHECK(rules->client->WithInstance(
                [&](GameInstance& game) noexcept { return game.OpenWorld(map); }));
        };
        REQUIRE(table.Start());
        PeerClient& peer = lobby.First();
        peer.refusesFrames = waiting;
        lobby.Enter();
        if (waiting) {
            lobby.Run(10);
            CHECK(table.state.starts == 0);
            REQUIRE(table.Open("Harbor"));
        }

        REQUIRE(lobby.RunUntil([&]() noexcept { return peer.closed == 1; }));
        CHECK(peer.reason == NetCloseReason::Travel);
        CHECK(lobby.Server().Name() == StringView("Harbor"));
        CHECK(table.state.starts == (waiting ? 0u : 1u));

        table.state.onPlayerStarted = nullptr;
        PeerClient& next = table.Join(1);
        REQUIRE(lobby.RunUntil([&]() noexcept { return next.started == 1; }));
        CHECK(table.state.starts == (waiting ? 1u : 2u));
        CHECK(table.state.startedController == ControllerAt(table, 0));
        CHECK(next.worldName.View() == StringView("Harbor"));
    }
}

} // namespace rocks::net::test::net_server_start_tests_file
