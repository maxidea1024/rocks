#include "GameFeatureGameScene.h"
#include "GameFeatureLogCapture.h"

#include <Base/InitializerList.h>
#include <TestSupport/Test.h>

// 끄기를 붙잡는 token의 시험이다(Docs/Design/ModularGameplay 6.5절): 여럿, 붙잡힌 동안의 요청,
// 되돌리기, 기대는 기능, 오래 붙잡을 때의 경고, 엔진 종료와 그 뒤의 token.
using namespace rocks;

namespace game_feature_hold_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::FeatureGameOptions;
using game_feature_test::FeatureLog;
using game_feature_test::GameFeatureLogs;
using State = GameFeatureState;

// 모든 token이 풀려야 내려간다. 그동안 상태는 Active이지만 켜져 있는 것은 아니다.
TEST(GameFeatureHold_WaitsForEveryToken) {
    FeatureGame game("holds");
    REQUIRE(game.Add("Fish", "", "ab") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Reach("Fish", State::Active));
    game.log.Clear();
    game.log.holdAt = "*";
    REQUIRE(game.Go("Fish", State::Loaded, "down") == ErrorCode::None);
    REQUIRE(game.Frame(3));
    CHECK(game.log.Took("Fish.b-on Fish.a-on"));
    CHECK(game.IsAt("Fish", State::Active) && !game.features->IsActive("Fish"));
    CHECK(game.features->At(0).waiting);
    StringBuilder<> text(game.disk.env.allocator);
    REQUIRE(game.features->Describe(text));
    CHECK(text.View().Contains("Fish: Active (target Loaded); kept on by: Fish.b, Fish.a"));

    REQUIRE(game.log.holds.Size() == 2);
    game.log.holds[0].Reset();
    CHECK(!game.log.holds[0].IsValid());
    // 두 번 놓아도 된다.
    game.log.holds[0].Reset();
    REQUIRE(game.Frame(2));
    CHECK(game.log.Took(""));
    // 옮긴 token이 붙잡는다.
    GameFeatureHold moved = Move(game.log.holds[1]);
    CHECK(moved.IsValid() && !game.log.holds[1].IsValid());
    game.log.holds.Clear();
    REQUIRE(game.Frame(2));
    CHECK(game.log.Took(""));
    moved = GameFeatureHold();
    CHECK(game.log.Took(""));
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish=Loaded down:ok"));
}

// 붙잡힌 동안 다시 켜라고 하면, 다 내려간 뒤 다시 켠다.
TEST(GameFeatureHold_ReactivatesAfterTheRelease) {
    FeatureGame game("reactivate");
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Reach("Fish", State::Active));
    game.log.holdAt = "Fish.a";
    REQUIRE(game.Go("Fish", State::Installed, "down") == ErrorCode::None);
    REQUIRE(game.Frame());
    game.log.Clear();
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(3));
    CHECK(game.log.Took("down:Cancelled"));
    CHECK(!game.features->IsActive("Fish"));
    game.log.holds.Clear();
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish=Loaded Fish.a+on Fish=Active up:ok"));
}

// 켜다가 실패한 되돌리기도 붙잡힌다. 풀릴 때까지 다시 켜지 않는다.
TEST(GameFeatureHold_KeepsAFailedActivation) {
    FeatureGame game("rollback");
    REQUIRE(game.Add("Fish", "", "ab") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Reach("Fish", State::Loaded));
    game.log.Clear();
    game.log.holdAt = "Fish.a";
    game.log.failAt = "Fish.b";
    game.log.failHook = FeatureLog::Hook::Activating;
    game.log.failure = ErrorCode::Busy;
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish.a+on Fish.b+on Fish.a-on Fish!Active:Busy up:Busy"));
    CHECK(game.IsAt("Fish", State::Loaded) && game.features->At(0).waiting);

    game.log.failure = ErrorCode::None;
    REQUIRE(game.Go("Fish", State::Active, "again") == ErrorCode::None);
    REQUIRE(game.Frame(2));
    CHECK(game.log.Took(""));
    game.log.holds.Clear();
    REQUIRE(game.Frame());
    CHECK(game.log.Took("Fish.a+on Fish.b+on Fish=Active again:ok"));

    // 붙잡힌 되돌리기 뒤에 내려가는 것도 기다린다.
    REQUIRE(game.Reach("Fish", State::Installed) == false);
    CHECK(game.IsAt("Fish", State::Active));
    game.log.holds.Clear();
    REQUIRE(game.Frame());
    CHECK(game.IsAt("Fish", State::Installed));
}

// 붙잡힌 기능이 기대는 기능도 켜진 채 남는다.
TEST(GameFeatureHold_KeepsDependenciesOn) {
    FeatureGame game("holddeps");
    REQUIRE(game.Add("Fish", "Dock") != nullptr);
    REQUIRE(game.Add("Dock") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Reach("Fish", State::Active));
    game.log.Clear();
    game.log.holdAt = "Fish.a";
    REQUIRE(game.Go("Dock", State::Installed, "down") == ErrorCode::None);
    REQUIRE(game.Frame(3));
    CHECK(game.log.Took("Fish.a-on"));
    CHECK(game.features->IsActive("Dock"));
    game.log.holds.Clear();
    REQUIRE(game.Frame());
    CHECK(game.IsAt("Fish", State::Installed) && game.IsAt("Dock", State::Installed));
    CHECK(game.log.Text().EndsWith("Dock=Installed down:ok"));
}

// 오래 붙잡으면 이유를 한 번 경고한다. 0이면 경고하지 않는다.
TEST(GameFeatureHold_WarnsOnce) {
    constexpr uint32 LongFrames = 20;
    for (const bool warns : {true, false}) {
        GameFeatureLogs logs;
        LogInstallScope installed(logs.system);
        FeatureGame game("warning");
        REQUIRE(game.Add("Fish") != nullptr);
        FeatureGameOptions options;
        // 시험 엔진의 한 프레임은 1/60초다. 30 ms는 두 프레임이다.
        options.holdWarning = warns ? "30" : "0";
        REQUIRE(game.Start(options));
        REQUIRE(game.Reach("Fish", State::Active));
        game.log.holdAt = "Fish.a";
        REQUIRE(game.Go("Fish", State::Installed) == ErrorCode::None);
        REQUIRE(game.Frame(2));
        logs.Pump();
        CHECK(logs.text.Count("still kept from turning off") == 0);
        REQUIRE(game.Frame());
        logs.Pump();
        CHECK(logs.text.Count("Warning: Fish is still kept from turning off") == (warns ? 1 : 0));
        CHECK(logs.text.Text().Contains("Fish.a") == warns);
        REQUIRE(game.Frame(LongFrames));
        logs.Pump();
        CHECK(logs.text.Count("still kept from turning off") == (warns ? 1 : 0));

        // 다음 끄기는 다시 잰다.
        game.log.holds.Clear();
        REQUIRE(game.Frame());
        REQUIRE(game.IsAt("Fish", State::Installed));
        game.log.holds.Clear();
        REQUIRE(game.Reach("Fish", State::Active));
        logs.text.Clear();
        REQUIRE(game.Go("Fish", State::Installed) == ErrorCode::None);
        REQUIRE(game.Frame(LongFrames));
        logs.Pump();
        CHECK(logs.text.Count("still kept from turning off") == (warns ? 1 : 0));
        game.log.holds.Clear();
        REQUIRE(game.Stop());
    }
}

// 엔진이 끝날 때는 기다리지 않고 이유를 남긴다. token은 엔진보다 오래 살아도 된다.
TEST(GameFeatureHold_ShutdownDoesNotWait) {
    GameFeatureLogs logs;
    LogInstallScope installed(logs.system);
    FeatureGame game("holdstop");
    REQUIRE(game.Add("Fish") != nullptr);
    REQUIRE(game.Start());
    REQUIRE(game.Reach("Fish", State::Active));
    game.log.Clear();
    game.log.holdAt = "Fish.a";
    REQUIRE(game.Go("Fish", State::Installed, "down") == ErrorCode::None);
    REQUIRE(game.Frame());
    REQUIRE(game.Stop());
    CHECK(game.log.Took("Fish.a-on Fish=Loaded Fish.a-load Fish=Registered Fish.a-reg Fish.a-make "
                        "Fish=Installed down:ShuttingDown"));
    logs.Pump();
    CHECK(logs.text.Count("Info: Fish turns off without waiting") == 1);
    REQUIRE(game.log.holds.Size() == 1);
    CHECK(game.log.holds[0].IsValid());
    game.log.holds.Clear();
}

} // namespace game_feature_hold_tests_file
