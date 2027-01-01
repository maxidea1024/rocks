#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/RendererSystemSettings.h>
#include <Renderer/ShadowSetup.h>
#include <Renderer/VirtualShadowSettings.h>
#include <Renderer/VolumetricFogGrid.h>
#include <TestSupport/Test.h>

// 그림자 품질 묶음 quality.shadow의 시험이다(Docs/Design/VirtualShadows 13.5절): 등급마다의 값,
// 기본 등급과 설정의 기본값, 직접 정한 값이 남는 것, 없는 등급.
using namespace rocks;
using namespace rocks::render;

namespace shadow_quality_group_tests_file {

constexpr StringView GroupName = "quality.shadow";

struct Level {
    uint32 quality;
    uint32 cascades;
    uint32 maxResolution;
    uint32 csmResolution;
    float casterRadius;
    float distanceScale;
    float transitionScale;
    float preshadowFactor;
    bool fog;
    uint32 fogPixels;
    uint32 fogSlices;
    uint32 fogSamples;
    uint32 pages;
    float sunBias;
    VirtualShadowResolutionBias localBias;
    VirtualShadowRayCounts sunRays;
    VirtualShadowRayCounts localRays;
};

// 안개를 끈 등급은 안개의 격자를 정하지 않으므로 변수의 기본값(8, 128, 4)이 남는다.
constexpr Level Levels[QualityGroupLevels] = {{0,
                                               1,
                                               512,
                                               512,
                                               0.06f,
                                               0.6f,
                                               0.0f,
                                               0.5f,
                                               false,
                                               8,
                                               128,
                                               4,
                                               512,
                                               0.0f,
                                               {1.0f, 2.0f},
                                               {0, 2},
                                               {0, 2}},
                                              {3,
                                               1,
                                               1024,
                                               1024,
                                               0.05f,
                                               0.7f,
                                               0.25f,
                                               0.5f,
                                               false,
                                               8,
                                               128,
                                               4,
                                               512,
                                               0.0f,
                                               {1.0f, 2.0f},
                                               {4, 2},
                                               {4, 2}},
                                              {5,
                                               4,
                                               1024,
                                               2048,
                                               0.04f,
                                               0.85f,
                                               0.8f,
                                               0.5f,
                                               true,
                                               16,
                                               64,
                                               4,
                                               2048,
                                               0.0f,
                                               {0.0f, 1.0f},
                                               {8, 4},
                                               {4, 4}},
                                              {5,
                                               4,
                                               2048,
                                               2048,
                                               0.01f,
                                               1.0f,
                                               1.0f,
                                               1.0f,
                                               true,
                                               8,
                                               128,
                                               4,
                                               4096,
                                               -1.5f,
                                               {0.0f, 1.0f},
                                               {8, 4},
                                               {8, 4}},
                                              {5,
                                               4,
                                               4096,
                                               4096,
                                               0.0f,
                                               1.0f,
                                               1.0f,
                                               1.0f,
                                               true,
                                               4,
                                               128,
                                               16,
                                               8192,
                                               -1.5f,
                                               {0.0f, 0.0f},
                                               {16, 8},
                                               {16, 8}}};

bool Matches(const RendererSystemSettings& read, const Level& level) noexcept {
    const ShadowSettings& shadows = read.shadows;
    const VirtualShadowSettings& pages = read.virtualShadows;
    const VolumetricFogSettings& fog = read.volumetricFog;
    return shadows.quality == level.quality && shadows.csmMaxCascades == level.cascades &&
           shadows.maxResolution == level.maxResolution &&
           shadows.csmResolution == level.csmResolution &&
           shadows.casterRadiusThreshold == level.casterRadius &&
           shadows.distanceScale == level.distanceScale &&
           shadows.csmTransitionScale == level.transitionScale &&
           shadows.objectPreshadowResolutionFactor == level.preshadowFactor &&
           fog.enabled == level.fog && fog.gridPixelSize == level.fogPixels &&
           fog.gridSizeZ == level.fogSlices &&
           fog.historyMissSupersampleCount == level.fogSamples && pages.maxPages == level.pages &&
           pages.directionalBias == VirtualShadowResolutionBias{level.sunBias, level.sunBias} &&
           pages.localBias == level.localBias && pages.directionalRays == level.sunRays &&
           pages.localRays == level.localRays;
}

// 등급 하나를 준 새 설정이다. 시작을 끝낸 뒤의 값을 읽는다.
struct Fixture {
    explicit Fixture(StringView level = {}) noexcept : settings(test::config::DevelopmentRules()) {
        ready = RegisterRendererSettings(settings.Context()).IsOk() &&
                (level.IsEmpty() || Assign(GroupName, level)) && settings.Context().Sync().IsOk() &&
                settings.Context().CompleteStartup().IsOk();
    }

    bool Assign(StringView name, StringView value) noexcept {
        return settings.Context()
            .AddAssignment(config::ConfigLayer::Session, "test", name, value)
            .IsOk();
    }

    test::config::ConfigFixture settings;
    bool ready = false;
};

TEST(ShadowQualityGroup_LevelsSetTheTable) {
    const char* const names[QualityGroupLevels] = {"0", "1", "2", "3", "4"};
    for (int32 index = 0; index < QualityGroupLevels; ++index) {
        Fixture fixture(names[index]);
        REQUIRE(fixture.ready);
        const RendererSystemSettings read = RendererSystemSettingsFromCVars();
        CHECK(Matches(read, Levels[index]));
        // 묶음은 기능을 켜고 끄지 않고, 상관없는 값을 바꾸지 않는다.
        const VirtualShadowSettings defaults;
        CHECK(!read.virtualShadows.enabled && read.virtualShadows.cache);
        CHECK(read.virtualShadows.normalBias == defaults.normalBias);
        CHECK(read.virtualShadows.screenRayLength == defaults.screenRayLength);
    }
}

// 등급을 주지 않으면 기본 등급이고, 설정의 기본값과 같다.
TEST(ShadowQualityGroup_DefaultLevelMatchesTheStructs) {
    Fixture fixture;
    REQUIRE(fixture.ready);
    const RendererSystemSettings read = RendererSystemSettingsFromCVars();
    CHECK(Matches(read, Levels[DefaultQualityGroupLevel]));
    CHECK(Matches(RendererSystemSettings{}, Levels[DefaultQualityGroupLevel]));
}

// 실행 중에 등급을 바꾸면 묶인 값이 모두 따라오고, 사용자가 따로 정한 값은 남는다.
TEST(ShadowQualityGroup_ChangesAtRuntimeAndKeepsUserValues) {
    Fixture fixture("4");
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Assign("render.virtual_shadows.max_pages", "1024"));
    REQUIRE(fixture.Assign("render.shadow.csm.max_resolution", "256"));
    REQUIRE(fixture.settings.Context().Sync());
    Level expected = Levels[4];
    expected.pages = 1024;
    expected.csmResolution = 256;
    CHECK(Matches(RendererSystemSettingsFromCVars(), expected));

    REQUIRE(fixture.Assign(GroupName, "1"));
    REQUIRE(fixture.settings.Context().Sync());
    expected = Levels[1];
    expected.pages = 1024;
    expected.csmResolution = 256;
    CHECK(Matches(RendererSystemSettingsFromCVars(), expected));
    CHECK(!fixture.Assign(GroupName, "5") && !fixture.Assign(GroupName, "-1"));
}

} // namespace shadow_quality_group_tests_file
