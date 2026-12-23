// 면적 그림자 시험(Docs/Design/Ignis 14.11.8·14.11.12절): 반쯤 가린 rect 광원의 가시 비율을
// 입체각의 해석 값과 견주고, 광원마다 표본열이 다른지, 크기 없는 광원과 무관을 본다.
#include <Core/Math/MathUtility.h>
#include <math.h>

#include "BakeShadowTestScene.h"

namespace rocks::ignis::test::bake_area_shadow_tests_file {

namespace {

constexpr uint32 Resolution = 34;
constexpr float HalfSize = 32.0f;
constexpr float Far = 200.0f;
constexpr float LightHeight = 100.0f;
constexpr float LightHalfSize = 10.0f;
constexpr uint32 Samples = 64;

BakeLight& AddPanel(BakeShadowTestScene& scene) noexcept {
    constexpr float Radius = 1000.0f;
    BakeLight& light =
        scene.AddStationary(BakeLightType::Rect, Vec3(0.0f, 0.0f, LightHeight), Radius);
    light.sourceWidth = 2.0f * LightHalfSize;
    light.sourceHeight = 2.0f * LightHalfSize;
    light.useAreaShadowsForStationaryLight = true;
    return light;
}

// 원점에서 본 높이 LightHeight의 사각형 [0, x] × [0, y]의 입체각이다(부호가 있다).
double CornerAngle(double x, double y) noexcept {
    const double height = LightHeight;
    return atan(x * y / (height * sqrt(x * x + y * y + height * height)));
}

// 바닥의 점 (x, y)에서 본 광원 가운데 X가 from 이상인 부분의 입체각이다.
double AngleOf(double x, double y, double from) noexcept {
    const double half = LightHalfSize;
    return CornerAngle(half - x, half - y) - CornerAngle(from - x, half - y) -
           CornerAngle(half - x, -half - y) + CornerAngle(from - x, -half - y);
}

} // namespace

// 가림판이 x < 0을 덮는다. 광원과 바닥의 가운데 높이라 바닥의 x에서는 광원의 −x 이상만 보인다. 한
// 칸의 texel을 모두 더한 비율이 해석 값과 표준오차 4배 안에서 같다.
TEST(BakeAreaShadow_HalfCoveredPanelMatchesSolidAngle) {
    constexpr double StandardErrors = 4.0;
    constexpr uint32 Rows = Resolution - 2;
    BakeShadowTestScene scene(Resolution, HalfSize);
    scene.Scene().settings.stationaryLightShadowSamples = Samples;
    scene.AddOccluder(-Far, 0.0f, -Far, Far);
    (void)AddPanel(scene);
    REQUIRE(scene.Bake());
    REQUIRE(scene.Data().lights.Size() == 1);
    CHECK(scene.Data().lights[0].state == BakeShadowState::AreaShadow);
    uint32 partial = 0;
    for (uint32 x = 1; x + 1 < Resolution; ++x) {
        const double centerX = scene.CenterOf(x);
        double actual = 0.0;
        double expected = 0.0;
        for (uint32 y = 1; y + 1 < Resolution; ++y) {
            const double centerY = scene.CenterOf(y);
            const double from =
                math::Clamp(-centerX, -double{LightHalfSize}, double{LightHalfSize});
            const double value = scene.Value(0, x, y);
            REQUIRE(value >= 0.0);
            // 저장한 값은 비율의 제곱근이다.
            actual += value * value / Rows;
            expected += AngleOf(centerX, centerY, from) /
                        AngleOf(centerX, centerY, -double{LightHalfSize}) / Rows;
        }

        // 반올림과 texel 안에서 휘는 만큼이다.
        constexpr double Slack = 1.0e-3;
        const double error = sqrt(expected * (1.0 - expected) / (double{Rows} * Samples));
        CHECK(math::Abs(actual - expected) <= StandardErrors * error + Slack);
        partial += expected > 0.1 && expected < 0.9 ? 1 : 0;
    }

    CHECK(partial > 4);
}

// 같은 자리의 광원 둘은 굽기 키가 달라 서로 다른 표본을 쓴다.
TEST(BakeAreaShadow_LightsUseDifferentSequences) {
    BakeShadowTestScene scene(Resolution, HalfSize);
    scene.Scene().settings.stationaryLightShadowSamples = Samples;
    scene.AddOccluder(-Far, 0.0f, -Far, Far);
    (void)AddPanel(scene);
    (void)AddPanel(scene);
    REQUIRE(scene.Bake());
    REQUIRE(scene.Data().lights.Size() == 2);
    REQUIRE(scene.Data().lights[1].channel == 1);
    uint32 different = 0;
    for (usize texel = 0; texel < scene.Data().channels[0].Size(); ++texel) {
        different += scene.Data().channels[0][texel] != scene.Data().channels[1][texel] ? 1 : 0;
    }

    CHECK(different > Resolution);

    // 다시 구우면 같은 값이다.
    Array<float> first(scene.Memory());
    REQUIRE(first.TryAppend(scene.Data().channels[0].View()));
    REQUIRE(scene.Bake(true));
    CHECK(platform::MemoryCompare(first.Data(), scene.Data().channels[0].Data(),
                                  first.Size() * sizeof(float)) == 0);
}

// 크기가 없는 광원은 texel마다 광선 하나다.
TEST(BakeAreaShadow_PointLightUsesOneSample) {
    BakeShadowTestScene scene(Resolution, HalfSize);
    scene.Scene().settings.stationaryLightShadowSamples = Samples;
    scene.AddOccluder(-Far, 0.0f, -Far, Far);
    BakeLight& light =
        scene.AddStationary(BakeLightType::Point, Vec3(0.0f, 0.0f, LightHeight), 1000.0f);
    light.useAreaShadowsForStationaryLight = true;
    REQUIRE(scene.Bake());
    CHECK(scene.OccluderRays() == uint64{Resolution - 2} * (Resolution - 2));
    for (uint32 y = 1; y + 1 < Resolution; ++y) {
        for (uint32 x = 1; x + 1 < Resolution; ++x) {
            CHECK(scene.Value(0, x, y) == (scene.CenterOf(x) > 0.0f ? 1.0f : 0.0f));
        }
    }
}

TEST(BakeAreaShadow_CoveredAllocationIsIrrelevant) {
    BakeShadowTestScene scene(Resolution, HalfSize);
    scene.AddOccluder(-Far, Far, -Far, Far);
    (void)AddPanel(scene);
    REQUIRE(scene.Bake());
    REQUIRE(scene.Data().lights.Size() == 1);
    CHECK(scene.Data().lights[0].state == BakeShadowState::Irrelevant);
    CHECK(scene.Data().channels[0].IsEmpty());
}

} // namespace rocks::ignis::test::bake_area_shadow_tests_file
