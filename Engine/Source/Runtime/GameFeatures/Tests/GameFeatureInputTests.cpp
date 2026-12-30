#include "GameFeatureGameScene.h"
#include "GameFeatureLogCapture.h"

#include <Base/InitializerList.h>
#include <GameFeatures/GameFeatureActionAddInputContexts.generated.h>
#include <GameFeatures/GameFeatureActionAddInputContexts.h>
#include <Gameplay/GameInstance.generated.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/LocalPlayer.generated.h>
#include <Gameplay/Player.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <TestSupport/Test.h>

// 입력 컨텍스트를 주는 action의 시험이다(Docs/Design/ModularGameplay 7.3절). 컨텍스트와 항목은
// 쿠킹한 에셋에서 읽는다.
using namespace rocks;

namespace game_feature_input_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::GameFeatureLogs;
using State = GameFeatureState;

namespace {

constexpr uint64 Casting = FeatureGame::FirstInputContextId;
constexpr uint64 Reeling = Casting + 1;

// 엔진이 끝난 뒤 남은 것을 볼 필요가 없으므로 index번째 PlayerController를 그때마다 찾는다.
ObjectHandle ControllerAt(FeatureGame& game, usize index) noexcept {
    const auto* const gameplay = game.Current().GetSubsystem<GameplayWorldSubsystem>();
    return index < gameplay->Controllers().Size() ? gameplay->Controllers()[index] : ObjectHandle{};
}

bool Has(FeatureGame& game, uint64 context, usize player = 0) noexcept {
    const auto has = game.Current().With<PlayerController>(
        ControllerAt(game, player), [context](const PlayerController& value) noexcept {
            return value.HasInputContext(asset_test::FixedId(context));
        });
    return has && has.Value();
}

// 첫 LocalPlayer의 키 설정에 context가 등록되었는지다.
bool IsInSettings(FeatureGame& game, uint64 context) noexcept {
    const auto registered = game.WithGame([context](GameInstance& instance) noexcept {
        return instance.WithLocalPlayer(instance.LocalPlayerAt(0),
                                        [context](LocalPlayer& player) noexcept {
                                            return player.InputSettings().IsContextRegistered(
                                                asset_test::FixedId(context).value);
                                        });
    });
    return registered && registered.Value();
}

// 게임이 스스로 context를 넣는다.
bool GiveByGame(FeatureGame& game, uint64 context) noexcept {
    AssetManager& assets = game.engine->GetSubsystem<EngineAssetsSubsystem>()->Manager();
    auto lease = assets.AcquireResidentLease(asset_test::FixedId(context));
    if (!lease) {
        return false;
    }

    const auto given = game.Current().With<PlayerController>(
        ControllerAt(game, 0), [&](PlayerController& player) noexcept {
            return player.AddInputContext(assets, Move(lease.Value()), 0);
        });
    return given.IsOk();
}

bool AddFish(FeatureGame& game, StringView initial = "Installed") noexcept {
    const FeatureGame::InputEntry entries[] = {{.context = Casting, .priority = 3},
                                               {.context = Reeling, .registerWithSettings = false}};
    return game.AddInputContext(Casting) && game.AddInputContext(Reeling, true) &&
           game.Add("Fish", "", "", initial) != nullptr && game.AddInputContexts("Fish", entries);
}

// 검사 결과가 expected인지다. 비면 문제가 없어야 한다.
bool Says(std::initializer_list<uint64> contexts, StringView path, StringView expected) noexcept {
    asset_test::AssetEnv env;
    Allocator& allocator = env.allocator;
    GameFeatureActionAddInputContexts action(allocator);
    for (const uint64 context : contexts) {
        GameFeatureInputContextEntry entry(allocator);
        CHECK(context == 0 || entry.context.TryAssign(asset_test::FixedId(context), path));
        CHECK(action.contexts.TryPushBack(Move(entry)));
    }

    StringBuilder<256> problem(allocator);
    const auto valid = action.Validate(*env.target, problem);
    return problem.View() == expected &&
           (expected.IsEmpty() ? valid.IsOk()
                               : !valid && valid.Error() == ErrorCode::InvalidArgument);
}

} // namespace

// 켜면 있던 플레이어와 새 플레이어가 받고, 끄면 모두 사라지고, 다시 켜면 다시 받는다. 설정에는 켠
// 항목만 등록한다.
TEST(GameFeatureInput_FollowsTheFeature) {
    FeatureGame game("inputfollow");
    REQUIRE(AddFish(game) && game.Start({.play = true}));
    CHECK(!Has(game, Casting) && !Has(game, Reeling));
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(Has(game, Casting) && Has(game, Reeling));
    CHECK(IsInSettings(game, Casting) && !IsInSettings(game, Reeling));
    REQUIRE(game.WithGame([](GameInstance& instance) noexcept {
        auto made = instance.CreateLocalPlayer(1);
        return made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    }));
    CHECK(Has(game, Casting, 1) && Has(game, Reeling, 1));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(!Has(game, Casting) && !Has(game, Reeling) && !Has(game, Casting, 1));
    CHECK(!IsInSettings(game, Casting));
    REQUIRE(game.Reach("Fish", State::Active));
    CHECK(Has(game, Casting) && Has(game, Reeling, 1));
    // 끄면 에셋도 놓는다.
    REQUIRE(game.Reach("Fish", State::Installed));
    CHECK(!Has(game, Casting));
}

// 시작 때 켜는 기능과 다음 맵이다. 새 PlayerController가 다시 받는다.
TEST(GameFeatureInput_EveryMap) {
    FeatureGame game("inputmaps");
    REQUIRE(AddFish(game, "Active") && game.Start({.warm = false, .play = true}));
    CHECK(Has(game, Casting) && Has(game, Reeling));
    REQUIRE(game.OpenNext());
    CHECK(Has(game, Casting) && Has(game, Reeling));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(!Has(game, Casting) && !Has(game, Reeling));
}

// 접속한 사람의 PlayerController에는 넣지 않는다.
TEST(GameFeatureInput_LocalPlayersOnly) {
    GameFeatureLogs logs;
    FeatureGame game("inputremote");
    game.game.netMode = NetMode::DedicatedServer;
    REQUIRE(AddFish(game, "Active") && game.Start({.play = true}));
    ObjectRegistry& objects = game.engine->Objects();
    auto remote = objects.NewObject<Player>(objects.OwnerAccess(), ObjectTypeIdOf<Player>());
    REQUIRE(remote);
    const ObjectHandle player = remote.Value().Handle();
    REQUIRE(game.WithGame(
        [player](GameInstance& instance) noexcept { return instance.LoginPlayer(player); }));
    REQUIRE(!ControllerAt(game, 0).IsNull());
    CHECK(!Has(game, Casting) && !Has(game, Reeling));
    logs.Pump();
    CHECK(logs.text.Count("Error: ") == 0 && logs.text.Count("Warning: ") == 0);
}

// 게임이 이미 넣은 컨텍스트다. 횟수를 세지 않는 것은 건드리지 않고 알린다. 세는 것은 함께 쓰고, 끌
// 때 게임의 몫은 남는다.
TEST(GameFeatureInput_ContextsTheGameAlreadyGave) {
    GameFeatureLogs logs;
    FeatureGame game("inputshared");
    REQUIRE(AddFish(game) && game.Start({.play = true}));
    REQUIRE(GiveByGame(game, Casting) && GiveByGame(game, Reeling));
    logs.Pump();
    logs.text.Clear();
    REQUIRE(game.Reach("Fish", State::Active));
    logs.Pump();
    CHECK(logs.text.Count("Warning: ") == 1 &&
          logs.text.Text().Contains("Fish: input context entry 0 was not added because the player "
                                    "already has the context"));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(Has(game, Casting) && Has(game, Reeling));
}

// 두 기능이 같은 컨텍스트를 준다. 세는 것은 둘 다 꺼져야 사라진다.
TEST(GameFeatureInput_SharedByTwoFeatures) {
    FeatureGame game("inputtwo");
    REQUIRE(AddFish(game, "Active"));
    const FeatureGame::InputEntry entry{.context = Reeling};
    REQUIRE(game.Add("Rain", "", "", "Active") != nullptr &&
            game.AddInputContexts("Rain", Span<const FeatureGame::InputEntry>(&entry, 1)));
    REQUIRE(game.Start({.play = true}));
    REQUIRE(Has(game, Reeling));
    REQUIRE(game.Reach("Fish", State::Loaded));
    CHECK(!Has(game, Casting) && Has(game, Reeling));
    REQUIRE(game.Reach("Rain", State::Loaded));
    CHECK(!Has(game, Reeling));
}

// 데이터 검사가 자리와 이유를 말한다.
TEST(GameFeatureInput_ValidatesEntries) {
    CHECK(Says({}, "", ""));
    CHECK(Says({Casting, Reeling}, "", ""));
    CHECK(Says({Casting, 0}, "", "input context entry 1 has no input context"));
    CHECK(Says({Casting, Reeling, Casting}, "",
               "input context entries 0 and 2 name the same context"));
    CHECK(Says({Casting}, "Inner",
               "input context entry 0 names an object inside an asset; choose an input context "
               "asset"));
}

} // namespace game_feature_input_tests_file
