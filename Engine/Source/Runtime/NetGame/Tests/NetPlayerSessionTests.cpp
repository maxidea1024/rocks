#include "NetHostTextTestSupport.h"
#include "NetPlayerTestSupport.h"
#include "NetWorldSessionTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/Private/ReceivedPlayTestAccess.h>
#include <World/ActorRegeneration.h>

// 접속한 사람의 GameState·PlayerState·PlayerController·Pawn이 클라이언트에 어떻게 보이는지 실제
// 로그인으로 본다(Docs/Design/GameNetworking 6.62–6.66절).
namespace rocks::net::test::net_player_session_tests_file {

using namespace net_game;
using namespace player;
using rocks::detail::ReceivedPlayTestAccess;

namespace {

// 접속하는 차례대로 정한 계정으로 확인한다.
struct SeatAuth final : public NetAuthProvider {
    void BeginVerify(uint64 request, Span<const uint8>, const NetAuthContext&,
                     NetAuthSink& sink) noexcept override {
        static constexpr StringView Accounts[] = {"acct-1", "acct-2"};
        static constexpr StringView Names[] = {"One", "Two"};
        NetAuthResult result;
        CHECK(result.account.TryAssign(Accounts[seat]));
        CHECK(result.displayName.TryAssign(Names[seat]));
        sink.OnVerified(request, Result<NetAuthResult>::Success(Move(result)));
    }

    uint32 seat = 0;
};

// 서버 엔진 하나와, 받은 상태를 실제로 읽는 클라이언트 둘이다.
struct Lobby {
    Lobby() noexcept : table(NetMode::DedicatedServer) {
        table.state.host.auth = &auth;
        REQUIRE(table.Start());
    }

    void Step() noexcept {
        table.Step();
        for (PeerWorld* view : views) {
            if (view != nullptr) {
                view->client.Frame();
                view->client.receiver->Settle(nullptr, view->client.nowNs);
            }
        }
    }

    // seat의 계정으로 peer 자리에 접속한다.
    void Join(uint32 peer, uint32 seat, PeerWorld& view) noexcept {
        auth.seat = seat;
        views[peer] = &view;
        table.peers[peer].state = &view;
        (void)table.Join(peer);
        for (uint32 frame = 0; frame < 3 * Second && table.peers[peer].started == 0; ++frame) {
            Step();
        }

        REQUIRE(table.peers[peer].started == 1);
        Settle();
    }

    // 바뀐 것이 모두 도착할 때까지 돈다.
    void Settle() noexcept {
        Step();
        bool settled = false;
        for (uint32 frame = 0; frame < 5 * Second && !settled; ++frame) {
            Step();
            settled = true;
            for (uint32 index = 0; index < table.Host().PlayerCount(); ++index) {
                settled =
                    settled && table.Host().ServerReplication()->IsSettled(LinkAt(table, index));
            }
        }

        CHECK(settled);
        Step();
    }

    World& Server() noexcept {
        return *table.Current();
    }

    ObjectHandle GameStateThere() noexcept {
        return Server().GetSubsystem<GameplayWorldSubsystem>()->GameStateHandle();
    }

    ObjectHandle Remote(PeerWorld& view, ObjectHandle actor) noexcept {
        return view.client.Find(table.Host().ServerReplication()->Find(actor));
    }

    SeatAuth auth;
    Table table;
    PeerWorld* views[3] = {};
};

GameplayWorldSubsystem& GameplayOf(PeerWorld& view) noexcept {
    return *view.client.world->GetSubsystem<GameplayWorldSubsystem>();
}

bool Lists(World& world, ObjectHandle gameState, ObjectHandle state) noexcept {
    return Read<GameState>(world, gameState, [state](GameState& value) noexcept {
        bool found = false;
        for (const ObjectHandle listed : value.PlayerStates()) {
            found = found || listed == state;
        }

        return found;
    });
}

// 이 플레이어의 넷이 서버와 똑같이 이어졌는지다.
bool IsLinked(Lobby& lobby, PeerWorld& view, ObjectHandle controller) noexcept {
    World& there = lobby.Server();
    World& here = *view.client.world;
    const ObjectHandle mine = GameplayOf(view).ReceivedPlayerController();
    const ObjectHandle pawn = PawnOf(there, controller);
    const ObjectHandle state = lobby.Remote(view, StateOf(there, controller));
    const ObjectHandle body = lobby.Remote(view, pawn);
    if (mine.IsNull() || state.IsNull() || body.IsNull()) {
        return false;
    }

    return mine == lobby.Remote(view, controller) && PawnOf(here, mine) == body &&
           StateOf(here, mine) == state && ControllerOf(here, body) == mine &&
           PawnStateOf(here, body) == state && StatePawnOf(here, state) == body &&
           Lists(here, lobby.Remote(view, lobby.GameStateThere()), state);
}

struct Swap {
    ObjectHandle from;
    ObjectHandle to;

    static ObjectHandle Map(void* user, ObjectHandle old) noexcept {
        const Swap& self = *static_cast<const Swap*>(user);
        return old == self.from ? self.to : old;
    }
};

// 클래스를 다시 불러온 것처럼 같은 형식의 새 Actor로 바꾼다.
ObjectHandle Regenerate(Lobby& lobby, ObjectHandle actor) noexcept {
    World& world = lobby.Server();
    ActorRegenerationRecord record(lobby.table.allocator);
    CHECK(world.CaptureActorRegeneration(actor, record));
    CHECK(world.EndActorsForRegeneration(Span<const ObjectHandle>(&actor, 1)));
    auto fresh = world.SpawnActorForRegeneration(record.type, record);
    CHECK(fresh);
    if (!fresh) {
        return {};
    }

    Swap swap{actor, fresh.Value()};
    CHECK(world.RestoreActorRegeneration(fresh.Value(), record, &Swap::Map, &swap));
    CHECK(world.RemapRegeneratedHandles(&Swap::Map, &swap));
    CHECK(world.FinishSpawning(fresh.Value()));
    world.ReleaseRegenerationSlot(actor);
    return fresh.Value();
}

void BeginHere(PeerWorld& view) noexcept {
    const ObjectHandle mine = GameplayOf(view).ReceivedPlayerController();
    REQUIRE(!mine.IsNull());
    CHECK(view.client.world->With<PlayerController>(mine, [mine](PlayerController& value) noexcept {
        value.SetPlayer(mine, nullptr, 0);
        ReceivedPlayTestAccess::Begin(value);
    }));
}

struct Facts {
    String name{NetAllocator()};
    String account{NetAllocator()};
    int32 id = -1;
    bool spectator = false;
    bool bot = false;
    bool inactive = false;
};

Facts FactsOf(World& world, ObjectHandle state) noexcept {
    Facts facts;
    CHECK(world.With<PlayerState>(state, [&](PlayerState& value) noexcept {
        CHECK(facts.name.TryAssign(value.PlayerName()));
        CHECK(facts.account.TryAssign(value.AccountId()));
        facts.id = value.PlayerId();
        facts.spectator = value.IsSpectator();
        facts.bot = value.IsBot();
        facts.inactive = value.IsInactive();
    }));
    return facts;
}

} // namespace

// 서로의 Pawn과 PlayerState를 본다. PlayerController는 자기 것만 있고, 계정은 본인만 안다.
TEST(NetPlayerSession_PlayersSeeEachOther) {
    PeerWorld views[] = {PeerWorld(PlayerSubsystems()), PeerWorld(PlayerSubsystems())};
    Lobby lobby;
    lobby.Join(0, 0, views[0]);
    lobby.Join(1, 1, views[1]);
    const ObjectHandle controllers[] = {ControllerAt(lobby.table, 0), ControllerAt(lobby.table, 1)};
    const ObjectHandle match = lobby.GameStateThere();
    for (uint32 index = 0; index < 2; ++index) {
        PeerWorld& view = views[index];
        World& here = *view.client.world;
        CHECK(IsLinked(lobby, view, controllers[index]));
        CHECK(GameplayOf(view).Controllers().Size() == 1);
        CHECK(GameplayOf(view).GameStateHandle() == lobby.Remote(view, match));
        CHECK(Read<GameState>(here, lobby.Remote(view, match), [](GameState& value) noexcept {
            return value.DirectorType() == ObjectTypeIdOf<NetTestDirector>() &&
                   value.HasBegunPlay() && value.PlayerStates().Size() == 2;
        }));
        for (uint32 other = 0; other < 2; ++other) {
            const ObjectHandle there = StateOf(lobby.Server(), controllers[other]);
            const Facts truth = FactsOf(lobby.Server(), there);
            const Facts seen = FactsOf(here, lobby.Remote(view, there));
            CHECK((truth.id > 0 && seen.id == truth.id));
            CHECK((seen.name.View() == truth.name.View() && !seen.name.IsEmpty()));
            CHECK(!truth.account.IsEmpty());
            CHECK(seen.account.View() == (other == index ? truth.account.View() : StringView()));
            const ObjectHandle body =
                lobby.Remote(view, PawnOf(lobby.Server(), controllers[other]));
            REQUIRE(!body.IsNull());
            CHECK(PawnStateOf(here, body) == lobby.Remote(view, there));
        }
    }

    // 게임 중에 바꾼 것도 간다. 너무 긴 이름은 서버가 받지 않는다.
    const ObjectHandle first = StateOf(lobby.Server(), controllers[0]);
    CHECK(lobby.Server().With<PlayerState>(first, [](PlayerState& value) noexcept {
        value.SetIsBot(true);
        value.SetIsSpectator(true);
        CHECK(value.SetPlayerName("Renamed"));
        char text[PlayerState::MaxNameBytes + 1];
        for (char& letter : text) {
            letter = 'n';
        }

        const StringView tooLong(text, sizeof(text));
        CHECK(value.SetPlayerName(tooLong).Error() == ErrorCode::InvalidArgument);
        CHECK(value.PlayerName() == StringView("Renamed"));
    }));
    lobby.Settle();
    for (PeerWorld& view : views) {
        const Facts seen = FactsOf(*view.client.world, lobby.Remote(view, first));
        CHECK((seen.bot && seen.spectator && seen.name.View() == StringView("Renamed")));
    }

    CHECK((lobby.table.peers[0].closed == 0 && lobby.table.peers[1].closed == 0));
}

// 나간 사람의 PlayerState는 목록에서 빠지고, 다시 들어오면 같은 객체로 돌아온다.
TEST(NetPlayerSession_AReturningPlayerKeepsItsState) {
    PeerWorld stays(PlayerSubsystems());
    PeerWorld leaves(PlayerSubsystems());
    PeerWorld returns(PlayerSubsystems());
    Lobby lobby;
    lobby.Join(0, 0, stays);
    lobby.Join(1, 1, leaves);
    World& here = *stays.client.world;
    const ObjectHandle match = lobby.Remote(stays, lobby.GameStateThere());
    const ObjectHandle there = StateOf(lobby.Server(), ControllerAt(lobby.table, 1));
    const ObjectHandle state = lobby.Remote(stays, there);
    REQUIRE(!state.IsNull());
    CHECK(Lists(here, match, state));

    lobby.table.peers[1].session.Disconnect();
    for (uint32 frame = 0; frame < 3 * Second && lobby.table.Host().PlayerCount() == 2; ++frame) {
        lobby.Step();
    }

    lobby.views[1] = nullptr;
    lobby.Settle();
    REQUIRE((lobby.table.Host().PlayerCount() == 1 && stays.client.IsLive(state)));
    CHECK((FactsOf(here, state).inactive && !Lists(here, match, state)));
    CHECK(StatePawnOf(here, state).IsNull());

    lobby.Join(2, 1, returns);
    const ObjectHandle back = ControllerAt(lobby.table, 1);
    REQUIRE(StateOf(lobby.Server(), back) == there);
    CHECK((stays.client.IsLive(state) && lobby.Remote(stays, there) == state));
    CHECK((!FactsOf(here, state).inactive && Lists(here, match, state)));
    CHECK(StatePawnOf(here, state) == lobby.Remote(stays, PawnOf(lobby.Server(), back)));
    CHECK(IsLinked(lobby, returns, back));
    CHECK(FactsOf(*returns.client.world, lobby.Remote(returns, there)).account.View() ==
          StringView("acct-2"));
}

// 서버가 넷 가운데 어느 것을 다시 만들어도 클라이언트는 새것으로 이어진다.
TEST(NetPlayerSession_ServerRegenerationsAreFollowed) {
    for (const bool begun : {false, true}) {
        PeerWorld view(PlayerSubsystems());
        Lobby lobby;
        lobby.Join(0, 0, view);
        World& here = *view.client.world;
        if (begun) {
            BeginHere(view);
        }

        const Facts before =
            FactsOf(lobby.Server(), StateOf(lobby.Server(), ControllerAt(lobby.table, 0)));
        for (uint32 target = 0; target < 4; ++target) {
            const ObjectHandle controller = ControllerAt(lobby.table, 0);
            const ObjectHandle actors[] = {controller, StateOf(lobby.Server(), controller),
                                           PawnOf(lobby.Server(), controller),
                                           lobby.GameStateThere()};
            const ObjectHandle old = lobby.Remote(view, actors[target]);
            REQUIRE(!old.IsNull());
            const ObjectHandle fresh = Regenerate(lobby, actors[target]);
            REQUIRE(!fresh.IsNull());
            lobby.Settle();
            CHECK(!view.client.IsLive(old));
            const ObjectHandle now = ControllerAt(lobby.table, 0);
            CHECK(now == (target == 0 ? fresh : controller));
            CHECK(GameplayOf(view).ReceivedPlayerController() == lobby.Remote(view, now));
            if (begun && target == 0) {
                // f2에서는 NetHost가 새것을 잇는다.
                BeginHere(view);
            }

            if (target == 0 || target == 2) {
                // PlayerController나 Pawn을 다시 만들면 조종은 풀린 채다(EngineRuntime 41.6절).
                const ObjectHandle pawn = target == 2 ? fresh : actors[2];
                CHECK(PawnOf(lobby.Server(), now).IsNull());
                CHECK(ControllerOf(here, lobby.Remote(view, pawn)).IsNull());
                CHECK(lobby.Server().With<Controller>(
                    now, [pawn](Controller& value) noexcept { CHECK(value.Possess(pawn)); }));
                lobby.Settle();
            }

            CHECK(IsLinked(lobby, view, now));
            CHECK(GameplayOf(view).Controllers().Size() == 1);
            const Facts seen = FactsOf(here, lobby.Remote(view, StateOf(lobby.Server(), now)));
            CHECK((seen.id == before.id && seen.name.View() == before.name.View()));
            CHECK(seen.account.View() == before.account.View());
            CHECK(Read<GameState>(
                here, GameplayOf(view).GameStateHandle(), [](GameState& value) noexcept {
                    return value.HasBegunPlay() && value.PlayerStates().Size() == 1;
                }));
            const ObjectHandle body = lobby.Remote(view, PawnOf(lobby.Server(), now));
            CHECK(InputOf(here, body).IsNull() != begun);
        }

        CHECK(lobby.table.peers[0].closed == 0);
    }
}

// 경기 시작은 이쪽 World가 스스로 세운다. 서버가 GameState를 다시 만들거나 나중에 시작해도 붙은
// 컴포넌트가 한 번 받는다.
TEST(NetPlayerSession_TheMatchStartsOncePerGameState) {
    Joined game;
    World& there = *game.world.server.world;
    const auto spawn = [&](bool begun) noexcept {
        auto made = there.SpawnActorDeferred(ObjectTypeIdOf<GameState>(), {});
        CHECK(made);
        CHECK(there.With<GameState>(made.Value(), [begun](GameState& value) noexcept {
            ReceivedPlayTestAccess::SetHasBegunPlay(value, begun);
        }));
        CHECK(there.FinishSpawning(made.Value()));
        return made.Value();
    };
    const auto started = [](World& here, ObjectHandle state) noexcept {
        return Read<GameState>(here, state,
                               [](GameState& value) noexcept { return value.HasMatchStarted(); });
    };
    const auto calls = [](World& here, ObjectHandle counter) noexcept {
        return Read<StartCounter>(here, counter,
                                  [](StartCounter& value) noexcept { return value.started; });
    };

    const ObjectHandle first = spawn(true);
    game.Join();
    REQUIRE((game.Settle() && game.RunUntil([&]() noexcept {
        World* world = game.table.Current();
        return world != nullptr && world->State() == WorldState::Playing;
    })));
    World& here = *game.table.Current();
    CHECK(started(here, game.Remote(first)));
    REQUIRE(there.DestroyActor(first));
    REQUIRE(game.Settle());

    // World가 시작한 뒤에 온 것은 바로 시작한 것이고, 뒤에 붙은 컴포넌트도 한 번 받는다.
    const ObjectHandle second = spawn(true);
    REQUIRE(game.Settle());
    CHECK(started(here, game.Remote(second)));
    const auto attach = [&](ObjectHandle state) noexcept {
        auto made = here.AddComponent<StartCounter>(game.Remote(state));
        CHECK(made);
        game.Step();
        return made ? made.Value() : ObjectHandle{};
    };
    CHECK(calls(here, attach(second)) == 1);
    REQUIRE(there.DestroyActor(second));
    REQUIRE(game.Settle());

    // 아직 시작하지 않은 것이 나중에 시작한다.
    const ObjectHandle third = spawn(false);
    REQUIRE(game.Settle());
    CHECK(!started(here, game.Remote(third)));
    const ObjectHandle counter = attach(third);
    CHECK(calls(here, counter) == 0);
    CHECK(there.With<GameState>(third, [](GameState& value) noexcept {
        ReceivedPlayTestAccess::SetHasBegunPlay(value, true);
    }));
    MarkField(there, third, "hasBegunPlay_");
    REQUIRE(game.Settle());
    game.Step();
    CHECK((started(here, game.Remote(third)) && calls(here, counter) == 1));
}

// 서버의 net.player는 접속자마다 넷을 적는다. 계정은 적지 않는다.
TEST(NetPlayerSession_TheServerDescribesItsPlayers) {
    PeerWorld views[] = {PeerWorld(PlayerSubsystems()), PeerWorld(PlayerSubsystems())};
    Lobby lobby;
    lobby.Join(0, 0, views[0]);
    lobby.Join(1, 1, views[1]);
    uint32 connections[2] = {};
    for (uint32 index = 0; index < 2; ++index) {
        lobby.table.WithNetPlayer(
            index, [&](NetPlayer& player) noexcept { connections[index] = player.ConnectionId(); });
    }

    NetHost& host = lobby.table.Host();
    StringBuilder<1024> text(NetAllocator());
    REQUIRE(host.DescribePlayers(0, text));
    CHECK((Has(text.View(), "\"One\", id ") && Has(text.View(), "\"Two\", id ")));
    CHECK((Has(text.View(), ", number 1\n") && Has(text.View(), ", possessed 1 times\n")));
    CHECK(Has(text.View(), ", 2 players, the server has begun play, started here\n"));
    CHECK((!Has(text.View(), "acct-") && !Has(text.View(), "none")));

    text.Clear();
    REQUIRE(host.DescribePlayers(connections[1], text));
    CHECK((!Has(text.View(), "\"One\"") && Has(text.View(), "\"Two\", id ")));
    text.Clear();
    REQUIRE(host.DescribePlayers(9999, text));
    CHECK(Has(text.View(), "connection 9999 does not receive this world"));
}

// 클라이언트의 net.player는 어느 단계에서 멈췄는지 보인다.
TEST(NetPlayerSession_TheClientDescribesItsPlayer) {
    Joined game;
    StringBuilder<1024> text(NetAllocator());
    const auto describe = [&](uint32 connection = 0) noexcept {
        text.Clear();
        CHECK(game.table.Host().DescribePlayers(connection, text));
        return text.View();
    };
    REQUIRE(game.table.Start());
    CHECK(Has(describe(), "no replicated world is open"));
    REQUIRE(game.table.Host().TryConnect(game.table.connect));
    REQUIRE(game.RunUntil([&]() noexcept {
        return game.table.Host().State() == NetHostState::Playing && game.world.link != 0;
    }));
    REQUIRE(game.Settle());
    CHECK(Has(describe(), "this player\n  controller none\ngame state none\n"));
    CHECK(Has(describe(3), "only the server knows about connections"));

    World& there = *game.world.server.world;
    auto controller = there.SpawnActor<PlayedController>();
    auto pawn = there.SpawnActor<PlayedPawn>();
    REQUIRE((controller && pawn));
    CHECK(there.With<PlayerController>(controller.Value(), [&](PlayerController& value) noexcept {
        value.SetRemotePlayer(controller.Value());
        ReceivedPlayTestAccess::SetSerial(value, 4);
        CHECK(value.Possess(pawn.Value()));
    }));
    const auto sync = [&]() noexcept {
        for (uint32 frame = 0; frame < 3; ++frame) {
            game.Step();
            game.world.server.replication->SyncPlayer(game.world.link, controller.Value(),
                                                      pawn.Value());
        }

        CHECK(game.Settle());
        game.Step();
    };
    sync();
    const ObjectHandle body = game.Remote(pawn.Value());
    REQUIRE((!body.IsNull() && !game.Remote(controller.Value()).IsNull()));
    CHECK((Has(describe(), ", number 4\n") && Has(describe(), ", possessed 1 times\n")));
    CHECK(Has(describe(), "  the player has not started here; the game knows no pawn\n"));
    CHECK(!Has(describe(), "linked to"));

    REQUIRE(game.table.Current()->DestroyActor(body));
    game.Step();
    CHECK(Has(describe(), "  linked to none, not to the pawn the server named\n"));
}

} // namespace rocks::net::test::net_player_session_tests_file
