#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/Test.h>
#include <UiRender/BackdropBlurPlan.h>

// 배경 흐림 Dual Kawase 사슬 계획 시험이다(Docs/Design/UiToolkit 18.9절 6). 기대값은 UE 5.8
// SlatePostProcessor.cpp 식을 배정밀도로 따로 계산한 값이다(float 오차 허용).
namespace rocks::ui {

namespace {

constexpr float Tolerance = 1.0e-4f;

bool BlurPlanNear(float actual, float expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance;
}

struct ConfigurationRow {
    float sigma;
    uint32 levels;
    uint32 steps;
    float downsampleOffset;
    float resampleOffset;
    float nearWeight;
    float farWeight;
    float nearOffset;
    float farOffset;
    float sideX;
    float sideY;
};

// σ 구간마다 한 줄 이상이다: 흐림 없음, 한 pass(≤ 0.8), 두 pass(< 4/3 — 아래·가운데·위 식),
// 단계 1(같은 크기 0·1·2), 단계 2·3·4.
constexpr ConfigurationRow ConfigurationRows[] = {
    {0.2f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    {0.5f, 0, 1, 0.212994f, 0.212994f, 0, 0, 0, 0, 0, 0},
    {0.7f, 0, 1, 0.427178f, 0.427178f, 0, 0, 0, 0, 0, 0},
    {0.85f, 0, 2, 0.274777f, 0.433576f, 0, 0, 0, 0, 0, 0},
    {1.0f, 0, 2, 0.460147f, 0.460147f, 0, 0, 0, 0, 0, 0},
    {1.2f, 0, 2, 0.562938f, 0.649293f, 0, 0, 0, 0, 0, 0},
    {1.5f, 1, 0, 7.0f / 9.0f, 0, 0.447588f, 0.109536f, 0.369110f, -0.75f, 0.368824f, -0.75f},
    {2.5f, 1, 1, 7.0f / 9.0f, 0.545333f, 0.370479f, 0.153691f, 0.548162f, -0.938639f, 0.550442f,
     -0.933745f},
    {3.0f, 1, 2, 7.0f / 9.0f, 0.598125f, 0.370479f, 0.153691f, 0.548162f, -0.938639f, 0.550442f,
     -0.933745f},
    {5.0f, 2, 1, 7.0f / 9.0f, 0.382185f, 0.370479f, 0.153691f, 0.548162f, -0.938639f, 0.550442f,
     -0.933745f},
    {8.0f, 3, 0, 7.0f / 9.0f, 0, 0.404134f, 0.133002f, 0.471487f, -0.842468f, 0.472363f,
     -0.840084f},
    {20.0f, 4, 1, 7.0f / 9.0f, 0.261560f, 0.370479f, 0.153691f, 0.548162f, -0.938639f, 0.550442f,
     -0.933745f}};

} // namespace

TEST(UiRender_KawaseConfigurationMatchesUe) {
    for (const ConfigurationRow& row : ConfigurationRows) {
        const KawaseBlurConfiguration config = MakeKawaseBlurConfiguration(row.sigma);
        CHECK(config.downsampleLevels == row.levels);
        CHECK(config.lowestLevelSteps == row.steps);
        CHECK(BlurPlanNear(config.downsampleOffset, row.downsampleOffset));
        CHECK(BlurPlanNear(config.resampleOffset, row.resampleOffset));
        CHECK(BlurPlanNear(config.upsample.nearWeight, row.nearWeight));
        CHECK(BlurPlanNear(config.upsample.farWeight, row.farWeight));
        CHECK(BlurPlanNear(config.upsample.nearOffset, row.nearOffset));
        CHECK(BlurPlanNear(config.upsample.farOffset, row.farOffset));
        CHECK(BlurPlanNear(config.upsample.sideOffsets.x, row.sideX));
        CHECK(BlurPlanNear(config.upsample.sideOffsets.y, row.sideY));
    }

    // NaN·음수는 흐림 없음, 아주 큰 σ는 단계 상한이다.
    CHECK(MakeKawaseBlurConfiguration(platform::PlatformMath::QuietNaN<float>()).lowestLevelSteps ==
          0);
    CHECK(MakeKawaseBlurConfiguration(-1.0f).downsampleLevels == 0);
    CHECK(MakeKawaseBlurConfiguration(1.0e30f).downsampleLevels == MaxKawaseDownsampleLevels);
}

TEST(UiRender_BackdropBlurStrengthFollowsUeKernelRule) {
    struct Row {
        float strength;
        int32 kernel;
        uint32 downsample;
        float sigma;
    };
    // kernel = round(3 × 세기) 또는 지정 값. 9 초과면 2, 64 이상 3, 96 이상 4배다.
    const Row rows[] = {{3.0f, -1, 1, 3.0f},          {3.2f, -1, 2, 1.6f},   {21.0f, -1, 2, 10.5f},
                        {21.4f, -1, 3, 21.4f / 3.0f}, {31.8f, -1, 3, 10.6f}, {32.0f, -1, 4, 8.0f},
                        {1.0f, 10, 2, 0.5f},          {40.0f, 9, 1, 40.0f},  {1.0f, 96, 4, 0.25f},
                        {0.2f, -1, 1, 0.5f},          {0.0f, -1, 1, 0.5f}};
    for (const Row& row : rows) {
        auto made = MakeBackdropBlurStrength(row.strength, row.kernel);
        REQUIRE(made);
        CHECK(made.Value().downsample == row.downsample);
        CHECK(BlurPlanNear(made.Value().sigma, row.sigma));
    }

    CHECK(MakeBackdropBlurStrength(-1.0f, -1).Error() == ErrorCode::InvalidArgument);
    CHECK(MakeBackdropBlurStrength(platform::PlatformMath::QuietNaN<float>(), -1).Error() ==
          ErrorCode::InvalidArgument);
}

TEST(UiRender_BackdropBlurPlanStagesRestoreInputSize) {
    // 세기 8: kernel 24 → 2배, σ 4 → 단계 2, 같은 크기 0(가장 작은 단계 σ 1.80 ≤ 2).
    auto plan = PlanBackdropBlur(321, 200, 8.0f, -1);
    REQUIRE(plan);
    const BackdropBlurPlan& value = plan.Value();
    CHECK(value.strength.downsample == 2);
    REQUIRE(value.passCount == 5);
    const struct {
        BackdropBlurPassKind kind;
        uint32 width;
        uint32 height;
        float scale;
        float offset;
    } expected[] = {{BackdropBlurPassKind::Resample, 161, 100, 2.0f, 0.0f},
                    {BackdropBlurPassKind::Resample, 81, 50, 2.0f, 7.0f / 9.0f},
                    {BackdropBlurPassKind::Resample, 41, 25, 2.0f, 7.0f / 9.0f},
                    {BackdropBlurPassKind::Upsample, 81, 50, 0.5f, 0.0f},
                    {BackdropBlurPassKind::Upsample, 161, 100, 0.5f, 0.0f}};
    for (uint32 index = 0; index < value.passCount; ++index) {
        CHECK(value.passes[index].kind == expected[index].kind);
        CHECK(value.passes[index].width == expected[index].width);
        CHECK(value.passes[index].height == expected[index].height);
        CHECK(BlurPlanNear(value.passes[index].inputScale, expected[index].scale));
        CHECK(BlurPlanNear(value.passes[index].sampleOffset, expected[index].offset));
    }

    CHECK(value.resultWidth == 161);
    CHECK(value.resultHeight == 100);

    // 세기 1(σ 1): 다운샘플 없이 같은 크기 두 pass, 간격은 두 식 값이다.
    auto small = PlanBackdropBlur(9, 7, 1.0f, -1);
    REQUIRE(small);
    REQUIRE(small.Value().passCount == 2);
    CHECK(small.Value().passes[0].width == 9);
    CHECK(small.Value().passes[0].height == 7);
    CHECK(BlurPlanNear(small.Value().passes[0].sampleOffset, 0.460147f));
    CHECK(BlurPlanNear(small.Value().passes[1].sampleOffset, 0.460147f));
    CHECK(small.Value().resultWidth == 9);

    // 세기 32(4배): 1×1 영역도 크기 1 아래로 줄이지 않는다.
    auto tiny = PlanBackdropBlur(1, 1, 32.0f, -1);
    REQUIRE(tiny);
    for (uint32 index = 0; index < tiny.Value().passCount; ++index) {
        CHECK(tiny.Value().passes[index].width == 1);
        CHECK(tiny.Value().passes[index].height == 1);
    }

    CHECK(PlanBackdropBlur(0, 5, 2.0f, -1).Error() == ErrorCode::InvalidArgument);
    CHECK(PlanBackdropBlur(5, 5, -2.0f, -1).Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::ui
