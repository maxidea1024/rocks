// 식생 설정과 콘솔 변수의 시험(Docs/Design/Foliage 2.2절, 8.7절): 기본값, 범위 밖 층의 거부, 품질
// 묶음이 밀도를 바꾸고 직접 정한 값이 묶음보다 강한지.
#include <Config/Tests/ConfigTestSupport.h>
#include <Foliage/FoliageConsoleSettings.h>
#include <Foliage/FoliageConsoleValues.h>
#include <Foliage/FoliageModule.h>
#include <Foliage/FoliageSettings.generated.h>
#include <Foliage/FoliageSettings.h>
#include <TestSupport/Test.h>

namespace rocks::test::foliage_settings_tests_file {

namespace {

bool GridSizeIsValid(int32 size) noexcept {
    FoliageSettings settings;
    settings.gridSize = size;
    return FoliageSettings::Validate(settings).IsOk();
}

} // namespace

TEST(Foliage_SettingsValidateGridSize) {
    // 월드 스트리밍 셀의 기본 크기와 같다.
    CHECK(FoliageSettings{}.gridSize == 12800);
    CHECK(GridSizeIsValid(12800));
    CHECK(GridSizeIsValid(FoliageSettings::MinGridSize));
    CHECK(GridSizeIsValid(FoliageSettings::MaxGridSize));
    CHECK(!GridSizeIsValid(FoliageSettings::MinGridSize - 1));
    CHECK(!GridSizeIsValid(FoliageSettings::MaxGridSize + 1));
    CHECK(!GridSizeIsValid(0));
    CHECK(!GridSizeIsValid(-12800));
}

TEST(Foliage_SettingsRegisterUnderEngineFoliageSection) {
    config::ConfigFixture fixture;
    REQUIRE(RegisterFoliageTypes(fixture.registration));
    config::ConfigContext& context = fixture.Context();
    REQUIRE(context.RegisterSettings<FoliageSettings>());
    REQUIRE(context.AddLayerText(config::ConfigLayer::Engine, "Engine.json5", "Engine", "<engine>",
                                 R"({ "Foliage": { "gridSize": 25600 } })"));
    REQUIRE(context.Sync());
    CHECK(context.Get<FoliageSettings>().gridSize == 25600);
    CHECK(fixture.Rejects(config::ConfigLayer::Project, "Engine",
                          R"({ "Foliage": { "gridSize": 100 } })"));
    REQUIRE(context.Sync());
    CHECK(context.Get<FoliageSettings>().gridSize == 25600);
}

TEST(Foliage_QualityGroupScalesDensity) {
    config::ConfigFixture fixture(config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(foliage::RegisterFoliageConsoleSettings(context));
    REQUIRE(context.Sync() && context.CompleteStartup());
    CHECK(FoliageConsoleValues::Current() == FoliageConsoleValues{});

    constexpr const char* Commands[] = {"quality.foliage 0", "quality.foliage 1",
                                        "quality.foliage 2", "quality.foliage 3"};
    constexpr float Densities[] = {0.0f, 0.4f, 0.8f, 1.0f};
    for (usize level = 0; level < 4; ++level) {
        REQUIRE(context.ExecuteConsoleLine(Commands[level], nullptr));
        REQUIRE(context.Sync());
        CHECK(FoliageConsoleValues::Current().densityScale == Densities[level]);
    }

    REQUIRE(context.ExecuteConsoleLine("foliage.density_scale 0.25", nullptr));
    REQUIRE(context.ExecuteConsoleLine("foliage.cull_distance_scale 0.5", nullptr));
    REQUIRE(context.ExecuteConsoleLine("foliage.discard_on_load true", nullptr));
    REQUIRE(context.ExecuteConsoleLine("foliage.max_instances_per_frame 100", nullptr));
    REQUIRE(context.Sync());
    const FoliageConsoleValues expected{.densityScale = 0.25f,
                                        .cullDistanceScale = 0.5f,
                                        .discardOnLoad = true,
                                        .maxInstancesPerFrame = 100};
    CHECK(FoliageConsoleValues::Current() == expected);
    REQUIRE(context.ExecuteConsoleLine("quality.foliage 0", nullptr));
    REQUIRE(context.Sync());
    CHECK(FoliageConsoleValues::Current().densityScale == 0.25f);
}

} // namespace rocks::test::foliage_settings_tests_file
