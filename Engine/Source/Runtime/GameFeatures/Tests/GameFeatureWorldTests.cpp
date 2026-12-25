#include "GameFeatureGameScene.h"
#include "GameFeatureLogCapture.h"

#include <Base/InitializerList.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/Player.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <TestSupport/Test.h>

// 기능과 게임 World·플레이어의 연결 시험이다(Docs/Design/ModularGameplay 7.2절): hook의 순서, 켤 때
// 이미 있는 World와 플레이어, 실패와 되돌리기, 접속한 사람.
using namespace rocks;

namespace game_feature_world_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::FeatureLog;
using game_feature_test::GameFeatureLogs;
using State = GameFeatureState;

namespace {

// 마지막으로 들어온 플레이어가 Player와 이어졌고 아직 Pawn이 없는지다.
bool JoinedWithoutPawn(FeatureGame& game) noexcept {
    const auto seen = game.log.lastWorld->With<PlayerController>(
        game.log.lastPlayer, [](const PlayerController& player) noexcept {
            return !player.PlayerHandle().IsNull() && player.PawnHandle().IsNull();
        });
    return seen && seen.Value();
}

} // namespace

// World를 열 때마다 맵 앞에 오고, 끝난 뒤에 나온다. 플레이어는 맵 뒤, Pawn 앞이다. 모드가 바뀌면
// 그 알림이 World보다 먼저다.
TEST(GameFeatureWorld_FollowsEveryMap) {
    FeatureGame game("worldmaps");
    game.log.worlds = true;
    REQUIRE(game.Add("Fish", "", "ab", "Active") != nullptr);
    game.Populate([&game](World&) noexcept { game.log.Add("map"); });
    game.log.Watch([&game](FeatureLog::Hook hook, StringView) noexcept {
        if (hook == FeatureLog::Hook::PlayerJoined) {
            CHECK(JoinedWithoutPawn(game));
        }
    });
    REQUIRE(game.Start({.play = true}));
    CHECK(game.log.Text().EndsWith("Fish.a+join:Standalone Fish.b+join:Standalone "
                                   "Fish.a+world:Harbor Fish.b+world:Harbor map "
                                   "Fish.a+player Fish.b+player"));
    game.log.Clear();
    REQUIRE(game.OpenNext());
    CHECK(game.log.Took("Fish.b-world:Harbor Fish.a-world:Harbor Fish.a+world:Island "
                        "Fish.b+world:Island map Fish.a+player Fish.b+player"));
    // 클라이언트의 플레이어는 서버가 보낸다.
    REQUIRE(game.OpenNext(NetMode::Client));
    CHECK(game.log.Took("Fish.b-world:Island Fish.a-world:Island Fish.a~net:Client "
                        "Fish.b~net:Client Fish.a+world:Island Fish.b+world:Island map"));
    game.log.onHook = {};
    REQUIRE(game.Stop());
    // 기능이 먼저 꺼지므로 World가 살아 있을 때 나온다.
    CHECK(game.log.Text().StartsWith("Fish.b-world:Island Fish.a-world:Island "
                                     "Fish.b-join:Client Fish.a-join:Client Fish.b-on"));
}

// 도는 게임에서 켜면 연 World와 있는 플레이어에 들어가고, 끌 때는 역순이다. 뒤에 온 플레이어도
// 받는다.
TEST(GameFeatureWorld_JoinsTheRunningWorld) {
    FeatureGame game("worldrunning");
    game.log.worlds = true;
    REQUIRE(game.Add("Fish", "", "ab") != nullptr);
    REQUIRE(game.Start({.play = true}));
    REQUIRE(game.Reach("Fish", State::Loaded));
    game.log.Clear();
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(game.log.Took("Fish.a+on Fish.b+on Fish.a+join:Standalone Fish.b+join:Standalone "
                        "Fish.a+world:Harbor Fish.b+world:Harbor Fish.a+player Fish.b+player "
                        "Fish=Active"));
    CHECK(game.log.lastWorld == &game.Current());
    REQUIRE(game.WithGame([](GameInstance& instance) noexcept {
        auto made = instance.CreateLocalPlayer(1);
        return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    }));
    CHECK(game.log.Took("Fish.a+player Fish.b+player"));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.log.Took("Fish.b-world:Harbor Fish.a-world:Harbor Fish.b-join:Standalone "
                        "Fish.a-join:Standalone Fish.b-on Fish.a-on Fish=Loaded"));
    // 다시 켜면 두 플레이어에 모두 온다.
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(game.log.Text().EndsWith("Fish.b+world:Harbor Fish.a+player Fish.b+player "
                                   "Fish.a+player Fish.b+player Fish=Active"));
}

// 켤 때 World에 들어가지 못하면 켜기가 되돌아간다.
TEST(GameFeatureWorld_FailureUndoesTheActivation) {
    FeatureGame game("worldfail");
    game.log.worlds = true;
    REQUIRE(game.Add("Fish", "", "ab") != nullptr);
    REQUIRE(game.Start({.play = true}));
    REQUIRE(game.Reach("Fish", State::Loaded));
    game.log.Clear();
    game.log.failAt = "Fish.b";
    game.log.failHook = FeatureLog::Hook::WorldAdded;
    game.log.failure = ErrorCode::NotFound;
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(2));
    CHECK(game.log.Took("Fish.a+on Fish.b+on Fish.a+join:Standalone Fish.b+join:Standalone "
                        "Fish.a+world:Harbor Fish.b+world:Harbor Fish.a-world:Harbor "
                        "Fish.b-join:Standalone Fish.a-join:Standalone Fish.b-on Fish.a-on "
                        "Fish!Active:NotFound up:NotFound"));
    CHECK(game.features->LastError("Fish").Contains("action 1"));
}

// 나중에 연 World에서 실패하면 그 게임에서만 빠지고 다른 기능과 맵은 그대로다.
TEST(GameFeatureWorld_LaterMapFailsAlone) {
    GameFeatureLogs logs;
    FeatureGame game("worldlater");
    game.log.worlds = true;
    REQUIRE(game.Add("Fish", "", "ab", "Active") != nullptr);
    REQUIRE(game.Add("Rain", "", "a", "Active") != nullptr);
    REQUIRE(game.Start({.play = true}));
    game.log.Clear();
    logs.Pump();
    logs.text.Clear();
    game.log.failAt = "Fish.b";
    game.log.failHook = FeatureLog::Hook::WorldAdded;
    game.log.failure = ErrorCode::NotFound;
    REQUIRE(game.OpenNext());
    CHECK(game.log.Took("Rain.a-world:Harbor Fish.b-world:Harbor Fish.a-world:Harbor "
                        "Fish.a+world:Island Fish.b+world:Island Fish.a-world:Island "
                        "Fish.b-join:Standalone Fish.a-join:Standalone Rain.a+world:Island "
                        "Rain.a+player"));
    logs.Pump();
    CHECK(logs.text.Count("Error: ") == 1 &&
          logs.text.Text().Contains("Fish does not work in this game any more: action 1 failed in "
                                    "the world that just opened (NotFound)"));
    CHECK(game.features->IsActive("Fish"));
    // 다시 켜면 돌아온다.
    game.log.failure = ErrorCode::None;
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.log.Took("Fish.b-on Fish.a-on Fish=Loaded"));
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(game.log.Text().Contains("Fish.b+world:Island Fish.a+player"));
}

// 접속한 사람도 온다. 연결이 없는 PlayerController는 켤 때 부르지 않는다.
TEST(GameFeatureWorld_RemotePlayersJoin) {
    FeatureGame game("worldremote");
    game.game.netMode = NetMode::DedicatedServer;
    game.log.worlds = true;
    REQUIRE(game.Add("Fish", "", "a", "Active") != nullptr);
    REQUIRE(game.Start({.play = true}));
    CHECK(game.log.Text().EndsWith("Fish.a+world:Harbor"));
    game.log.Clear();
    ObjectRegistry& objects = game.engine->Objects();
    auto remote = objects.NewObject<Player>(objects.OwnerAccess(), ObjectTypeIdOf<Player>());
    REQUIRE(remote);
    const ObjectHandle player = remote.Value().Handle();
    REQUIRE(game.WithGame([player](GameInstance& instance) noexcept {
        PlayerJoinInfo info;
        info.displayName = "Mina";
        auto told = instance.WithPlayer(
            player, [&info](Player& value) noexcept { return value.SetJoinInfo(info); });
        return told ? instance.LoginPlayer(player) : Move(told);
    }));
    CHECK(game.log.Took("Fish.a+player"));
    const auto local = game.Current().With<PlayerController>(
        game.log.lastPlayer,
        [](const PlayerController& value) noexcept { return value.IsLocalController(); });
    CHECK(local && !local.Value());

    REQUIRE(!game.Current().SpawnActor(ObjectTypeIdOf<PlayerController>()).Value().IsNull());
    REQUIRE(game.Reach("Fish", State::Loaded));
    game.log.Clear();
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(game.log.Took("Fish.a+on Fish.a+join:DedicatedServer Fish.a+world:Harbor Fish.a+player "
                        "Fish=Active"));
}

// World의 객체가 새것이 되면 다음 프레임에 한 번 알린다. 끈 기능과 닫은 World에는 오지 않는다.
TEST(GameFeatureWorld_TellsOfRegeneratedActors) {
    FeatureGame game("worldregen");
    game.log.worlds = true;
    REQUIRE(game.Add("Fish", "", "ab", "Active") != nullptr);
    REQUIRE(game.Add("Boat", "", "a") != nullptr);
    REQUIRE(game.Start({.play = true}));
    REQUIRE(game.Frame(2));
    game.log.Clear();
    const auto regenerate = [&game]() noexcept {
        return game.Current().RemapRegeneratedHandles(
            [](void*, ObjectHandle old) noexcept { return old; }, nullptr);
    };
    // 한 프레임에 여러 번이어도 한 번이다. 게임 코드를 부르지 않게 그 자리에서는 알리지 않는다.
    REQUIRE(regenerate());
    REQUIRE(regenerate());
    CHECK(game.log.Took(""));
    REQUIRE(game.Frame(1));
    CHECK(game.log.Took("Fish.a~actors Fish.b~actors"));
    REQUIRE(game.Frame(2));
    CHECK(game.log.Took(""));

    // 아직 알리지 않은 것은 맵과 함께 사라진다.
    REQUIRE(regenerate());
    REQUIRE(game.OpenNext() && game.Frame(2));
    CHECK(!game.log.Text().Contains("~actors"));
    game.log.Clear();
    REQUIRE(regenerate());
    REQUIRE(game.Frame(1));
    CHECK(game.log.Took("Fish.a~actors Fish.b~actors"));

    // hook에서 World를 없애면 뒤의 action에는 오지 않는다.
    game.log.Watch([&game](FeatureLog::Hook hook, StringView) noexcept {
        if (hook == FeatureLog::Hook::ActorsRegenerated) {
            CHECK(game.engine->DestroyWorld(game.log.lastWorld));
        }
    });
    REQUIRE(regenerate());
    REQUIRE(game.Frame(1));
    CHECK(game.log.Took("Fish.a~actors Fish.b-world:Island Fish.a-world:Island"));
}

// hook 안에서 World를 없애도 된다. 이미 받은 action은 그 World가 끝나는 것을 한 번씩 보고, 받지
// 않은 action은 보지 않는다.
TEST(GameFeatureWorld_HooksMayDestroyTheWorld) {
    FeatureGame game("worldgone");
    game.log.worlds = true;
    REQUIRE(game.Add("Fish", "", "abc") != nullptr);
    REQUIRE(game.Start({.play = true}));
    REQUIRE(game.Reach("Fish", State::Loaded));
    FeatureLog::Hook when = FeatureLog::Hook::WorldAdded;
    bool armed = true;
    game.log.Watch([&](FeatureLog::Hook hook, StringView who) noexcept {
        if (armed && hook == when && who == "Fish.b") {
            armed = false;
            CHECK(game.engine->DestroyWorld(game.log.lastWorld));
        }
    });
    game.log.Clear();
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None && game.Frame(2));
    CHECK(!armed);
    CHECK(game.log.Took("Fish.a+on Fish.b+on Fish.c+on Fish.a+join:Standalone "
                        "Fish.b+join:Standalone Fish.c+join:Standalone Fish.a+world:Harbor "
                        "Fish.b+world:Harbor Fish.a-world:Harbor Fish.c-join:Standalone "
                        "Fish.b-join:Standalone Fish.a-join:Standalone Fish.c-on Fish.b-on "
                        "Fish.a-on Fish!Active:Cancelled up:Cancelled"));

    // World가 없는 게임에도 들어가고, 다음 맵부터 받는다.
    REQUIRE(game.Reach("Fish", State::Active) && game.OpenNext());
    CHECK(game.log.Text().EndsWith("Fish.a+world:Island Fish.b+world:Island Fish.c+world:Island "
                                   "Fish.a+player Fish.b+player Fish.c+player"));
    REQUIRE(game.Reach("Fish", State::Loaded));

    // 플레이어를 알리는 가운데다. 켜기는 이루어진다.
    game.log.Clear();
    when = FeatureLog::Hook::PlayerJoined;
    armed = true;
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(!armed);
    CHECK(game.log.Text().EndsWith("Fish.c+world:Island Fish.a+player Fish.b+player "
                                   "Fish.c-world:Island Fish.b-world:Island Fish.a-world:Island "
                                   "Fish=Active"));

    // 끄는 가운데다.
    REQUIRE(game.OpenNext());
    game.log.Clear();
    when = FeatureLog::Hook::WorldRemoved;
    armed = true;
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(!armed);
    CHECK(game.log.Text().StartsWith("Fish.c-world:Island Fish.b-world:Island "
                                     "Fish.a-world:Island Fish.c-join:Standalone"));
}

// 앞의 action이 내보낸 플레이어는 뒤의 action에 오지 않는다.
TEST(GameFeatureWorld_LeavingPlayersAreNotTold) {
    FeatureGame game("worldleaving");
    game.log.worlds = true;
    REQUIRE(game.Add("Fish", "", "ab") != nullptr);
    REQUIRE(game.Start({.play = true}));
    REQUIRE(game.Reach("Fish", State::Loaded));
    game.log.Watch([&game](FeatureLog::Hook hook, StringView who) noexcept {
        if (hook == FeatureLog::Hook::PlayerJoined && who == "Fish.a") {
            CHECK(game.log.lastWorld->DestroyActor(game.log.lastPlayer));
        }
    });
    game.log.Clear();
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(game.log.Text().EndsWith("Fish.b+world:Harbor Fish.a+player Fish=Active"));
}

} // namespace game_feature_world_tests_file
