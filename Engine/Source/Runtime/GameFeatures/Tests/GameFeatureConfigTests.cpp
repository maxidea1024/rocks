#include "GameFeatureGameScene.h"
#include "GameFeatureLogCapture.h"

#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <TestSupport/Test.h>

// 기능 플러그인의 설정 파일 시험이다(Docs/Design/ModularGameplay 7.1절). 값은 설정 fixture의
// Render.RenderGraph.maxPasses로 본다(코드 기본값 64).
using namespace rocks;

namespace game_feature_config_tests_file {

using game_feature_test::FeatureGame;
using game_feature_test::FeatureLog;
using game_feature_test::GameFeatureLogs;
using State = GameFeatureState;

namespace {

constexpr uint32 DefaultPasses = 64;
constexpr StringView RenderFile = "Config/Render.json5";
constexpr StringView FivePasses = "{RenderGraph: {maxPasses: 5}}";

uint32 Passes(FeatureGame& game) noexcept {
    return static_cast<uint32>(game.settings.Graph().maxPasses);
}

} // namespace

// Registered인 동안만 듣는다. action은 등록할 때도, 등록을 풀 때도 기능의 값을 본다.
TEST(GameFeatureConfig_AppliesWhileRegistered) {
    FeatureGame game("configsteps");
    REQUIRE(game.Add("Fish") != nullptr && game.AddFile("Fish", RenderFile, FivePasses));
    uint32 seen = 0;
    game.log.Watch([&](FeatureLog::Hook hook, StringView) noexcept {
        if (hook == FeatureLog::Hook::Registering || hook == FeatureLog::Hook::Unregistering) {
            CHECK(Passes(game) == 5);
            ++seen;
        }
    });
    REQUIRE(game.Start());
    CHECK(Passes(game) == DefaultPasses);
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(game.Reach("Fish", State::Registered));
        CHECK(Passes(game) == 5);
        REQUIRE(game.Reach("Fish", State::Active));
        CHECK(Passes(game) == 5);
        REQUIRE(game.Reach("Fish", State::Installed));
        CHECK(Passes(game) == DefaultPasses);
    }

    CHECK(seen == 4);
}

// 나중에 등록한 기능이 이기고, 그것이 떠나면 앞 기능의 값이 드러난다.
TEST(GameFeatureConfig_LaterFeatureWins) {
    FeatureGame game("configtwo");
    REQUIRE(game.Add("Fish") != nullptr && game.AddFile("Fish", RenderFile, FivePasses));
    REQUIRE(game.Add("Rain") != nullptr &&
            game.AddFile("Rain", RenderFile, "{RenderGraph: {maxPasses: 6}}"));
    REQUIRE(game.Start());
    REQUIRE(game.Reach("Rain", State::Registered) && game.Reach("Fish", State::Registered));
    CHECK(Passes(game) == 5);
    REQUIRE(game.Reach("Fish", State::Installed));
    CHECK(Passes(game) == 6);
    REQUIRE(game.Stop());
    CHECK(Passes(game) == DefaultPasses);
}

// 사용자와 명령줄의 값은 기능보다 세다.
TEST(GameFeatureConfig_SessionValueWins) {
    FeatureGame game("configsession");
    REQUIRE(game.Add("Fish") != nullptr && game.AddFile("Fish", RenderFile, FivePasses));
    REQUIRE(game.Start());
    REQUIRE(game.settings.Context().AddAssignment(config::ConfigLayer::Session, "test",
                                                  "Render.RenderGraph.maxPasses", "7"));
    REQUIRE(game.Reach("Fish", State::Registered));
    CHECK(Passes(game) == 7);
    REQUIRE(game.Reach("Fish", State::Installed));
    CHECK(Passes(game) == 7);
}

// 틀린 파일이 있으면 등록이 실패하고 맞는 파일의 값도 남지 않는다. 로그가 자리를 말한다.
TEST(GameFeatureConfig_RejectedFileStopsTheRegistration) {
    GameFeatureLogs logs;
    FeatureGame game("configbad");
    REQUIRE(game.Add("Fish") != nullptr && game.AddFile("Fish", RenderFile, FivePasses) &&
            game.AddFile("Fish", "Config/Game.json5", "{Gameplay: {livez: 1}}"));
    REQUIRE(game.Start());
    REQUIRE(game.Go("Fish", State::Active, "up") == ErrorCode::None);
    REQUIRE(game.Frame(3));
    CHECK(game.log.Took("Fish.a+make Fish.a-make Fish!Registered:InvalidArgument "
                        "up:InvalidArgument"));
    CHECK(game.IsAt("Fish", State::Installed) && Passes(game) == DefaultPasses);
    CHECK(game.features->LastError("Fish") == "its settings files could not be applied");
    logs.Pump();
    CHECK(logs.text.Text().Contains("Plugins/Fish/Config/Game.json5:1:"));
}

// 등록 hook이 실패해도 값이 남지 않는다.
TEST(GameFeatureConfig_FailedHookRemovesTheValues) {
    FeatureGame game("confighook");
    REQUIRE(game.Add("Fish") != nullptr && game.AddFile("Fish", RenderFile, FivePasses));
    REQUIRE(game.Start());
    game.log.failAt = "Fish.a";
    game.log.failHook = FeatureLog::Hook::Registering;
    game.log.failure = ErrorCode::NotFound;
    REQUIRE(game.Go("Fish", State::Registered) == ErrorCode::None && game.Frame(3));
    CHECK(game.IsAt("Fish", State::Installed) && Passes(game) == DefaultPasses);
}

} // namespace game_feature_config_tests_file
