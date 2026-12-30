#include "../../ModularGameplay/Tests/ActorExtensionTestSupport.h"
#include "GameFeatureGameScene.h"
#include "GameFeatureLogCapture.h"

#include <Base/InitializerList.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <ModuleLoader/ModuleLoader.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 기능과 게임(GameInstance)의 연결 시험이다(Docs/Design/ModularGameplay 6.7절): 첫 World 앞의 시작
// 상태, 켤 때 이미 있는 게임과 나중에 온 게임, 실패와 되돌리기, 네트워크 모드가 바뀌는 맵, 종료.
using namespace rocks;

namespace game_feature_instance_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::FeatureLog;
using game_feature_test::GameFeatureLogs;
using State = GameFeatureState;

namespace {

// 같은 GameInstance 위에 세운 두 번째 게임이다. 기능은 GameFeatureInstance만 보므로 게임이 하나
// 더 있는 것과 같다. FeatureGame보다 먼저 사라진다.
struct SecondGame {
    explicit SecondGame(FeatureGame& owner) noexcept : game(owner) {
    }

    ~SecondGame() {
        End();
    }

    Result<void> Open() noexcept {
        return game.WithGame([this](GameInstance& instance) noexcept {
            if (auto ready = feature.Initialize(instance); !ready) {
                return ready;
            }

            return feature.OnWorldOpening(instance, *instance.CurrentWorld(), game.game.defaultMap);
        });
    }

    void End() noexcept {
        CHECK(game.WithGame(
            [this](GameInstance& instance) noexcept { feature.Deinitialize(instance); }));
    }

    FeatureGame& game;
    GameFeatureInstance feature;
};

} // namespace

// 첫 World를 열 때 맵의 Actor보다 먼저 시작 상태까지 가고, 켜진 기능만 게임에 들어간다. 끝날 때는
// 게임이 사라지기 전에 나온다.
TEST(GameFeatureInstance_EntersBeforeTheFirstMap) {
    FeatureGame game("instancefirst");
    REQUIRE(game.Add("Boat", "", "ab", "Active") != nullptr);
    REQUIRE(game.Add("Dock", "", "a", "Registered") != nullptr);
    game.log.Watch([&game](FeatureLog::Hook hook, StringView) noexcept {
        if (hook == FeatureLog::Hook::InstanceAdded) {
            // 켜는 일은 끝났고 맵은 아직 없다.
            CHECK(game.engine->GetSubsystem<GameFeatureSubsystem>()->IsActive("Boat"));
        }
    });
    game.Populate([&game](World&) noexcept { game.log.Add("map"); });
    REQUIRE(game.Start({.play = true}));
    CHECK(game.log.Took("Boat.a+make Boat.b+make Boat.a+reg Boat.b+reg Dock.a+make Dock.a+reg "
                        "Boat.a+load Boat.b+load Boat.a+on Boat.b+on Boat.a+join:Standalone "
                        "Boat.b+join:Standalone map"));
    // 다음 맵은 다시 들어가지 않는다.
    REQUIRE(game.OpenNext());
    CHECK(game.log.Took("map"));
    game.log.onHook = {};
    REQUIRE(game.Stop());
    CHECK(game.log.Took("Dock.a-reg Dock.a-make Dock=Installed Boat.b-join:Standalone "
                        "Boat.a-join:Standalone Boat.b-on Boat.a-on Boat=Loaded Boat.b-load "
                        "Boat.a-load Boat=Registered Boat.b-reg Boat.a-reg Boat.b-make "
                        "Boat.a-make Boat=Installed"));
}

// 도는 게임에서 켜면 모든 action이 켜진 뒤에 들어가고, 끌 때는 먼저 나온다.
TEST(GameFeatureInstance_JoinsTheRunningGame) {
    FeatureGame game("instancerunning");
    REQUIRE(game.Add("Fish", "", "ab") != nullptr);
    REQUIRE(game.Start({.play = true}));
    REQUIRE(game.Reach("Fish", State::Loaded));
    game.log.Clear();
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(game.log.Took("Fish.a+on Fish.b+on Fish.a+join:Standalone Fish.b+join:Standalone "
                        "Fish=Active"));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.log.Took("Fish.b-join:Standalone Fish.a-join:Standalone Fish.b-on Fish.a-on "
                        "Fish=Loaded"));
}

// 들어가기가 실패하면 켜기가 되돌아간다. 먼저 들어간 게임에서도 나온다.
TEST(GameFeatureInstance_FailureUndoesTheActivation) {
    FeatureGame game("instancefail");
    REQUIRE(game.Add("Fish", "", "ab") != nullptr);
    REQUIRE(game.Start({.play = true}));
    SecondGame second(game);
    REQUIRE(second.Open());
    REQUIRE(game.Reach("Fish", State::Loaded));
    game.log.Clear();
    // 두 번째 게임의 b에서만 실패한다.
    uint32 joins = 0;
    game.log.Watch([&](FeatureLog::Hook hook, StringView who) noexcept {
        if (hook == FeatureLog::Hook::InstanceAdded && who == "Fish.b" && ++joins == 2) {
            game.log.failure = ErrorCode::NotFound;
        }
    });
    game.log.failAt = "Fish.b";
    game.log.failHook = FeatureLog::Hook::InstanceAdded;
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(2));
    CHECK(game.log.Took(
        "Fish.a+on Fish.b+on Fish.a+join:Standalone Fish.b+join:Standalone "
        "Fish.a+join:Standalone Fish.b+join:Standalone Fish.a-join:Standalone "
        "Fish.b-join:Standalone Fish.a-join:Standalone Fish.b-on Fish.a-on Fish!Active:NotFound "
        "up:NotFound"));
    CHECK(game.IsAt("Fish", State::Loaded) &&
          game.features->LastError("Fish").Contains("action 1"));
    // 다시 켜면 된다.
    game.log.onHook = {};
    game.log.failure = ErrorCode::None;
    CHECK(game.Reach("Fish", State::Active));
}

// 나중에 온 게임에서 실패하면 그 게임에서만 빠진다. 나갈 때도 부르지 않는다.
TEST(GameFeatureInstance_LateGameFailsAlone) {
    GameFeatureLogs logs;
    FeatureGame game("instancelate");
    REQUIRE(game.Add("Fish", "", "ab", "Active") != nullptr);
    REQUIRE(game.Add("Rain", "", "a", "Active") != nullptr);
    REQUIRE(game.Start({.play = true}));
    game.log.Clear();
    game.log.failAt = "Fish.b";
    game.log.failHook = FeatureLog::Hook::InstanceAdded;
    game.log.failure = ErrorCode::NotFound;
    logs.Pump();
    logs.text.Clear();
    {
        SecondGame second(game);
        REQUIRE(second.Open());
        CHECK(game.log.Took("Fish.a+join:Standalone Fish.b+join:Standalone "
                            "Fish.a-join:Standalone Rain.a+join:Standalone"));
        logs.Pump();
        CHECK(logs.text.Count("Error: ") == 1 &&
              logs.text.Text().Contains("Fish does not work in the game that just started: "
                                        "action 1 failed (NotFound)"));
        CHECK(game.features->IsActive("Fish") && game.features->IsActive("Rain"));
    }

    CHECK(game.log.Took("Rain.a-join:Standalone"));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(game.log.Took("Fish.b-join:Standalone Fish.a-join:Standalone Fish.b-on Fish.a-on "
                        "Fish=Loaded"));
}

// 끄는 중(action이 붙잡음)인 기능에는 새 게임이 들어가지 않는다.
TEST(GameFeatureInstance_LateGameSkipsAClosingFeature) {
    FeatureGame game("instanceheld");
    REQUIRE(game.Add("Fish", "", "a", "Active") != nullptr);
    REQUIRE(game.Start({.play = true}));
    game.log.holdAt = "Fish.a";
    REQUIRE(game.Go("Fish", State::Loaded) == ErrorCode::None && game.Frame());
    REQUIRE(game.log.holds.Size() == 1 && !game.features->IsActive("Fish"));
    game.log.Clear();
    SecondGame second(game);
    REQUIRE(second.Open());
    CHECK(game.log.Took(""));
    game.log.holdAt = "";
    game.log.holds.Clear();
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish=Loaded"));
    // 다시 켜면 둘 다 들어간다.
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(game.log.Took("Fish.a+on Fish.a+join:Standalone Fish.a+join:Standalone Fish=Active"));
}

// 다른 모드의 맵을 열면 들어간 기능에만 알리고, 그 안에서 새 모드와 게임의 Subsystem이 보인다.
TEST(GameFeatureInstance_NetModeChangesWithTheMap) {
    FeatureGame game("instancemode");
    REQUIRE(game.Add("Fish", "", "ab", "Active") != nullptr);
    REQUIRE(game.Add("Rain", "", "a", "Loaded") != nullptr);
    REQUIRE(game.Start({.play = true}));
    auto* const seen = GetGameInstanceSubsystem<GameFeatureInstance>(game.Current());
    REQUIRE(seen != nullptr && seen->GetNetMode() == NetMode::Standalone);
    CHECK(seen->GetSubsystem<ActorExtensionSubsystem>() ==
          GetGameInstanceSubsystem<ActorExtensionSubsystem>(game.Current()));
    game.log.Clear();
    game.Populate([&game](World&) noexcept { game.log.Add("map"); });
    REQUIRE(game.OpenNext(NetMode::Client));
    CHECK(game.log.Took("Fish.a~net:Client Fish.b~net:Client map"));
    REQUIRE(game.OpenNext(NetMode::Client));
    CHECK(game.log.Took("map"));
    REQUIRE(game.OpenNext(NetMode::Standalone));
    CHECK(game.log.Took("Fish.a~net:Standalone Fish.b~net:Standalone map"));
}

// 엔진에 기능이 없으면 만들지 않고, 모듈은 목록에 올린다.
TEST(GameFeatureInstance_OnlyWithGameFeatures) {
    test::actor_extension::ExtensionGame game;
    const GameInstanceSubsystemType types[] = {GameFeatureInstance::Type(),
                                               ActorExtensionSubsystem::Type()};
    game.game.subsystems = types;
    REQUIRE(game.Start());
    CHECK(GetGameInstanceSubsystem<GameFeatureInstance>(game.Current()) == nullptr);
    CHECK(GetGameInstanceSubsystem<ActorExtensionSubsystem>(game.Current()) != nullptr);

    auto* const catalog = test::ProcessModules().Services().Find<GameInstanceSubsystemCatalog>();
    REQUIRE(catalog != nullptr);
    Array<GameInstanceSubsystemType> offered(game.allocator);
    REQUIRE(catalog->Collect(offered));
    uint32 found = 0;
    for (const GameInstanceSubsystemType& type : offered) {
        found += type.key == SubsystemKeyOf<GameFeatureInstance>() ? 1 : 0;
    }

    CHECK(found == 1);
}

// 프로젝트가 기능을 켰는데 호스트가 GameFeatureSubsystem을 넣지 않았으면 알린다.
TEST(GameFeatureInstance_WarnsWhenTheHostLeavesItOut) {
    GameFeatureLogs logs;
    {
        FeatureGame game("instancehost");
        REQUIRE(game.AddPlugin("Tools") && game.Add("Fish") != nullptr);
        REQUIRE(game.Start({.play = true, .omitFeatures = true}));
        CHECK(GetGameInstanceSubsystem<GameFeatureInstance>(game.Current()) == nullptr);
    }

    logs.Pump();
    CHECK(logs.text.Count("Warning: The project enables game features such as Fish, but the host "
                          "does not list GameFeatureSubsystem") == 1);
}

// 게임이 들어가는 길의 할당을 하나씩 실패시킨다. 맵이 열리지 않거나, 기능이 그 게임에서만 빠진다.
TEST(GameFeatureInstance_EveryAllocationFailureIsLocal) {
    using test::actor_extension::HeroActor;
    using test::actor_extension::Part;
    // 상한은 무한 반복을 막는 장치다.
    constexpr uint64 MaxAttempts = 200;
    SystemAllocator system;
    test::NFailAllocator allocator(system);
    FeatureGame game("instancememory");
    REQUIRE(game.Add("Fish", "", "a", "Active") != nullptr);
    GameFeatureComponentEntry entry;
    entry.actorClass = ClassRef<Actor>(ObjectTypeIdOf<HeroActor>());
    entry.componentClass = ClassRef<Component>(ObjectTypeIdOf<Part>());
    REQUIRE(game.AddComponents("Fish", Span<const GameFeatureComponentEntry>(&entry, 1)));
    REQUIRE(game.Start({.allocator = &allocator, .play = true}));
    const ObjectHandle hero = game.Spawn<HeroActor>();
    REQUIRE(!hero.IsNull() && game.Count<Part>(hero) == 1);
    uint64 failures = 0;
    bool finished = false;
    for (uint64 attempt = 1; attempt < MaxAttempts && !finished; ++attempt) {
        SecondGame second(game);
        allocator.FailOnAttempt(attempt);
        auto opened = second.Open();
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        failures += finished ? 0 : 1;
        CHECK(opened || opened.Error() == ErrorCode::OutOfMemory);
        CHECK(game.features->IsActive("Fish"));
    }

    CHECK(finished && failures != 0);
    // 첫 게임의 요청은 그대로다.
    REQUIRE(game.Frame());
    CHECK(game.Count<Part>(hero) == 1);
    REQUIRE(game.Reach("Fish", State::Installed));
    CHECK(game.Count<Part>(hero) == 0);
}

} // namespace game_feature_instance_tests_file
