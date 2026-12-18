#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Engine/SplashSettings.h>
#include <TestSupport/Test.h>

using namespace rocks;
namespace splash_settings_tests_file {

// 기본값은 설계 10절과 같다: 켬, 게임 제목·막대 켬, 진행 문구 끔, 경로·글자 빔.
TEST(SplashSettings_DefaultsMatchTheDesign) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterSplashSettings(context));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const SplashSettingValues values = ReadSplashSettings();
    CHECK(values.enabled);
    CHECK(values.gameShowTitle);
    CHECK(values.gameShowProgressBar);
    // 개발 빌드는 진행 문구를 보이고 Release는 UE 게임처럼 끈다(6.3절, 개정 10).
    CHECK(values.gameShowProgressText == !IsReleaseBuild);
    CHECK(values.gameImage.IsEmpty());
    CHECK(values.gameTitle.IsEmpty());
    CHECK(values.gameCopyright.IsEmpty());
    CHECK(values.strataImage.IsEmpty());
    CHECK(values.strataCopyright.IsEmpty());
    CHECK(values.minimumSeconds == 2.0f);
}

// 프로젝트·세션 층 값이 읽힌다(부팅 값 — 시작 전 대입).
TEST(SplashSettings_AssignmentsAreRead) {
    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(RegisterSplashSettings(context));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "ui.splash.enabled", "false"));
    // 기본값의 반대를 넣어 층 대입이 읽히는지 본다(기본은 빌드 구성마다 다르다).
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "ui.splash.game.show_progress_text",
                                  IsReleaseBuild ? "true" : "false"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "ui.splash.game.title",
                                  "My Game"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "ui.splash.game.image",
                                  "{ProjectDir}/Art/Splash.png"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", "ui.splash.min_seconds",
                                  "0.5"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    const SplashSettingValues values = ReadSplashSettings();
    CHECK(values.minimumSeconds == 0.5f);
    CHECK(!values.enabled);
    CHECK(values.gameShowProgressText == IsReleaseBuild);
    CHECK(values.gameTitle == "My Game");
    CHECK(values.gameImage == "{ProjectDir}/Art/Splash.png");
}

} // namespace splash_settings_tests_file
