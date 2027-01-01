#include "../Private/NetHostTestAccess.h"
#include "NetHostTextTestSupport.h"
#include "NetPlayerTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/Private/ReceivedPlayTestAccess.h>
#include <World/Streaming/StreamingSource.h>
#include <WorldTestFixtures/ReplicatedActorFixture.generated.h>

// 접속한 게임이 플레이어를 시작하는 시험이다(Docs/Design/GameNetworking 6.66·6.67절).
namespace rocks::net::test::net_client_start_tests_file {

using namespace net_game;
using namespace player;
using rocks::detail::ReceivedPlayTestAccess;
using world_fixture::ReplicatedActor;

namespace {

constexpr Guid Model{0x4e435354, 1};
constexpr Guid LateModel{0x4e435354, 2};

// 서버의 로그인과 같은 차례다. 서버에만 오는 것은 없다.
constexpr const char* StartCalls[] = {"controller.received", "game.joined", "pawn.controller",
                                      "pawn.restart",        "pawn.input",  "controller.new",
                                      "controller.changed"};

class JoinWatcher final : public GameInstanceSubsystem {
public:
    void OnPlayerJoined(GameInstance&, World& world, ObjectHandle controller) noexcept override {
        // 접속이 끝나고 연 World가 없앤 World의 주소를 다시 쓸 수 있다. 그 로그인은 적지 않는다.
        if (!world.HasAuthority()) {
            PlayLog::Note(world, "game.joined", controller);
        }
    }
};

const GameInstanceSubsystemType Watched[] = {
    NetInstanceSubsystem::Type(),
    MakeSubsystemType<GameInstanceSubsystem, JoinWatcher>("JoinWatcher")};

// 에셋을 읽지 않고 답만 한다.
struct FakePrefabs final : public NetPrefabSource {
    Result<SharedPtr<const PrefabArchetype>> Find(const Guid& prefab) noexcept override {
        return Result<SharedPtr<const PrefabArchetype>>::Failure(
            prefab == failed ? ErrorCode::NotFound : ErrorCode::NotReady);
    }

    PrefabWorld* Prefabs() const noexcept override {
        return nullptr;
    }

    // 이것만 쓸 수 없는 에셋이고 나머지는 읽는 중이다.
    Guid failed{};
};

// 접속한 엔진과, 시험이 서버 World에 하나씩 만드는 이 연결의 플레이어다. 서버는 Allow를 부를 때
// 플레이어를 시작시킨다.
struct Match {
    explicit Match(uint32 timeoutMs = 0) noexcept {
        PlayedController::notesJoins = true;
        game.table.game.subsystems = Watched;
        game.table.server.startPlayers = false;
        game.table.state.host.startTimeoutMs = timeoutMs;
        REQUIRE(game.table.Start());
        REQUIRE(Host().TryConnect(game.table.connect));
        REQUIRE(RunUntil([&]() noexcept {
            return game.world.link != 0 && Host().ClientReplication() != nullptr;
        }));
        detail::NetHostTestAccess::SetPrefabSource(Host(), prefabs);
    }

    ~Match() {
        PlayedController::notesJoins = false;
    }

    void Step() noexcept {
        if (game.world.link != 0) {
            const bool live =
                Server().HasActor(controller) && !Server().IsPendingDestroy(controller);
            game.world.server.replication->SyncPlayer(
                game.world.link, live ? controller : ObjectHandle{},
                live ? PawnOf(Server(), controller) : ObjectHandle{});
        }

        game.Step();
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

    // 지금까지 바뀐 것이 도착하고, 그것으로 할 일을 마칠 때까지다.
    void Settle() noexcept {
        Run(3);
        CHECK(RunUntil(
            [&]() noexcept { return game.world.server.Server().IsSettled(game.world.link); }));
        Run(3);
    }

    // 이 연결의 PlayerController를 만든다. 앞의 것이 있으면 이것이 새것이다.
    void Login(bool withState = true) noexcept {
        PlayedController::makesState = withState;
        auto made = Server().SpawnActor<PlayedController>();
        PlayedController::makesState = true;
        REQUIRE(made);
        controller = made.Value();
        ++serial;
        CHECK(Server().With<PlayerController>(controller, [this](PlayerController& value) noexcept {
            // 접속한 사람 대신 자신을 적는다. 비어 있지만 않으면 된다.
            value.SetRemotePlayer(controller);
            ReceivedPlayTestAccess::SetSerial(value, serial);
        }));
    }

    void Possess(ObjectHandle pawn) noexcept {
        CHECK(Server().With<Controller>(
            controller, [pawn](Controller& value) noexcept { CHECK(value.Possess(pawn)); }));
    }

    ObjectHandle SpawnPawn() noexcept {
        auto pawn = Server().SpawnActor<PlayedPawn>();
        CHECK(pawn);
        return pawn ? pawn.Value() : ObjectHandle{};
    }

    // 서버가 prefab에서 만들었다고 알리는 객체다.
    NetObjectId SpawnFrom(const Guid& prefab, TypeId type, bool owned = false) noexcept {
        ServerWorld& server = game.world.server;
        const ObjectHandle actor = server.SpawnDeferred(type, false);
        // 스스로 복제를 켜는 타입도 World의 복제가 아니라 시험이 등록한다.
        CHECK(server.SetReplicated(actor, false));
        CHECK(server.world->FinishSpawning(actor));
        Run(2);
        auto id = server.Server().Register(
            {.root = actor, .owner = owned ? game.world.link : 0, .origin = {.prefab = prefab}},
            {});
        CHECK(id);
        return id ? id.Value() : NetObjectId{};
    }

    void Allow(bool hasPlayerState = true) noexcept {
        game.table.server.session.ForEachPlayer([&](NetSessionPlayer& player) noexcept {
            CHECK(game.table.server.session.TryStartPlayer(player, hasPlayerState));
        });
    }

    bool HasStarted() noexcept {
        return Host().State() == NetHostState::Started;
    }

    // net.player가 하는 말이다.
    bool Says(StringView part) noexcept {
        text.Clear();
        CHECK(Host().DescribePlayers(0, text));
        return Has(text.View(), part);
    }

    template <class Function>
    auto WithPlayer(Function&& function) noexcept {
        return game.table.With([&](GameInstance& instance) noexcept {
            return instance.WithPlayer(instance.LocalPlayerAt(0), function);
        });
    }

    // 이쪽 사람이 이어진 PlayerController다.
    ObjectHandle Linked() noexcept {
        ObjectHandle linked;
        CHECK(WithPlayer([&](Player& value) noexcept { linked = value.PlayerControllerHandle(); }));
        return linked;
    }

    NetHost& Host() noexcept {
        return game.table.Host();
    }

    World& Here() noexcept {
        return *game.table.Current();
    }

    World& Server() noexcept {
        return *game.world.server.world;
    }

    // 접속한 World보다 오래 산다.
    FakePrefabs prefabs;
    Joined game;
    ObjectHandle controller;
    uint32 serial = 0;
    StringBuilder<1024> text{NetAllocator()};
};

} // namespace

// 셋이 다 있어야 시작한다: 서버의 경기, 이 연결의 PlayerController, 시작해도 된다는 서버의 말. 어느
// 차례로 와도 게임이 받는 알림은 같다.
TEST(NetClientStart_WaitsForAllThree) {
    enum Event : uint8 {
        Game,
        Player,
        Permission
    };
    constexpr Event Orders[][3] = {{Game, Player, Permission}, {Game, Permission, Player},
                                   {Player, Game, Permission}, {Player, Permission, Game},
                                   {Permission, Game, Player}, {Permission, Player, Game}};
    CHECK(StringView(NetHostStateName(NetHostState::Started)) == StringView("started"));
    for (const auto& order : Orders) {
        GameLogCounter logs(NetAllocator());
        Match match;
        PlayLog log(match.Here());
        for (const Event event : order) {
            CHECK((!match.HasStarted() && log.count == 0 && match.Linked().IsNull()));
            CHECK(match.Says("  not started yet; waits for "));
            if (event == Game) {
                CHECK(match.Says("the game state"));
                (void)match.game.SpawnGameState();
            } else if (event == Player) {
                CHECK(match.Says("the player controller"));
                match.Login();
                match.Possess(match.SpawnPawn());
            } else {
                CHECK(match.Says("the server to start this player"));
                match.Allow();
            }

            match.Settle();
        }

        CHECK((match.HasStarted() && log.Is(StartCalls)));
        CHECK(match.Linked() == match.game.Remote(match.controller));
        CHECK(!match.Says("not started yet"));
        const StateLog& states = match.game.table.log;
        CHECK(states.states[states.count - 1] == NetHostState::Started);
        CHECK((logs.errors == 0 && logs.warnings == 0));

        // 접속한 게임이 스스로 로그아웃하지는 못한다.
        ErrorCode refused = ErrorCode::None;
        CHECK(match.game.table.With([&](GameInstance& instance) noexcept {
            refused = instance.LogoutPlayer(instance.LocalPlayerAt(0)).Error();
        }));
        CHECK(refused == ErrorCode::PermissionDenied);
        match.Settle();
        CHECK((match.HasStarted() && log.count == 7));
    }
}

// PlayerState의 번호만 오고 객체가 오지 않았으면 기다린다. 서버가 없앴거나 없다고 했으면 기다리지
// 않는다.
TEST(NetClientStart_WaitsForThePlayerState) {
    enum class Then : uint8 {
        Arrives,
        Destroyed,
        NotPromised, // 서버가 시작시킬 때 없었다
        NeverMade
    };
    for (const Then then : {Then::Arrives, Then::Destroyed, Then::NotPromised, Then::NeverMade}) {
        Match match;
        ServerWorld& server = match.game.world.server;
        (void)match.game.SpawnGameState();
        match.Login(then != Then::NeverMade);
        const ObjectHandle state = StateOf(match.Server(), match.controller);
        CHECK(state.IsNull() == (then == Then::NeverMade));
        if (!state.IsNull()) {
            // 이 연결에는 보이지 않는다.
            REQUIRE(server.Configure(state, NetFilterKind::OwnerOnly, false));
            REQUIRE(server.SetOwner(state, ObjectHandle{}));
        }

        match.Settle();
        match.Allow(then != Then::NotPromised);
        match.Settle();
        const bool waits = then == Then::Arrives || then == Then::Destroyed;
        CHECK(match.HasStarted() != waits);
        CHECK(match.Says("waits for the player state\n") == waits);
        if (then == Then::Destroyed) {
            REQUIRE(match.Server().DestroyActor(state));
        } else if (!state.IsNull()) {
            REQUIRE(server.Configure(state, NetFilterKind::Always, false));
        }

        match.Settle();
        CHECK(match.HasStarted());
        // 시작한 뒤에 온 것도 이쪽 사람의 것이 된다.
        ObjectHandle mine;
        CHECK(match.WithPlayer([&](Player& value) noexcept {
            mine = rocks::detail::ReceivedPlayTestAccess::PlayerStateOf(value);
        }));
        CHECK(mine == match.game.Remote(state));
        CHECK(mine.IsNull() == (then == Then::Destroyed || then == Then::NeverMade));
    }
}

// 시작하라는 말이 왔을 때 에셋을 읽던 객체는 기다리고, 그 뒤에 온 것은 기다리지 않는다.
TEST(NetClientStart_WaitsForAssetsAlreadyLoading) {
    for (const bool destroyed : {false, true}) {
        Match match;
        (void)match.game.SpawnGameState();
        match.Login();
        const NetObjectId first = match.SpawnFrom(Model, ObjectTypeIdOf<ReplicatedActor>());
        match.Settle();
        match.Allow();
        match.Settle();
        CHECK(match.Says("waits for 1 whose assets are loading (ReplicatedActor)\n"));
        (void)match.SpawnFrom(LateModel, ObjectTypeIdOf<ReplicatedActor>());
        match.Settle();
        CHECK(!match.HasStarted());
        CHECK(match.Says("waits for 1 whose assets are loading (ReplicatedActor)\n"));
        if (destroyed) {
            match.game.world.server.Server().Unregister(first);
        } else {
            match.prefabs.failed = Model;
        }

        match.Settle();
        CHECK(match.HasStarted());
    }
}

// 시한이 지나면 에셋이 남았어도 시작한다. 그 밖의 것이 없으면 까닭을 알리고 떠난다.
TEST(NetClientStart_StopsWaitingInTime) {
    constexpr uint32 TimeoutMs = 1000;
    enum class Missing : uint8 {
        Assets,
        GameState,
        Controller
    };
    for (const Missing missing : {Missing::Assets, Missing::GameState, Missing::Controller}) {
        const bool assets = missing == Missing::Assets;
        GameLogCounter logs(NetAllocator());
        Match match(TimeoutMs);
        if (missing != Missing::GameState) {
            (void)match.game.SpawnGameState();
        }

        if (assets) {
            (void)match.SpawnFrom(Model, ObjectTypeIdOf<ReplicatedActor>());
        }

        if (missing != Missing::Controller) {
            match.Login();
        }

        match.Settle();
        // 시한은 서버가 시작시킨 때부터 센다.
        match.Run(2 * Second);
        CHECK(match.Host().State() == NetHostState::Syncing);
        match.Allow();
        match.Run(Second / 2);
        CHECK(match.Host().State() == NetHostState::Playing);
        CHECK((logs.warnings == 0 && logs.errors == 0));
        match.Run(Second);
        if (assets) {
            CHECK((match.HasStarted() && logs.warnings == 1 && logs.errors == 0));
            CHECK(Has(StringView(logs.last), "1 whose assets are loading (ReplicatedActor)"));
            continue;
        }

        REQUIRE(match.RunUntil(
            [&]() noexcept { return match.Host().State() == NetHostState::Offline; }));
        CHECK(logs.errors == 1);
        CHECK(Has(StringView(logs.last), missing == Missing::GameState
                                             ? "waiting for the game state"
                                             : "waiting for the player controller"));
        const NetHostEnd& end = match.Host().LastEnd();
        CHECK((end.reason == NetCloseReason::StartTimeout && !end.byServer && !end.beforeJoin));
        CHECK(match.game.table.server.leftReason == NetCloseReason::StartTimeout);
        CHECK(match.Here().Name() == StringView("Menu"));
    }
}

// 멈춘 시간은 시한에 들지 않는다. 기다리던 것이 오면 시작하고, 오지 않으면 남은 시간 뒤에 떠난다.
TEST(NetClientStart_StallsAreNotTheTimeout) {
    for (const bool comes : {true, false}) {
        Match match(1000);
        match.Login();
        match.Settle();
        match.Allow();
        match.Run(Second / 2);
        CHECK(match.Host().State() == NetHostState::Playing);
        match.game.table.network.Advance(uint64{30 * Second} * FrameNs);
        if (comes) {
            (void)match.game.SpawnGameState();
        }

        match.Run(10);
        CHECK(match.Host().State() == (comes ? NetHostState::Started : NetHostState::Playing));
        match.Run(Second / 2);
        CHECK(match.Host().State() == (comes ? NetHostState::Started : NetHostState::Offline));
    }
}

// 시한이 0이면 끝없이 기다리되, 무엇을 기다리는지 10초마다 남긴다.
TEST(NetClientStart_ReportsWhatItWaitsFor) {
    GameLogCounter logs(NetAllocator());
    logs.noteText = "waits for the game state; the player controller";
    Match match;
    match.Allow();
    match.Run(9 * Second);
    CHECK(logs.notes == 0);
    match.Run(2 * Second);
    CHECK(logs.notes == 1);
    match.Run(25 * Second);
    CHECK((logs.notes == 3 && match.Host().State() == NetHostState::Playing));
}

// 없으면 접속이 성립하지 않는 것을 만들지 못하면 바로 떠난다. 남의 것과 Pawn은 그 객체만 없다.
TEST(NetClientStart_LeavesWithoutWhatItNeeds) {
    struct Case {
        TypeId type;
        bool owned;
        // 비어 있으면 떠나지 않는다.
        const char* missing;
    };
    const Case cases[] = {{ObjectTypeIdOf<GameState>(), false, "The game state "},
                          {ObjectTypeIdOf<PlayedController>(), true, "The player controller "},
                          {ObjectTypeIdOf<PlayerState>(), true, "The player state "},
                          {ObjectTypeIdOf<PlayerState>(), false, nullptr},
                          {ObjectTypeIdOf<PlayedPawn>(), true, nullptr}};
    for (const Case& each : cases) {
        GameLogCounter logs(NetAllocator());
        Match match;
        match.prefabs.failed = Model;
        (void)match.SpawnFrom(Model, each.type, each.owned);
        match.Run(10);
        if (each.missing == nullptr) {
            CHECK((match.Host().State() == NetHostState::Syncing && logs.errors == 0));
            continue;
        }

        REQUIRE(match.RunUntil(
            [&]() noexcept { return match.Host().State() == NetHostState::Offline; }));
        CHECK(match.Host().LastEnd().reason == NetCloseReason::InternalError);
        CHECK(match.game.table.server.leftReason == NetCloseReason::InternalError);
        CHECK((logs.errors == 1 && Has(StringView(logs.last), each.missing)));
    }
}

// 이을 사람이 없는 게임은 들어갈 수 없다.
TEST(NetClientStart_NeedsALocalPlayer) {
    for (const bool started : {false, true}) {
        GameLogCounter logs(NetAllocator());
        Match match;
        (void)match.game.SpawnGameState();
        match.Login();
        if (started) {
            match.Allow();
        }

        match.Settle();
        CHECK(match.HasStarted() == started);
        CHECK(match.game.table.With([](GameInstance& instance) noexcept {
            CHECK(instance.RemoveLocalPlayer(instance.LocalPlayerAt(0)));
        }));
        if (!started) {
            match.Allow();
        }

        REQUIRE(match.RunUntil(
            [&]() noexcept { return match.Host().State() == NetHostState::Offline; }));
        CHECK(match.Host().LastEnd().reason == NetCloseReason::InternalError);
        CHECK((logs.errors == 1 && Has(StringView(logs.last), "no local player")));
    }
}

// 서버가 PlayerController를 다시 만들면 새것과 잇는다. 새것의 컴포넌트는 알림을 받지만 참가는
// 접속마다 한 번이다.
TEST(NetClientStart_FollowsRemadeControllers) {
    for (const bool started : {false, true}) {
        for (const bool newFirst : {false, true}) {
            Match match;
            PlayLog log(match.Here());
            (void)match.game.SpawnGameState();
            const ObjectHandle pawn = match.SpawnPawn();
            match.Login();
            match.Possess(pawn);
            if (started) {
                match.Allow();
            }

            match.Settle();
            CHECK((match.HasStarted() == started && log.count == (started ? 7u : 0u)));
            const ObjectHandle old = match.controller;
            const ObjectHandle oldHere = match.game.Remote(old);
            log.Clear();
            if (!newFirst) {
                REQUIRE(match.Server().DestroyActor(old));
                match.Settle();
                CHECK((!match.Here().HasActor(oldHere) && match.HasStarted() == started));
            }

            match.Login();
            if (newFirst) {
                match.Settle();
                REQUIRE(match.Server().DestroyActor(old));
            }

            match.Settle();
            match.Possess(pawn);
            if (!started) {
                match.Allow();
            }

            match.Settle();
            const ObjectHandle mine = match.game.Remote(match.controller);
            CHECK((match.HasStarted() && !mine.IsNull() && match.Linked() == mine));
            CHECK(PawnOf(match.Here(), mine) == match.game.Remote(pawn));
            CHECK(log.Count("controller.received") == 1);
            CHECK(log.Count("game.joined") == (started ? 0u : 1u));
            CHECK(log.Count("pawn.input") == 1);
        }
    }
}

// 시작한 뒤에 서버가 PlayerController를 없애면 접속은 이어지고, 새것이 올 때까지 그렇다고 알린다.
TEST(NetClientStart_ReportsALostController) {
    GameLogCounter logs(NetAllocator());
    logs.expectedText = "The player controller has been gone for ";
    Match match;
    (void)match.game.SpawnGameState();
    match.Login();
    match.Allow();
    match.Settle();
    REQUIRE((match.HasStarted() && !match.Says("is gone")));
    REQUIRE(match.Server().DestroyActor(match.controller));
    match.Settle();
    CHECK(match.Says("  the player controller is gone; waits for a new one\n"));
    match.Run(9 * Second);
    CHECK((logs.expected == 0 && logs.warnings == 0));
    match.Run(2 * Second);
    CHECK((logs.expected == 1 && logs.warnings == 0 && match.HasStarted()));

    match.Login();
    match.Settle();
    CHECK(match.Linked() == match.game.Remote(match.controller));
    CHECK(!match.Says("is gone"));
    match.Run(12 * Second);
    CHECK((logs.expected == 1 && logs.warnings == 0 && logs.errors == 0));
}

// 참가를 알리는 동안 게임이 접속을 끊거나 다른 World를 열어도 된다.
TEST(NetClientStart_GamesMayLeaveWhileJoining) {
    for (const bool travels : {false, true}) {
        GameLogCounter logs(NetAllocator());
        Match match;
        struct Leave {
            Match& match;
            bool travels;
        } leave{match, travels};
        PlayLog log(match.Here());
        log.user = &leave;
        log.react = [](World&, const PlayCall& call, void* user) noexcept {
            auto& self = *static_cast<Leave*>(user);
            if (!(StringView(call.hook) == StringView("game.joined"))) {
                return;
            }

            if (self.travels) {
                CHECK(self.match.game.table.Open("Harbor"));
            } else {
                self.match.Host().Disconnect();
            }
        };
        (void)match.game.SpawnGameState();
        match.Login();
        match.Allow();
        REQUIRE(match.RunUntil(
            [&]() noexcept { return match.Host().State() == NetHostState::Offline; }));
        CHECK(log.Count("game.joined") == 1);
        CHECK(match.Host().LastEnd().reason == NetCloseReason::Quit);
        CHECK(match.Here().Name() == StringView(travels ? "Harbor" : "Menu"));
        CHECK((logs.errors == 0 && logs.warnings == 0));
    }
}

// 이 플레이어 둘레를 다 읽었다고 알릴 때다: 경기가 시작했고, PlayerController가 왔고, 읽을 것이
// 남지 않았다. 한 번 알리면 되돌리지 않는다.
TEST(NetClientStart_ReadyFollowsTheLoads) {
    struct Loads {
        static bool Ask(void* owner, World&, StringBuilderBase* waiting) noexcept {
            const Loads& self = *static_cast<const Loads*>(owner);
            if (!self.settled && waiting != nullptr) {
                waiting->Append("cell North");
            }

            return self.settled;
        }

        bool settled = true;
    } loads;
    Match match;
    const auto ready = [&]() noexcept {
        return match.game.world.server.Server().Levels().IsReady(match.game.world.link);
    };
    REQUIRE(match.Here().AddLoadQuery(&Loads::Ask, &loads));
    match.Settle();
    CHECK(!ready());
    match.Login();
    const Vec3d origin(1200.0, -300.0, 50.0);
    CHECK(match.Server().With<PlayerController>(
        match.controller,
        [&](PlayerController& value) noexcept { CHECK(value.SetStreamingOrigin(origin)); }));
    match.Settle();
    CHECK(!ready());

    // Pawn이 없어도, 사람과 이어지기 전에도 서버가 정한 자리의 둘레를 읽는다.
    Array<StreamingSource> sources(NetAllocator());
    REQUIRE(match.Here().CollectStreamingSources(sources));
    REQUIRE(sources.Size() == 1);
    CHECK((sources[0].location.x == origin.x && sources[0].location.y == origin.y &&
           sources[0].location.z == origin.z));

    loads.settled = false;
    (void)match.game.SpawnGameState();
    match.Settle();
    CHECK((match.Here().State() == WorldState::Playing && !ready()));
    CHECK(match.Says("waits for cell North; the server to start this player\n"));
    loads.settled = true;
    match.Settle();
    CHECK(ready());
    loads.settled = false;
    match.Settle();
    CHECK(ready());
}

} // namespace rocks::net::test::net_client_start_tests_file
