#include "NetPlayerTestSupport.h"

#include <Base/InitializerList.h>
#include <Gameplay/Private/ReceivedPlayTestAccess.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <string.h>

// 클라이언트가 받은 조종을 잇고 게임에 알리는 시험이다(Docs/Design/GameNetworking 6.65절).
namespace rocks::net::test::net_possession_tests_file {

using namespace player;
using rocks::detail::ReceivedPlayTestAccess;

namespace {

// 처음 잡은 Pawn에 오는 알림이다.
constexpr const char* TakeCalls[] = {"pawn.controller", "pawn.restart", "pawn.input",
                                     "controller.new", "controller.changed"};
constexpr const char* ReleaseCalls[] = {"pawn.controller", "controller.new", "controller.changed"};
constexpr const char* MoveCalls[] = {"pawn.controller", "controller.new",    "controller.changed",
                                     "pawn.controller", "pawn.restart",      "pawn.input",
                                     "controller.new",  "controller.changed"};
// 같은 Pawn을 다시 잡으면 조종하는 Pawn이 바뀌었다는 알림은 놓을 때만 온다.
constexpr const char* AgainCalls[] = {"pawn.controller", "controller.new", "controller.changed",
                                      "pawn.controller", "pawn.restart",   "pawn.input"};

// 서버에만 오는 것이다.
bool IsAuthorityCall(const PlayCall& call) noexcept {
    return strcmp(call.hook, "pawn.possessed") == 0 || strcmp(call.hook, "pawn.unpossessed") == 0;
}

// 두 쪽의 게임이 같은 알림을 같은 차례와 인자로 받았는지다. 가리키는 것이 모두 살아 있을 때 쓴다.
bool SameCalls(PlayerLink& game, const PlayLog& there, const PlayLog& here) noexcept {
    uint32 at = 0;
    for (uint32 index = 0; index < there.count; ++index) {
        const PlayCall& theirs = there.calls[index];
        if (IsAuthorityCall(theirs)) {
            continue;
        }

        const PlayCall& ours = here.calls[at];
        if (at == here.count || strcmp(theirs.hook, ours.hook) != 0 ||
            game.Remote(theirs.self) != ours.self || game.Remote(theirs.first) != ours.first ||
            game.Remote(theirs.second) != ours.second) {
            return false;
        }

        ++at;
    }

    return at == here.count;
}

ObjectHandle SpawnGameState(PlayerLink& game) noexcept {
    auto made = game.Server().SpawnActor<GameState>();
    CHECK(made);
    return made ? made.Value() : ObjectHandle{};
}

// 이쪽 GameState의 목록에 이것 하나만 있는지다.
bool ListsOnly(World& world, ObjectHandle gameState, ObjectHandle state) noexcept {
    return Read<GameState>(world, gameState, [state](GameState& value) noexcept {
        return value.PlayerStates().Size() == 1 && value.PlayerStates()[0] == state;
    });
}

// order의 차례를 다음 것으로 바꾼다. 마지막이면 거짓이다.
bool NextOrder(uint32 (&order)[4]) noexcept {
    uint32 pivot = 3;
    while (pivot > 0 && order[pivot - 1] >= order[pivot]) {
        --pivot;
    }

    if (pivot == 0) {
        return false;
    }

    uint32 with = 3;
    while (order[with] <= order[pivot - 1]) {
        --with;
    }

    const uint32 held = order[pivot - 1];
    order[pivot - 1] = order[with];
    order[with] = held;
    for (uint32 low = pivot, high = 3; low < high; ++low, --high) {
        const uint32 swapped = order[low];
        order[low] = order[high];
        order[high] = swapped;
    }

    return true;
}

} // namespace

// 넷이 어느 차례로 오든, 한 번에 오든 나누어 오든 똑같이 이어지고 알림도 한 벌이다. 받은 owner와
// inactive를 이쪽이 덮지 않는다.
TEST(NetPossession_LinksInEveryArrivalOrder) {
    PlayerLink game;
    const ObjectHandle match = SpawnGameState(game);
    PlayLog log(game.Client());
    for (const bool together : {true, false}) {
        // 이쪽 사람과 이은 것이 PlayerController가 온 바로 뒤인지, 다 온 뒤인지다.
        for (const bool early : {true, false}) {
            uint32 order[4] = {0, 1, 2, 3};
            do {
                const ObjectHandle controller = game.Login();
                const ObjectHandle pawn = game.SpawnPawn();
                game.Possess(controller, pawn);
                const ObjectHandle state = StateOf(game.Server(), controller);
                const ObjectHandle actors[4] = {controller, state, pawn, match};
                for (const ObjectHandle actor : actors) {
                    REQUIRE(game.link.server.SetReplicated(actor, false));
                }

                game.Settle();
                for (const ObjectHandle actor : actors) {
                    REQUIRE(game.Remote(actor).IsNull());
                }

                log.Clear();
                bool begun = false;
                for (const uint32 index : order) {
                    REQUIRE(game.link.server.SetReplicated(actors[index], true));
                    if (!together) {
                        game.Settle();
                        if (early && !begun && !game.Mine().IsNull()) {
                            game.Begin();
                            begun = true;
                        }
                    }
                }

                game.Settle();
                CHECK(game.IsLinked(pawn));
                const ObjectHandle here = game.Remote(state);
                CHECK(ListsOnly(game.Client(), game.Remote(match), here));
                CHECK(Read<PlayerState>(game.Client(), here, [&](PlayerState& value) noexcept {
                    return value.Owner() == game.Remote(controller) && !value.IsInactive();
                }));
                if (!begun) {
                    CHECK(log.count == 0);
                    game.Begin();
                }

                CHECK(log.Is(TakeCalls));
                REQUIRE(
                    (game.Server().DestroyActor(pawn) && game.Server().DestroyActor(controller)));
                game.Settle();
                CHECK(game.Mine().IsNull());
            } while (NextOrder(order));
        }
    }
}

// World가 시작하기 전에도 잇는다. 알리는 것은 이쪽 사람과 이은 뒤다.
TEST(NetPossession_LinksBeforeTheWorldStarts) {
    PlayerLink game(false);
    PlayLog log(game.Client());
    const ObjectHandle match = SpawnGameState(game);
    const ObjectHandle controller = game.Login();
    const ObjectHandle pawn = game.SpawnPawn();
    game.Possess(controller, pawn);
    game.Settle();
    CHECK((game.IsLinked(pawn) && log.count == 0));
    CHECK(ListsOnly(game.Client(), game.Remote(match),
                    game.Remote(StateOf(game.Server(), controller))));
    REQUIRE(game.Client().BeginPlay());
    CHECK(log.count == 0);
    game.Begin();
    CHECK((log.Is(TakeCalls) && game.IsLinked(pawn)));
}

// 게임이 받는 알림이 서버(단독 실행과 같은 길)와 차례도 인자도 같다. 권한 쪽 알림만 없다.
TEST(NetPossession_CallsMatchTheServer) {
    PlayerLink game;
    const ObjectHandle controller = game.Login();
    game.Settle();
    game.Begin();
    PlayLog there(game.Server());
    PlayLog here(game.Client());
    const ObjectHandle first = game.SpawnPawn();
    const ObjectHandle second = game.SpawnPawn();
    const ObjectHandle steps[] = {first, second, second, {}, first, {}};
    for (const ObjectHandle pawn : steps) {
        there.Clear();
        here.Clear();
        game.Possess(controller, pawn);
        game.Settle();
        CHECK(there.count != 0);
        CHECK(SameCalls(game, there, here));
        CHECK(game.IsLinked(pawn));
        const ObjectHandle mine = game.Mine();
        CHECK(PhaseOf(game.Client(), mine) == PhaseOf(game.Server(), controller));
        CHECK(ViewTargetOf(game.Client(), mine) ==
              game.Remote(ViewTargetOf(game.Server(), controller)));
        for (const ObjectHandle body : {first, second}) {
            CHECK(InputOf(game.Client(), game.Remote(body)).IsNull() == (body != pawn));
        }
    }
}

// 게임 중에 다시 태어난 Pawn은 시작하기 전에 조종을 안다. 서버도 그렇다.
TEST(NetPossession_ARespawnIsToldBeforeItStarts) {
    PlayerLink game;
    const ObjectHandle controller = game.Login();
    game.Settle();
    game.Begin();
    for (const bool together : {true, false}) {
        PlayLog log(game.Client());
        log.starts = true;
        const ObjectHandle pawn = game.SpawnPawn();
        if (!together) {
            game.Settle();
        }

        game.Possess(controller, pawn);
        game.Settle();
        CHECK((log.Count("pawn.start") == 1 && log.Count("pawn.restart") == 1));
        const bool startedFirst = log.count != 0 && strcmp(log.calls[0].hook, "pawn.start") == 0;
        CHECK(startedFirst == !together);
        game.Possess(controller, {});
        game.Settle();
    }
}

// 같은 Pawn을 놓았다 다시 잡은 것은 값이 그대로여도 안다. 횟수가 한 바퀴 돌아도 그렇다.
TEST(NetPossession_TakingTheSamePawnAgainIsSeen) {
    PlayerLink game;
    PlayLog log(game.Client());
    const ObjectHandle controller = game.Login();
    const ObjectHandle pawn = game.SpawnPawn();
    CHECK(game.Server().With<Controller>(controller, [](Controller& value) noexcept {
        ReceivedPlayTestAccess::SetPossessCount(value, 65'533);
    }));
    game.Possess(controller, pawn);
    game.Settle();
    game.Begin();
    const ObjectHandle body = game.Remote(pawn);
    for (uint32 round = 0; round < 4; ++round) {
        const ObjectHandle input = InputOf(game.Client(), body);
        log.Clear();
        if ((round & 1) != 0) {
            game.Possess(controller, {});
        }

        game.Possess(controller, pawn);
        game.Settle();
        CHECK(log.Is(AgainCalls));
        CHECK((InputOf(game.Client(), body) != input && !InputOf(game.Client(), body).IsNull()));
        CHECK(game.IsLinked(pawn));
    }

    CHECK(Read<Controller>(game.Client(), game.Mine(), [](Controller& value) noexcept {
              return ReceivedPlayTestAccess::PossessCount(value);
          }) < 8);

    // 놓은 것이 먼저 도착하면 놓기와 잡기가 따로 온다.
    log.Clear();
    game.Possess(controller, {});
    game.Settle();
    CHECK(log.Is(ReleaseCalls));
    log.Clear();
    game.Possess(controller, pawn);
    game.Settle();
    CHECK(log.Is(TakeCalls));
}

// 송신 사이에 지나간 Pawn은 게임이 모른다.
TEST(NetPossession_PawnsBetweenSendsAreSkipped) {
    PlayerLink game;
    const ObjectHandle controller = game.Login();
    const ObjectHandle pawns[] = {game.SpawnPawn(), game.SpawnPawn(), game.SpawnPawn()};
    game.Possess(controller, pawns[0]);
    game.Settle();
    game.Begin();
    PlayLog log(game.Client());
    game.Possess(controller, pawns[1]);
    game.Possess(controller, pawns[2]);
    game.Settle();
    CHECK((log.Is(MoveCalls) && game.IsLinked(pawns[2])));
    for (uint32 index = 0; index < log.count; ++index) {
        CHECK(log.calls[index].self != game.Remote(pawns[1]));
    }

    const PlayCall& last = log.calls[log.count - 1];
    CHECK((last.first == game.Remote(pawns[0]) && last.second == game.Remote(pawns[2])));
}

// 두 사람이 한 frame에 Pawn을 바꾼다. 남의 PlayerController는 이쪽에 없어도 누구의 Pawn인지는
// 맞는다.
TEST(NetPossession_TwoPlayersSwapPawns) {
    PlayerLink game;
    const ObjectHandle controller = game.Login();
    const ObjectHandle other = game.LoginOther();
    const ObjectHandle pawns[] = {game.SpawnPawn(), game.SpawnPawn()};
    game.Possess(controller, pawns[0]);
    game.Possess(other, pawns[1]);
    game.Settle();
    game.Begin();
    World& here = game.Client();
    const ObjectHandle otherState = game.Remote(StateOf(game.Server(), other));
    CHECK((game.Remote(other).IsNull() && !otherState.IsNull()));
    for (uint32 round = 1; round < 4; ++round) {
        PlayLog log(here);
        const ObjectHandle mine = pawns[round & 1];
        const ObjectHandle theirs = pawns[1 - (round & 1)];
        game.Possess(controller, mine);
        game.Possess(other, theirs);
        game.Settle();
        CHECK((game.IsLinked(mine) && log.Is(MoveCalls)));
        const ObjectHandle body = game.Remote(theirs);
        CHECK((PawnStateOf(here, body) == otherState && StatePawnOf(here, otherState) == body));
        CHECK((ControllerOf(here, body).IsNull() && InputOf(here, body).IsNull()));
    }

    // 남의 Pawn이 없어지면 그 사람의 PlayerState도 가리키지 않는다.
    const ObjectHandle theirs = PawnOf(game.Server(), other);
    REQUIRE(game.Server().DestroyActor(theirs));
    game.Settle();
    CHECK(StatePawnOf(here, otherState).IsNull());
    CHECK(game.IsLinked(PawnOf(game.Server(), controller)));
}

// 서버에서 Pawn이 없어지면 이쪽도 놓는다. 이쪽이 다른 것을 없애지 않는다.
TEST(NetPossession_TheServerDestroysThePawn) {
    PlayerLink game;
    const ObjectHandle controller = game.Login();
    game.Settle();
    game.Begin();
    PlayLog log(game.Client());
    // 새 Pawn이 함께 오는지, 뒤에 오는지다.
    for (const bool together : {false, true}) {
        const ObjectHandle first = game.SpawnPawn();
        game.Possess(controller, first);
        game.Settle();
        const ObjectHandle gone = game.Remote(first);
        log.Clear();
        REQUIRE(game.Server().DestroyActor(first));
        if (!together) {
            game.Settle();
            CHECK((log.Is(ReleaseCalls) && game.IsLinked({}) && !game.link.client.IsLive(gone)));
            CHECK(PhaseOf(game.Client(), game.Mine()) == ControllerState::Inactive);
            CHECK(ViewTargetOf(game.Client(), game.Mine()) == game.Mine());
        }

        const ObjectHandle second = game.SpawnPawn();
        game.Possess(controller, second);
        game.Settle();
        CHECK((game.IsLinked(second) && log.Count("pawn.restart") == 1));
        CHECK((log.Count("controller.new") == 2 && log.Count("controller.changed") == 2));
        CHECK(PhaseOf(game.Client(), game.Mine()) == ControllerState::Playing);
        REQUIRE(game.Server().DestroyActor(second));
        game.Settle();
    }
}

// 게임이 이쪽에서 자기 Pawn을 없애면 놓기가 한 번 오고, 뒤에 오는 값이 그것을 되살리지 않는다.
TEST(NetPossession_TheGameDestroysItsPawnHere) {
    PlayerLink game;
    const ObjectHandle controller = game.Login();
    const ObjectHandle first = game.SpawnPawn();
    game.Possess(controller, first);
    game.Settle();
    game.Begin();
    PlayLog log(game.Client());
    REQUIRE(game.Client().DestroyActor(game.Remote(first)));
    REQUIRE(game.link.Step());
    CHECK(
        (log.Is(ReleaseCalls) && ControllerState::Inactive == PhaseOf(game.Client(), game.Mine())));

    // 다시 잡았다고 와도 이쪽에는 없는 Pawn이다.
    log.Clear();
    game.Possess(controller, first);
    game.Settle();
    CHECK(log.count == 0);

    const ObjectHandle second = game.SpawnPawn();
    game.Possess(controller, second);
    game.Settle();
    CHECK((log.Is(TakeCalls) && game.IsLinked(second)));
}

// 이쪽에서 조종을 바꾸려 하면 거절하고 아무것도 바꾸지 않는다. PlayerState도 만들지 않는다.
TEST(NetPossession_ClientsCannotPossess) {
    PlayerLink game;
    const ObjectHandle controller = game.Login();
    const ObjectHandle pawns[] = {game.SpawnPawn(), game.SpawnPawn()};
    game.Possess(controller, pawns[0]);
    game.Settle();
    game.Begin();
    PlayLog log(game.Client());
    World& here = game.Client();
    CHECK(here.With<Controller>(game.Mine(), [&](Controller& value) noexcept {
        CHECK(value.Possess(game.Remote(pawns[1])).Error() == ErrorCode::InvalidArgument);
        value.UnPossess();
    }));
    CHECK((log.count == 0 && game.IsLinked(pawns[0])));

    auto local = here.SpawnActor<PlayedController>();
    REQUIRE(local);
    CHECK((StateOf(here, local.Value()).IsNull() && game.Mine() == game.Remote(controller)));
    REQUIRE(here.DestroyActor(local.Value()));
    game.Settle();
    CHECK((log.count == 0 && game.IsLinked(pawns[0])));
}

// 서버가 PlayerController를 다시 만들면 두 개가 함께 있을 수 있다. 어느 차례로 와도 새것으로
// 끝나고, 옛것으로 돌아가지 않는다.
TEST(NetPossession_TheNewestControllerWins) {
    enum class Arrival : uint8 {
        NewFirst,  // 새것이 온 뒤 옛것이 없어진다
        GoneFirst, // 옛것이 없어진 뒤 새것이 온다
        OldLate,   // 옛것이 새것보다 늦게 온다
    };

    for (const Arrival arrival : {Arrival::NewFirst, Arrival::GoneFirst, Arrival::OldLate}) {
        for (const bool begun : {true, false}) {
            PlayerLink game;
            PlayLog log(game.Client());
            const ObjectHandle old = game.Login();
            const ObjectHandle pawn = game.SpawnPawn();
            game.Possess(old, pawn);
            if (arrival == Arrival::OldLate) {
                REQUIRE(game.link.server.SetReplicated(old, false));
            }

            game.Settle();
            const ObjectHandle before = game.Remote(old);
            CHECK(before.IsNull() == (arrival == Arrival::OldLate));
            const bool told = begun && arrival != Arrival::OldLate;
            if (told) {
                game.Begin();
            }

            log.Clear();
            if (arrival == Arrival::GoneFirst) {
                REQUIRE(game.Server().DestroyActor(old));
                game.controller = {};
                game.Settle();
                CHECK(game.Mine().IsNull());
            }

            const ObjectHandle fresh = game.Login();
            game.Possess(fresh, pawn);
            game.Settle();
            CHECK(game.IsLinked(pawn));
            CHECK(log.count == (told ? 3u : 0u));
            const bool playing = begun && arrival == Arrival::OldLate;
            log.Clear();
            if (playing) {
                game.Begin();
                CHECK(log.Is(TakeCalls));
            }

            if (arrival == Arrival::OldLate) {
                REQUIRE(game.link.server.SetReplicated(old, true));
                // 옛것도 이 연결의 것이다.
                REQUIRE(game.link.server.SetOwner(old, fresh));
                game.Settle();
                REQUIRE(!game.Remote(old).IsNull());
                CHECK(game.IsLinked(pawn));
            }

            if (!playing) {
                CHECK(log.count == 0);
                game.Begin();
            }

            CHECK(log.Is(TakeCalls));
            if (arrival != Arrival::GoneFirst) {
                REQUIRE(game.Server().DestroyActor(old));
                game.Settle();
            }

            CHECK((log.Is(TakeCalls) && game.IsLinked(pawn)));
        }
    }
}

// 번호를 받지 못한 것은 고르지 않는다. 새것이 먼저 없어져도 옛것으로 돌아가지 않는다.
TEST(NetPossession_NeverGoesBackToAnOlderController) {
    PlayerLink game;
    PlayLog log(game.Client());
    const ObjectHandle old = game.Login();
    const ObjectHandle pawn = game.SpawnPawn();
    game.Possess(old, pawn);
    game.Settle();
    const ObjectHandle fresh = game.Login();
    REQUIRE(game.link.server.SetOwner(old, fresh));
    game.Settle();
    CHECK(game.Mine() == game.Remote(fresh));
    // 옛것이 이 연결에 남아 있는 채로 새것만 거둔다.
    game.controller = old;
    REQUIRE(game.link.server.SetReplicated(fresh, false));
    game.Settle();
    REQUIRE((!game.Remote(old).IsNull() && game.Remote(fresh).IsNull()));
    CHECK(game.Mine().IsNull());
    CHECK(ControllerOf(game.Client(), game.Remote(pawn)).IsNull());

    PlayerLink unnumbered;
    unnumbered.controller = unnumbered.LoginOther();
    const ObjectHandle body = unnumbered.SpawnPawn();
    unnumbered.Possess(unnumbered.controller, body);
    unnumbered.Settle();
    REQUIRE(!unnumbered.Remote(unnumbered.controller).IsNull());
    CHECK(unnumbered.Mine().IsNull());
    CHECK(ControllerOf(unnumbered.Client(), unnumbered.Remote(body)).IsNull());
    // 번호는 뒤에 와도 된다.
    CHECK(unnumbered.Server().With<PlayerController>(
        unnumbered.controller,
        [](PlayerController& value) noexcept { ReceivedPlayTestAccess::SetSerial(value, 1); }));
    unnumbered.Settle();
    CHECK(unnumbered.IsLinked(body));
    CHECK(log.count == 0);
}

// 막아 둔 입력은 새 Pawn을 잡으며 풀리고, 시점은 게임이 스스로 다루겠다고 하면 두지 않는다.
TEST(NetPossession_ControlStartsClean) {
    PlayerLink game;
    const ObjectHandle controller = game.Login();
    const ObjectHandle first = game.SpawnPawn();
    game.Possess(controller, first);
    game.Settle();
    game.Begin();
    const ObjectHandle mine = game.Mine();
    CHECK(game.Client().With<PlayerController>(mine, [](PlayerController& value) noexcept {
        value.SetIgnoreMoveInput(true);
        value.SetIgnoreLookInput(true);
        value.SetControlRotation(Rotator<double>(-20.0, 30.0, 0.0));
        value.SetAutoManageActiveCameraTarget(false);
    }));
    const ObjectHandle second = game.SpawnPawn();
    game.Possess(controller, second);
    game.Settle();
    CHECK(Read<PlayerController>(game.Client(), mine, [](PlayerController& value) noexcept {
        return !value.IsMoveInputIgnored() && !value.IsLookInputIgnored() &&
               value.ControlRotation().yaw == 0.0;
    }));
    CHECK(ViewTargetOf(game.Client(), mine) == game.Remote(first));
    game.Possess(controller, {});
    game.Settle();
    CHECK(ViewTargetOf(game.Client(), mine) == game.Remote(first));
}

// 게임이 알림 안에서 Pawn이나 PlayerController를 없앤다. 잡는 중이면 거기서 그치고 놓기가 한 벌
// 오며, 놓는 중이면 그 놓기를 끝까지 알리고 다시 알리지 않는다.
TEST(NetPossession_HooksMayDestroyEitherSide) {
    constexpr uint32 Takes = 5;
    constexpr uint32 Releases = 3;
    for (const bool pawnDies : {true, false}) {
        for (uint32 step = 0; step < Takes + Releases; ++step) {
            const bool taking = step < Takes;
            PlayerLink game;
            PlayLog log(game.Client());
            const ObjectHandle controller = game.Login();
            const ObjectHandle pawn = game.SpawnPawn();
            game.Possess(controller, pawn);
            game.Settle();
            const ObjectHandle mine = game.Mine();
            const ObjectHandle body = game.Remote(pawn);

            struct Aim {
                const char* hook;
                ObjectHandle target;
            } aim{taking ? TakeCalls[step] : ReleaseCalls[step - Takes], pawnDies ? body : mine};
            const auto react = [](World& world, const PlayCall& call, void* user) noexcept {
                Aim& wanted = *static_cast<Aim*>(user);
                if (wanted.hook != nullptr && strcmp(call.hook, wanted.hook) == 0) {
                    wanted.hook = nullptr;
                    CHECK(world.DestroyActor(wanted.target));
                }
            };
            log.user = &aim;
            if (taking) {
                log.react = react;
                game.Begin();
                REQUIRE(game.link.Step());
                const char* expected[Takes + Releases];
                uint32 count = 0;
                for (uint32 index = 0; index <= step; ++index) {
                    expected[count++] = TakeCalls[index];
                }

                for (const char* const hook : ReleaseCalls) {
                    expected[count++] = hook;
                }

                CHECK(log.Is(Span<const char* const>(expected, count)));
            } else {
                game.Begin();
                log.Clear();
                log.react = react;
                game.Possess(controller, {});
                game.Settle();
                CHECK(log.Is(ReleaseCalls));
            }

            CHECK((aim.hook == nullptr && !game.link.client.IsLive(aim.target)));
            if (pawnDies) {
                CHECK(game.Mine() == mine);
                // 서버도 이미 놓은 Pawn이 없어진 것으로는 상태를 바꾸지 않는다.
                CHECK(PhaseOf(game.Client(), mine) ==
                      (taking ? ControllerState::Inactive : ControllerState::Playing));
            } else {
                REQUIRE(game.link.client.IsLive(body));
                CHECK((game.Mine().IsNull() && ControllerOf(game.Client(), body).IsNull()));
                CHECK(InputOf(game.Client(), body).IsNull());
            }

            // 뒤에 오는 것이 알림을 되살리지 않는다.
            log.Clear();
            game.Settle();
            CHECK(log.count == 0);
        }
    }
}

// 알림마다 조종이 또 바뀌면 여덟 번에서 끊는다. 다음에 온 것은 다시 알린다.
TEST(NetPossession_EndlessChangesAreCut) {
    PlayerLink game;
    PlayLog log(game.Client());
    const ObjectHandle controller = game.Login();
    const ObjectHandle pawns[] = {game.SpawnPawn(), game.SpawnPawn()};
    game.Possess(controller, pawns[0]);
    game.Settle();

    struct Toggle {
        ObjectHandle controller;
        ObjectHandle pawns[2];
        bool on = true;
    } toggle{game.Mine(), {game.Remote(pawns[0]), game.Remote(pawns[1])}};
    log.user = &toggle;
    log.react = [](World& world, const PlayCall& call, void* user) noexcept {
        Toggle& state = *static_cast<Toggle*>(user);
        if (state.on && strcmp(call.hook, "pawn.restart") == 0) {
            const ObjectHandle next = state.pawns[call.self == state.pawns[0] ? 1 : 0];
            CHECK(world.With<Controller>(state.controller, [next](Controller& value) noexcept {
                ReceivedPlayTestAccess::ReceivePawn(value, next);
            }));
        }
    };
    game.Begin();
    CHECK((log.Count("pawn.restart") == 8 && log.Count("pawn.input") == 0));

    toggle.on = false;
    log.Clear();
    const ObjectHandle third = game.SpawnPawn();
    game.Possess(controller, third);
    game.Settle();
    CHECK((game.IsLinked(third) && log.Is(MoveCalls)));
}

// 서버가 복제를 껐다 켜면 같은 PlayerController가 같은 번호로 다시 온다. 이쪽에는 새 객체다.
TEST(NetPossession_TheSameControllerComesBack) {
    PlayerLink game;
    PlayLog log(game.Client());
    const ObjectHandle controller = game.Login();
    const ObjectHandle pawn = game.SpawnPawn();
    game.Possess(controller, pawn);
    game.Settle();
    game.Begin();
    for (uint32 round = 0; round < 2; ++round) {
        const ObjectHandle before = game.Mine();
        log.Clear();
        REQUIRE(game.link.server.SetReplicated(controller, false));
        game.Settle();
        CHECK((log.Is(ReleaseCalls) && game.Mine().IsNull() && !game.link.client.IsLive(before)));
        CHECK(ControllerOf(game.Client(), game.Remote(pawn)).IsNull());
        log.Clear();
        REQUIRE(game.link.server.SetReplicated(controller, true));
        game.Settle();
        CHECK((game.IsLinked(pawn) && game.Mine() != before && log.count == 0));
        game.Begin();
        CHECK(log.Is(TakeCalls));
    }
}

// 이쪽의 Pawn이 살아 있는 채로 떨어지면 놓은 것이고, 서버가 다시 잡으면 다시 잡는다.
TEST(NetPossession_ALivePawnLetsGoAndIsTakenAgain) {
    PlayerLink game;
    PlayLog log(game.Client());
    const ObjectHandle controller = game.Login();
    const ObjectHandle pawn = game.SpawnPawn();
    game.Possess(controller, pawn);
    game.Settle();
    game.Begin();
    log.Clear();
    const ObjectHandle body = game.Remote(pawn);
    CHECK(game.Client().With<PlayedPawn>(body, [](PlayedPawn& value) noexcept { value.LetGo(); }));
    CHECK((log.Is(ReleaseCalls) && ControllerOf(game.Client(), body).IsNull()));
    CHECK((InputOf(game.Client(), body).IsNull() && game.link.client.IsLive(body)));
    CHECK(PhaseOf(game.Client(), game.Mine()) == ControllerState::Inactive);
    log.Clear();
    game.Possess(controller, pawn);
    game.Settle();
    CHECK((log.Is(TakeCalls) && game.IsLinked(pawn)));
    CHECK(PhaseOf(game.Client(), game.Mine()) == ControllerState::Playing);
}

// PlayerState가 없는 PlayerController도 잇고 알린다.
TEST(NetPossession_ControllersWithoutAPlayerState) {
    PlayerLink game;
    PlayLog log(game.Client());
    PlayedController::makesState = false;
    const ObjectHandle controller = game.Login();
    PlayedController::makesState = true;
    REQUIRE(StateOf(game.Server(), controller).IsNull());
    const ObjectHandle pawn = game.SpawnPawn();
    game.Possess(controller, pawn);
    game.Settle();
    game.Begin();
    World& here = game.Client();
    const ObjectHandle mine = game.Mine();
    const ObjectHandle body = game.Remote(pawn);
    REQUIRE((mine == game.Remote(controller) && !body.IsNull()));
    CHECK((PawnOf(here, mine) == body && ControllerOf(here, body) == mine));
    CHECK((StateOf(here, mine).IsNull() && PawnStateOf(here, body).IsNull()));
    CHECK(log.Is(TakeCalls));
    log.Clear();
    game.Possess(controller, {});
    game.Settle();
    CHECK((log.Is(ReleaseCalls) && ControllerOf(here, body).IsNull()));
}

// 새 Pawn이 아직 이 연결에 오지 않는 것이면 옛것을 놓고, 온 뒤에 잡는다.
TEST(NetPossession_ThePawnArrivesIntoScopeLater) {
    PlayerLink game;
    PlayLog log(game.Client());
    const ObjectHandle controller = game.Login();
    const ObjectHandle first = game.SpawnPawn();
    game.Possess(controller, first);
    game.Settle();
    game.Begin();
    auto hidden = game.link.server.Server().AddGroup("Hidden");
    REQUIRE(hidden);
    const ObjectHandle second = game.SpawnPawn();
    REQUIRE(game.link.server.replication->SetActorGroup(second, hidden.Value()));
    log.Clear();
    game.Possess(controller, second);
    game.Settle();
    REQUIRE(game.Remote(second).IsNull());
    CHECK((log.Is(ReleaseCalls) && ControllerOf(game.Client(), game.Remote(first)).IsNull()));

    log.Clear();
    REQUIRE(game.link.server.Server().SetGroupMember(hidden.Value(), game.link.connection, true));
    game.Settle();
    CHECK((log.Is(TakeCalls) && game.IsLinked(second)));

    // 다시 나가면 이쪽에서는 Pawn이 없어진 것이다.
    log.Clear();
    REQUIRE(game.link.server.Server().SetGroupMember(hidden.Value(), game.link.connection, false));
    game.Settle();
    CHECK((log.Is(ReleaseCalls) && game.Remote(second).IsNull() && !game.Mine().IsNull()));
}

// 누가 조종하는지(SyncPlayer)가 조종보다 늦게 가도 잇는 것과 알림은 같다.
TEST(NetPossession_ControlOfTheConnectionMayComeLater) {
    PlayerLink game;
    PlayLog log(game.Client());
    const ObjectHandle controller = game.Login();
    game.Settle();
    game.Begin();
    const ObjectHandle pawns[] = {game.SpawnPawn(), game.SpawnPawn()};
    for (const ObjectHandle pawn : pawns) {
        log.Clear();
        CHECK(game.Server().With<Controller>(
            controller, [pawn](Controller& value) noexcept { CHECK(value.Possess(pawn)); }));
        for (uint32 step = 0; step < 4; ++step) {
            REQUIRE(game.link.Step());
        }

        CHECK((game.IsLinked(pawn) && log.Count("pawn.restart") == 1));
        const uint32 told = log.count;
        game.Settle();
        CHECK((game.IsLinked(pawn) && log.count == told));
    }
}

// 서버가 GameState를 다시 만들었는데 옛것이 더 늦게 왔다 없어진다. 남은 새것과 목록을 쓴다.
TEST(NetPossession_AnOldGameStateDoesNotTakeTheNewOneAway) {
    PlayerLink game;
    const ObjectHandle old = SpawnGameState(game);
    REQUIRE(game.link.server.SetReplicated(old, false));
    const ObjectHandle controller = game.Login();
    const ObjectHandle fresh = SpawnGameState(game);
    game.Settle();
    const ObjectHandle kept = game.Remote(fresh);
    REQUIRE((!kept.IsNull() && game.Remote(old).IsNull()));
    CHECK(game.Gameplay().GameStateHandle() == kept);

    REQUIRE(game.link.server.SetReplicated(old, true));
    game.Settle();
    REQUIRE(!game.Remote(old).IsNull());
    // 옛것이 쓰이는 동안 사람이 하나 더 온다.
    const ObjectHandle other = game.LoginOther();
    game.Settle();
    REQUIRE(game.Server().DestroyActor(old));
    game.Settle();
    CHECK(game.Gameplay().GameStateHandle() == kept);
    const ObjectHandle states[] = {game.Remote(StateOf(game.Server(), controller)),
                                   game.Remote(StateOf(game.Server(), other))};
    CHECK(Read<GameState>(game.Client(), kept, [&](GameState& value) noexcept {
        const auto listed = value.PlayerStates();
        return listed.Size() == 2 && (listed[0] == states[0] || listed[1] == states[0]) &&
               (listed[0] == states[1] || listed[1] == states[1]);
    }));

    REQUIRE(game.Server().DestroyActor(fresh));
    game.Settle();
    CHECK(game.Gameplay().GameStateHandle().IsNull());
}

// 받은 hasBegunPlay는 서버의 값이다. 이쪽에서 시작하지 못해도 그대로다.
TEST(NetPossession_AFailedStartKeepsWhatTheServerSaid) {
    PlayerLink game;
    const ObjectHandle match = SpawnGameState(game);
    CHECK(game.Server().With<GameState>(match, [](GameState& value) noexcept {
        ReceivedPlayTestAccess::SetHasBegunPlay(value, true);
    }));
    game.Settle();
    CHECK(Read<GameState>(game.Client(), game.Remote(match), [](GameState& value) noexcept {
        // 이 World는 이미 돌고 있어 시작시킬 수 없다.
        const auto started = value.HandleBeginPlay();
        return !started && started.Error() == ErrorCode::WrongContext && value.HasBegunPlay() &&
               !value.HasMatchStarted();
    }));
}

// 엔진 클래스가 누구에게 가는지다. 게임이 바꾸지 않으면 이대로다.
TEST(NetPossession_TheClassesSayWhoReceivesThem) {
    PlayerLink game;
    const ObjectHandle controller = game.Login();
    const auto check = [&](ObjectHandle actor, NetFilterKind filter, bool transform) noexcept {
        CHECK(Read<Actor>(game.Server(), actor, [&](Actor& value) noexcept {
            const ActorReplication& set = value.Replication();
            return set.enabled && set.filter == filter && set.replicateTransform == transform;
        }));
    };
    check(controller, NetFilterKind::OwnerOnly, false);
    check(StateOf(game.Server(), controller), NetFilterKind::Always, false);
    check(SpawnGameState(game), NetFilterKind::Always, false);
    check(game.SpawnPawn(), NetFilterKind::Spatial, true);
}

} // namespace rocks::net::test::net_possession_tests_file
