#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Renderer/RayTracedGiSettings.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <TestSupport/Test.h>

// 광선 추적 GI(Docs/Design/RayScene 9.3절)의 설정 시험이다. 그림은 Sandbox 장면 RG가 본다.
using namespace rocks;
using namespace rocks::render;

namespace ray_traced_gi_tests_file {

// CVar가 0 이상이면 view의 값보다 먼저다. view의 값만 1–8로 자른다.
TEST(RayTracedGi_BouncesComeFromTheViewOrTheCVar) {
    RayTracedGiSettings settings;
    CHECK(settings.maxBounces < 0);
    CHECK(RayTracedGiBouncesOf(settings, 0) == 1 && RayTracedGiBouncesOf(settings, 1) == 1);
    CHECK(RayTracedGiBouncesOf(settings, 8) == 8 && RayTracedGiBouncesOf(settings, 9) == 8);
    settings.maxBounces = 0;
    CHECK(RayTracedGiBouncesOf(settings, 5) == 0);
    settings.maxBounces = 20;
    CHECK(RayTracedGiBouncesOf(settings, 1) == 20);
    settings.maxBounces = 1000;
    CHECK(RayTracedGiBouncesOf(settings, 1) == 64);
}

// 홀수 크기의 마지막 줄도 광선이 있다.
TEST(RayTracedGi_SampleSizeCoversTheView) {
    const auto sized = [](IntVec2 size, uint32 downsample, int32 x, int32 y) noexcept {
        const IntVec2 made = RayTracedGiSizeOf(size, downsample);
        return made.x == x && made.y == y;
    };
    const IntVec2 even(240, 180);
    const IntVec2 odd(241, 179);
    CHECK(sized(even, 1, 240, 180) && sized(even, 2, 120, 90));
    CHECK(sized(odd, 1, 241, 179) && sized(odd, 2, 121, 90));
    CHECK(sized(odd, 0, 241, 179));
    CHECK(sized(IntVec2(1, 1), 2, 1, 1));
    CHECK(sized(IntVec2(0, 180), 2, 0, 0) && sized(IntVec2(240, -1), 2, 0, 0));
}

TEST(RayTracedGiSettings_FromCVars) {
    {
        test::config::ConfigFixture fixture(test::config::DevelopmentRules());
        config::ConfigContext& context = fixture.Context();
        REQUIRE(RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        CHECK(RendererSystemSettingsFromCVars().rayTracedGi == RayTracedGiSettings{});
    }

    test::config::ConfigFixture fixture(test::config::DevelopmentRules());
    config::ConfigContext& context = fixture.Context();
    REQUIRE(RegisterRendererSettings(context));
    const char* const assignments[][2] = {{"render.ray_traced_gi.enabled", "false"},
                                          {"render.ray_traced_gi.downsample", "1"},
                                          {"render.ray_traced_gi.max_bounces", "3"},
                                          {"render.ray_traced_gi.max_ray_intensity", "50"},
                                          {"render.ray_traced_gi.temporal", "false"},
                                          {"render.ray_traced_gi.temporal_history", "12"},
                                          {"render.ray_traced_gi.temporal_depth_threshold", "0.25"},
                                          {"render.ray_traced_gi.spatial_passes", "3"},
                                          {"render.ray_traced_gi.spatial_samples", "6"},
                                          {"render.ray_traced_gi.spatial_radius", "0.125"},
                                          {"render.ray_traced_gi.spatial_normal_angle", "30"},
                                          {"render.ray_traced_gi.spatial_depth_threshold", "0.5"},
                                          {"render.ray_traced_gi.visibility", "false"},
                                          {"render.ray_traced_gi.filter", "false"},
                                          {"render.ray_traced_gi.filter_radius", "0.0625"},
                                          {"render.ray_traced_gi.filter_samples", "12"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    const char* const refused[][2] = {{"render.ray_traced_gi.downsample", "3"},
                                      {"render.ray_traced_gi.max_bounces", "-2"},
                                      {"render.ray_traced_gi.max_bounces", "65"},
                                      {"render.ray_traced_gi.spatial_passes", "5"},
                                      {"render.ray_traced_gi.spatial_samples", "17"},
                                      {"render.ray_traced_gi.filter_samples", "0"}};
    for (const auto& assignment : refused) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    RayTracedGiSettings expected;
    expected.enabled = expected.temporal = expected.visibility = expected.filter = false;
    expected.downsample = 1;
    expected.maxBounces = 3;
    expected.maxRayIntensity = 50.0f;
    expected.temporalHistory = 12;
    expected.temporalDepthThreshold = 0.25f;
    expected.spatialPasses = 3;
    expected.spatialSamples = 6;
    expected.spatialRadius = 0.125f;
    expected.spatialNormalAngle = 30.0f;
    expected.spatialDepthThreshold = 0.5f;
    expected.filterRadius = 0.0625f;
    expected.filterSamples = 12;
    CHECK(RendererSystemSettingsFromCVars().rayTracedGi == expected);
}

} // namespace ray_traced_gi_tests_file
