#include <Base/Compiler.h>

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Plume/PlumeDataSetLayout.h>
#include <Plume/PlumeRibbonGeneration.h>
#include <Plume/PlumeRibbonGenerationConfig.h>
#include <Plume/PlumeRibbonLayout.h>
#include <Plume/PlumeRibbonRendererProperties.h>
#include <Plume/PlumeRibbonTessellationSettings.h>
#include <Plume/PlumeRibbonTessellationSmoothing.h>
#include <Plume/PlumeRibbonVertexData.h>
#include <PlumeTestFixtures/PlumeHandSystem.h>
#include <TestSupport/Test.h>

#include "PlumeRibbonTestParticles.h"

// PU7b Ribbon 설정·평활 시험이다(Docs/Design/Plume/10-Renderers/10.15-Pu7bRibbonVertexData.ko.md
// 10.15.4·10.15.7·10.15.11절 — UE InitializeTessellation·FNiagaraRibbonGenerationConfig·
// 평활 식을 손으로 푼 값): 최소 각 올림·라디안, 자동·고정·끔 판정, curve tension 상한, 비틀림·U
// 덮어쓰기 판정, 평활 첫·둘째·빈 프레임, AcosFast.
namespace plume_ribbon_tessellation_tests_file {

using namespace rocks;
using namespace rocks::plume_ribbon_test;

namespace {

constexpr float BelowOneDegree = 0.5f;
constexpr float DefaultAngleDegrees = 15.0f;
constexpr float NegativeAngleDegrees = -5.0f;
constexpr int32 ChangedFactor = 7;
constexpr int32 ChangedMaxRibbons = 9;
constexpr float HalfTension = 0.5f;
constexpr float NegativeTension = -0.3f;
constexpr uint32 DynamicParam1Mask = 0xF0u;
// 평활 첫 프레임 합(길이 4 — 제곱 합 8·각 합 2·비틀림 합 1·폭 합 6)과 손으로 푼 값이다.
constexpr float FirstTotal = 4.0f;
constexpr float FirstLengthSum = 8.0f;
constexpr float FirstAngleSum = 2.0f;
constexpr float FirstTwistSum = 1.0f;
constexpr float FirstWidthSum = 6.0f;
constexpr float FirstAngle = 0.5f;
constexpr float FirstLength = 2.0f;
// 2 / sin(0.5).
constexpr float FirstCurvature = 4.171659f;
constexpr float FirstTwist = 0.25f;
constexpr float FirstWidth = 1.5f;
// 둘째 프레임 합(길이 4 — 제곱 합 4·각 합 0.4·비틀림 합 0.4·폭 합 2)과 기울기 0.5로 섞은 값이다.
constexpr float SecondLengthSum = 4.0f;
constexpr float SecondAngleSum = 0.4f;
constexpr float SecondTwistSum = 0.4f;
constexpr float SecondWidthSum = 2.0f;
constexpr float SecondAngle = 0.3f;
// 1 / sin(0.1) — 이전(4.17)보다 커서 그대로다.
constexpr float SecondCurvature = 10.0166855f;
constexpr float SecondTwist = 0.175f;
constexpr float SecondWidth = 1.0f;
// 길이가 1보다 작으면 나누지 않는다.
constexpr float ShortTotal = 0.5f;
constexpr float ShortAngleSum = 0.25f;
// AcosFast(0.5)와 AcosFast(−0.5) = π − AcosFast(0.5)이다.
constexpr float AcosHalf = 1.0553603f;
constexpr float AcosNegativeHalf = 2.0862324f;

PlumeRibbonTessellationSettings Settings(PlumeRibbonRendererProperties& ribbon,
                                         float degrees) noexcept {
    ribbon.tessellationAngle = degrees;
    return PlumeMakeRibbonTessellationSettings(ribbon);
}

void Fill(PlumeRibbonVertexData& data, float total, float lengthSum, float angleSum, float twistSum,
          float widthSum) noexcept {
    data.Clear();
    data.totalSegmentLength = total;
    data.averageSegmentLength = lengthSum;
    data.averageSegmentAngle = angleSum;
    data.averageTwistAngle = twistSum;
    data.averageWidth = widthSum;
}

} // namespace

// tessellation 설정: 값 복사, 최소 각 (0, 1)도는 1도로 올린 뒤 라디안이다.
TEST(Plume_RibbonTessellationSettings) {
    PlumeRibbonRendererProperties ribbon(plume_hand_test::TestAllocator());
    PlumeRibbonTessellationSettings settings = Settings(ribbon, DefaultAngleDegrees);
    CHECK(settings.mode == PlumeRibbonTessellationMode::Automatic);
    CHECK(settings.customFactor == ribbon.tessellationFactor && !settings.useConstantFactor);
    CHECK(settings.screenSpace);
    CHECK(Near(settings.minAngleRadians, math::DegreesToRadians(DefaultAngleDegrees)));
    CHECK(Near(Settings(ribbon, BelowOneDegree).minAngleRadians, math::DegreesToRadians(1.0f)));
    CHECK(Near(Settings(ribbon, 1.0f).minAngleRadians, math::DegreesToRadians(1.0f)));
    CHECK(Settings(ribbon, 0.0f).minAngleRadians == 0.0f);
    CHECK(Near(Settings(ribbon, NegativeAngleDegrees).minAngleRadians,
               math::DegreesToRadians(NegativeAngleDegrees)));

    ribbon.tessellationMode = PlumeRibbonTessellationMode::Custom;
    ribbon.tessellationFactor = ChangedFactor;
    ribbon.useConstantFactor = true;
    ribbon.screenSpaceTessellation = false;
    settings = Settings(ribbon, DefaultAngleDegrees);
    CHECK(settings.mode == PlumeRibbonTessellationMode::Custom);
    CHECK(settings.customFactor == ChangedFactor && settings.useConstantFactor);
    CHECK(!settings.screenSpace);
}

// 정점 자료 설정: 자동·고정·끔 판정, curve tension 상한 0.99(음수는 그대로), layout 값 복사.
TEST(Plume_RibbonGenerationConfig) {
    PlumeRibbonRendererProperties ribbon(plume_hand_test::TestAllocator());
    PlumeDataSetLayout particles;
    REQUIRE(particles.AddVariable(PositionName, PlumeTypes::Position));
    REQUIRE(particles.AddVariable(RibbonIdName, PlumeTypes::Int));
    REQUIRE(particles.AddVariable("Particles.DynamicMaterialParameter1", PlumeTypes::Vec4));
    PlumeRibbonLayout layout(plume_hand_test::TestAllocator());
    REQUIRE(layout.Build(ribbon, particles, plume_renderer_test::FireContext(true), RibbonLabel));

    ribbon.maxNumRibbons = ChangedMaxRibbons;
    PlumeRibbonGenerationConfig config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
    CHECK(config.wantsAutomaticTessellation && !config.wantsConstantTessellation);
    CHECK(config.curveTension == 0.0f);
    CHECK(config.maxNumRibbons == ChangedMaxRibbons);
    CHECK(config.ribbonIdKind == PlumeRibbonIdKind::Int);
    CHECK(config.materialParamValidMask == DynamicParam1Mask);
    CHECK(config.preciseMotionVectors);
    CHECK(!config.hasTwist && !config.hasCustomU0 && !config.hasCustomU1);

    ribbon.tessellationMode = PlumeRibbonTessellationMode::Custom;
    config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
    CHECK(config.wantsAutomaticTessellation && !config.wantsConstantTessellation);
    ribbon.useConstantFactor = true;
    config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
    CHECK(!config.wantsAutomaticTessellation && config.wantsConstantTessellation);
    ribbon.tessellationMode = PlumeRibbonTessellationMode::Disabled;
    config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
    CHECK(!config.wantsAutomaticTessellation && !config.wantsConstantTessellation);

    for (const float tension : {0.0f, HalfTension, NegativeTension}) {
        ribbon.curveTension = tension;
        CHECK(PlumeMakeRibbonGenerationConfig(ribbon, layout).curveTension == tension);
    }

    ribbon.curveTension = 1.0f;
    CHECK(PlumeMakeRibbonGenerationConfig(ribbon, layout).curveTension ==
          PlumeRibbonMaxCurveTension);
}

// 비틀림은 Twist·Width 열이 모두 있어야, U 덮어쓰기는 켬과 열이 모두 있어야 참이다.
TEST(Plume_RibbonGenerationConfigFlags) {
    PlumeRibbonRendererProperties ribbon(plume_hand_test::TestAllocator());
    PlumeDataSetLayout twistOnly;
    REQUIRE(twistOnly.AddVariable(PositionName, PlumeTypes::Position));
    REQUIRE(twistOnly.AddVariable(TwistName, PlumeTypes::Float));
    PlumeDataSetLayout both;
    REQUIRE(both.AddVariable(PositionName, PlumeTypes::Position));
    REQUIRE(both.AddVariable(TwistName, PlumeTypes::Float));
    REQUIRE(both.AddVariable(WidthName, PlumeTypes::Float));
    REQUIRE(both.AddVariable(U0OverrideName, PlumeTypes::Float));
    PlumeRibbonLayout layout(plume_hand_test::TestAllocator());
    REQUIRE(layout.Build(ribbon, twistOnly, plume_renderer_test::FireContext(false), RibbonLabel));
    CHECK(!PlumeMakeRibbonGenerationConfig(ribbon, layout).hasTwist);
    REQUIRE(layout.Build(ribbon, both, plume_renderer_test::FireContext(false), RibbonLabel));
    PlumeRibbonGenerationConfig config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
    CHECK(config.hasTwist && !config.preciseMotionVectors);
    // 열이 있어도 켜지 않으면 거짓, 켜도 열이 없는 채널(U1)은 거짓이다.
    CHECK(!config.hasCustomU0);
    ribbon.uv0Settings.enablePerParticleUOverride = true;
    ribbon.uv1Settings.enablePerParticleUOverride = true;
    REQUIRE(layout.Build(ribbon, both, plume_renderer_test::FireContext(false), RibbonLabel));
    config = PlumeMakeRibbonGenerationConfig(ribbon, layout);
    CHECK(config.hasCustomU0 && !config.hasCustomU1);
}

// 평활 첫 프레임은 지금 값, 둘째 프레임은 길이 비율로 더 큰 쪽에 기운다. 비틀림 값은 비틀림이
// 있을 때만 바뀐다. 자료의 합은 평균으로 바뀐다.
TEST(Plume_RibbonTessellationSmoothing) {
    PlumeRibbonVertexData data(plume_hand_test::TestAllocator());
    PlumeRibbonTessellationSmoothing smoothing;
    Fill(data, FirstTotal, FirstLengthSum, FirstAngleSum, FirstTwistSum, FirstWidthSum);
    PlumeUpdateRibbonTessellationSmoothing(data, true, smoothing);
    CHECK(Near(data.averageSegmentAngle, FirstAngle));
    CHECK(Near(data.averageSegmentLength, FirstLength));
    CHECK(Near(data.averageTwistAngle, FirstTwist) && Near(data.averageWidth, FirstWidth));
    CHECK(Near(smoothing.angle, FirstAngle));
    CHECK(Near(smoothing.curvature, FirstCurvature));
    CHECK(Near(smoothing.twistAngle, FirstTwist));
    CHECK(Near(smoothing.twistCurvature, FirstWidth));
    CHECK(smoothing.totalSegmentLength == FirstTotal);

    Fill(data, FirstTotal, SecondLengthSum, SecondAngleSum, SecondTwistSum, SecondWidthSum);
    PlumeUpdateRibbonTessellationSmoothing(data, true, smoothing);
    CHECK(Near(smoothing.angle, SecondAngle));
    CHECK(Near(smoothing.curvature, SecondCurvature));
    CHECK(Near(smoothing.twistAngle, SecondTwist));
    CHECK(Near(smoothing.twistCurvature, SecondWidth));

    // 비틀림이 없으면 비틀림 두 값과 자료의 비틀림 합이 그대로다.
    const PlumeRibbonTessellationSmoothing before = smoothing;
    Fill(data, FirstTotal, FirstLengthSum, FirstAngleSum, FirstTwistSum, FirstWidthSum);
    PlumeUpdateRibbonTessellationSmoothing(data, false, smoothing);
    CHECK(smoothing.twistAngle == before.twistAngle);
    CHECK(smoothing.twistCurvature == before.twistCurvature);
    CHECK(data.averageTwistAngle == FirstTwistSum && data.averageWidth == FirstWidthSum);

    // 길이 1 미만은 나누지 않는다.
    PlumeRibbonTessellationSmoothing fresh;
    Fill(data, ShortTotal, FirstLengthSum, ShortAngleSum, FirstTwistSum, FirstWidthSum);
    PlumeUpdateRibbonTessellationSmoothing(data, true, fresh);
    CHECK(data.averageSegmentAngle == ShortAngleSum && fresh.angle == ShortAngleSum);

    // 길이 0 프레임은 모두 0이다.
    Fill(data, 0.0f, FirstLengthSum, FirstAngleSum, FirstTwistSum, FirstWidthSum);
    PlumeUpdateRibbonTessellationSmoothing(data, true, smoothing);
    CHECK(smoothing.angle == 0.0f && smoothing.curvature == 0.0f);
    CHECK(smoothing.twistAngle == 0.0f && smoothing.twistCurvature == 0.0f);
    CHECK(smoothing.totalSegmentLength == 0.0f);
}

// AcosFast는 0·±1에서 정확하고 그 사이는 UE 1차 다항식 값이다.
TEST(Plume_RibbonAcosFast) {
    CHECK(PlumeRibbonAcosFast(1.0f) == 0.0f);
    CHECK(PlumeRibbonAcosFast(0.0f) == math::HalfPi<float>);
    CHECK(PlumeRibbonAcosFast(-1.0f) == math::Pi<float>);
    CHECK(Near(PlumeRibbonAcosFast(0.5f), AcosHalf));
    CHECK(Near(PlumeRibbonAcosFast(-0.5f), AcosNegativeHalf));
}

} // namespace plume_ribbon_tessellation_tests_file
