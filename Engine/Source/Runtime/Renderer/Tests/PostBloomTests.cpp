#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostBloom.h>
#include <Renderer/PostLocalExposure.h>
#include <TestSupport/Test.h>

// RS6b bloom 계획·커널 CPU 참조 시험이다(Docs/Design/Renderer 29.7절 — UE GetBlurRadius·
// Compute1DGaussianFilterKernel·GetDownscaledRect). 기대값은 UE 기본값에서 손으로 계산한다.
using namespace rocks;

namespace post_bloom_tests_file {

namespace {

constexpr double Tolerance = 1.0e-12;
// float 설정값(0.3f 등)을 거친 반경의 허용이다.
constexpr double RadiusTolerance = 1.0e-6;

bool Near(double actual, double expected, double tolerance = Tolerance) noexcept {
    return math::Abs(actual - expected) <= tolerance * math::Max(1.0, math::Abs(expected));
}

double Gaussian(double x, double radius) noexcept {
    return platform::PlatformMath::Exp(-16.7 * (x / radius) * (x / radius));
}

bool SizeIs(IntVec2 size, int32 x, int32 y) noexcept {
    return size.x == x && size.y == y;
}

} // namespace

// 반경 1: 표본 i = −1(texel −1·0을 묶음)과 i = 1(마지막 — 짝 없음) 둘이다.
TEST(Renderer_PostBloomKernelRadiusOne) {
    render::BloomKernel kernel;
    render::ComputeBloomKernel(1.0, kernel);
    REQUIRE(kernel.count == 2);
    const double edge = Gaussian(1.0, 1.0);
    const double sum = 1.0 + 2.0 * edge;
    CHECK(Near(kernel.offsets[0], -1.0 + 1.0 / (1.0 + edge)));
    CHECK(Near(kernel.weights[0], (1.0 + edge) / sum));
    CHECK(Near(kernel.offsets[1], 1.0));
    CHECK(Near(kernel.weights[1], edge / sum));
    // 반경 0.5도 정수 반경 1(올림)이다 — 끝 가중은 exp(−16.7 × 4).
    render::ComputeBloomKernel(0.5, kernel);
    REQUIRE(kernel.count == 2);
    CHECK(Near(kernel.weights[1], Gaussian(1.0, 0.5) / (1.0 + 2.0 * Gaussian(1.0, 0.5))));
}

// 반경 2.5: 정수 반경 3 → i = −3, −1, 1, 3. 가중 합 1, 위치는 짝의 무게 중심이다.
TEST(Renderer_PostBloomKernelPairs) {
    render::BloomKernel kernel;
    render::ComputeBloomKernel(2.5, kernel);
    REQUIRE(kernel.count == 4);
    double sum = 0.0;
    for (uint32 sample = 0; sample < kernel.count; ++sample) {
        sum += kernel.weights[sample];
    }

    CHECK(Near(sum, 1.0));
    const double w0 = Gaussian(-1.0, 2.5);
    const double w1 = Gaussian(0.0, 2.5);
    CHECK(Near(kernel.offsets[1], -1.0 + w1 / (w0 + w1)));
    CHECK(Near(kernel.offsets[3], 3.0));
    // 32표본 상한: 반경은 31로 자르고 i = −31, …, 31이다.
    render::ComputeBloomKernel(40.0, kernel);
    CHECK(kernel.count == render::PostBloomMaxSamples);
    CHECK(Near(kernel.offsets[render::PostBloomMaxSamples - 1], 31.0));
}

// 표본 하나가 두 texel을 bilinear로 묶으므로 출력 픽셀이 입력 texel 중심에 있을 때만 texel마다의
// 가중이 Gaussian이다(29.7절 bloom 안정). 두 texel 사이에 있으면(반 너비 가로 pass) 짝수·홀수
// texel의 가중이 갈려 밝은 점이 한 칸 움직일 때마다 번진 빛의 세기가 바뀐다.
TEST(Renderer_PostBloomKernelNeedsTexelCenters) {
    constexpr double Radius = 16.0;
    constexpr int32 Center = 40;
    constexpr int32 TexelCount = 81;
    render::BloomKernel kernel;
    render::ComputeBloomKernel(Radius, kernel);
    const auto texelWeights = [&kernel](double shift, double (&out)[TexelCount]) {
        for (double& weight : out) {
            weight = 0.0;
        }

        for (uint32 sample = 0; sample < kernel.count; ++sample) {
            const double position = Center + shift + kernel.offsets[sample];
            const int32 texel = static_cast<int32>(position);
            const double fraction = position - texel;
            out[texel] += kernel.weights[sample] * (1.0 - fraction);
            out[texel + 1] += kernel.weights[sample] * fraction;
        }
    };

    double sum = 0.0;
    for (int32 distance = -16; distance <= 16; ++distance) {
        sum += render::BloomGaussianWeight(distance, Radius);
    }

    double centered[TexelCount];
    texelWeights(0.0, centered);
    for (int32 distance = -16; distance <= 16; ++distance) {
        CHECK(
            Near(centered[Center + distance], render::BloomGaussianWeight(distance, Radius) / sum));
    }

    double between[TexelCount];
    texelWeights(0.5, between);
    double even = 0.0;
    double odd = 0.0;
    for (int32 texel = 0; texel < TexelCount; ++texel) {
        (texel % 2 == 0 ? even : odd) += between[texel];
    }

    CHECK(odd > 10.0 * even);
}

// 1280×720 기본값: 단 크기 반씩, 반경 = 폭 × 크기 × 4 × 0.005.
TEST(Renderer_PostBloomPlanDefaults) {
    render::BloomPlan plan;
    REQUIRE(render::PlanBloom(IntVec2(0, 0), IntVec2(1280, 720), render::PostSettings{}, plan));
    CHECK(SizeIs(plan.stages[0].size, 640, 360) && SizeIs(plan.stages[1].size, 320, 180));
    CHECK(SizeIs(plan.stages[2].size, 160, 90) && SizeIs(plan.stages[3].size, 80, 45));
    CHECK(SizeIs(plan.stages[4].size, 40, 23) && SizeIs(plan.stages[5].size, 20, 12));
    CHECK(Near(plan.stages[0].radius, 3.84, RadiusTolerance));
    CHECK(Near(plan.stages[1].radius, 6.4, RadiusTolerance));
    CHECK(Near(plan.stages[2].radius, 6.4, RadiusTolerance));
    CHECK(Near(plan.stages[3].radius, 16.0, RadiusTolerance));
    CHECK(Near(plan.stages[4].radius, 24.0, RadiusTolerance));
    CHECK(Near(plan.stages[5].radius, 25.6, RadiusTolerance));
    // tint = 단 tint × (1/6) × 0.675.
    CHECK(Near(plan.stages[0].tint[0], 0.3465 * 0.675 / 6.0, 1.0e-6));
    CHECK(Near(plan.stages[5].tint[2], 0.061 * 0.675 / 6.0, 1.0e-6));
    CHECK(plan.stages[0].blurred && plan.stages[5].blurred && !plan.threshold);
}

// 홀수 view 사각형(min 내림·max 올림), 1×1 바닥, 세기 0, threshold, 크기 0인 단.
TEST(Renderer_PostBloomPlanEdges) {
    render::BloomPlan plan;
    render::PostSettings settings;
    REQUIRE(render::PlanBloom(IntVec2(1, 1), IntVec2(61, 45), settings, plan));
    CHECK(SizeIs(plan.stages[0].size, 31, 23) && SizeIs(plan.stages[1].size, 16, 12));
    CHECK(SizeIs(plan.stages[4].size, 2, 2) && SizeIs(plan.stages[5].size, 1, 1));
    REQUIRE(render::PlanBloom(IntVec2(3, 5), IntVec2(10, 10), settings, plan));
    CHECK(SizeIs(plan.stages[0].size, 6, 6));
    settings.bloomSizes[2] = 0.0f;
    settings.bloomThreshold = 1.5f;
    REQUIRE(render::PlanBloom(IntVec2(0, 0), IntVec2(64, 64), settings, plan));
    CHECK(!plan.stages[2].blurred && plan.stages[3].blurred);
    CHECK(plan.threshold && plan.thresholdValue == 1.5f);
    settings.bloomThreshold = -1.0f;
    REQUIRE(render::PlanBloom(IntVec2(0, 0), IntVec2(64, 64), settings, plan));
    CHECK(!plan.threshold);
    settings.bloomIntensity = 0.0f;
    CHECK(!render::PlanBloom(IntVec2(0, 0), IntVec2(64, 64), settings, plan));
    settings = render::PostSettings{};
    settings.bloomGaussianIntensity = 0.0f;
    CHECK(!render::PlanBloom(IntVec2(0, 0), IntVec2(64, 64), settings, plan));
}

// half-res 장면 색 크기는 bloom 1단 크기와 같고(51.4.2절 PP1b1), bloom이 꺼져도 정해진다.
TEST(Renderer_PostSceneChainSizes) {
    // view 시작이 홀수 단을 만들면 UE GetDownscaledRect 반복(앞 단 크기 올림 ÷ 2가 아니다)이다.
    IntVec2 sizes[render::PostSceneChainStageCount];
    render::PostSceneChainSizes(IntVec2(4, 2), IntVec2(390, 236), sizes);
    CHECK(SizeIs(sizes[0], 195, 118));
    CHECK(SizeIs(sizes[1], 98, 60));
    CHECK(SizeIs(sizes[2], 50, 30));
    CHECK(SizeIs(sizes[3], 25, 15));
    CHECK(SizeIs(sizes[4], 13, 8));
    CHECK(SizeIs(sizes[5], 7, 4));

    // 원점이면 앞 단 크기 올림 ÷ 2와 같다.
    render::PostSceneChainSizes(IntVec2(0, 0), IntVec2(64, 33), sizes);
    CHECK(SizeIs(sizes[0], 32, 17));
    CHECK(SizeIs(sizes[1], 16, 9));
    CHECK(SizeIs(sizes[5], 1, 1));

    render::PostSceneChainSizes(IntVec2(0, 0), IntVec2(0, 4), sizes);
    CHECK(SizeIs(sizes[0], 0, 0));
    CHECK(SizeIs(sizes[5], 0, 0));
}

TEST(Renderer_PostHalfResolutionSize) {
    CHECK(SizeIs(render::PostHalfResolutionSize(IntVec2(1, 1), IntVec2(61, 45)), 31, 23));
    CHECK(SizeIs(render::PostHalfResolutionSize(IntVec2(3, 5), IntVec2(10, 10)), 6, 6));
    CHECK(SizeIs(render::PostHalfResolutionSize(IntVec2(0, 0), IntVec2(1, 1)), 1, 1));
    CHECK(SizeIs(render::PostHalfResolutionSize(IntVec2(0, 0), IntVec2(0, 4)), 0, 0));
    render::PostSettings settings;
    settings.bloomIntensity = 0.0f;
    render::BloomPlan plan;
    CHECK(!render::PlanBloom(IntVec2(0, 0), IntVec2(64, 64), settings, plan));
    CHECK(SizeIs(render::PostHalfResolutionSize(IntVec2(0, 0), IntVec2(64, 64)), 32, 32));
}

// 51.4.6절 PP1f3: GetDownscaledRect 반복 크기, 지수 사슬, 처리 해상도 bloom 계획.
TEST(Renderer_PostDownscaledSize) {
    const IntVec2 min(4, 2);
    const IntVec2 size(390, 236);
    CHECK(SizeIs(render::PostDownscaledSize(min, size, 0), 390, 236));
    CHECK(SizeIs(render::PostDownscaledSize(min, size, 1), 195, 118));
    CHECK(SizeIs(render::PostDownscaledSize(min, size, 2), 98, 60));
    CHECK(SizeIs(render::PostDownscaledSize(min, size, 3), 50, 30));
    CHECK(SizeIs(render::PostDownscaledSize(min, size, 7), 4, 2));
    CHECK(SizeIs(render::PostDownscaledSize(min, size, 8), 2, 1));
    CHECK(SizeIs(render::PostDownscaledSize(IntVec2(1, 1), IntVec2(61, 45), 2), 16, 12));
    CHECK(SizeIs(render::PostDownscaledSize(IntVec2(0, 0), IntVec2(1, 1), 3), 1, 1));
    CHECK(SizeIs(render::PostDownscaledSize(IntVec2(0, 0), IntVec2(0, 4), 2), 0, 0));
    CHECK(render::PostProcessingResolutionExponent(render::PostProcessingResolution::Half) == 1);
    CHECK(render::PostProcessingResolutionExponent(render::PostProcessingResolution::Eighth) == 3);

    // 사슬 단 i = 지수 e + i(1/4이면 단 0 = 98 × 60, 1/8이면 단 5 = 지수 8).
    IntVec2 sizes[render::PostSceneChainStageCount];
    render::PostSceneChainSizes(min, size, sizes, 2);
    CHECK(SizeIs(sizes[0], 98, 60) && SizeIs(sizes[1], 50, 30) && SizeIs(sizes[5], 4, 2));
    render::PostSceneChainSizes(min, size, sizes, 3);
    CHECK(SizeIs(sizes[0], 50, 30) && SizeIs(sizes[5], 2, 1));
    // blurred 입력 단은 늘 1/32이다(UE BlurredLumMip 4·3·2).
    CHECK(render::LocalExposureBlurredStageFor(1) == 4);
    CHECK(render::LocalExposureBlurredStageFor(2) == 3);
    CHECK(render::LocalExposureBlurredStageFor(3) == 2);

    // 1/4 bloom: 단 크기가 한 지수 작고 반경도 단 폭을 따라 반이다(UV 범위 같음).
    render::BloomPlan plan;
    REQUIRE(render::PlanBloom(IntVec2(0, 0), IntVec2(1280, 720), render::PostSettings{}, plan, 2));
    CHECK(SizeIs(plan.stages[0].size, 320, 180) && SizeIs(plan.stages[5].size, 10, 6));
    CHECK(Near(plan.stages[0].radius, 1.92, RadiusTolerance));
    CHECK(Near(plan.stages[3].radius, 8.0, RadiusTolerance));
    // 1/8: 단 0 = 160 × 90.
    REQUIRE(render::PlanBloom(IntVec2(0, 0), IntVec2(1280, 720), render::PostSettings{}, plan, 3));
    CHECK(SizeIs(plan.stages[0].size, 160, 90) && SizeIs(plan.stages[5].size, 5, 3));
    CHECK(Near(plan.stages[0].radius, 0.96, RadiusTolerance));
}

} // namespace post_bloom_tests_file
