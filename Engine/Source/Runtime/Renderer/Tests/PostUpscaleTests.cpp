#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostUpscale.h>
#include <Renderer/Upscaler.h>
#include <Renderer/ViewResolution.h>
#include <TestSupport/Test.h>

// RS6c 화면 비율·Catmull-Rom·grain 오프셋 CPU 참조 시험이다(Docs/Design/Renderer 29.8절 — UE
// ApplyResolutionFraction·QuantizeViewRectMin·GetBicubic2DCatmullRomSamples·GrainRandomFromFrame).
// 기대값은 UE 식에서 손으로 계산한다.
using namespace rocks;

namespace post_upscale_tests_file {

namespace {

constexpr double Tolerance = 1.0e-12;

bool Near(double actual, double expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance * math::Max(1.0, math::Abs(expected));
}

bool Is(IntVec2 value, int32 x, int32 y) noexcept {
    return value.x == x && value.y == y;
}

} // namespace

// 크기는 올림, min은 올림 뒤 8의 배수로 올림이다.
TEST(Renderer_ViewResolutionScale) {
    render::ScaledViewRect rect;
    REQUIRE(render::ScaleViewRect(IntVec2(0, 0), IntVec2(1280, 720), 0.5f, rect));
    CHECK(Is(rect.min, 0, 0) && Is(rect.size, 640, 360));
    // 오른쪽 칸: min 641 × 0.5 = 320.5 → 321 → 328, 폭 639 × 0.5 = 319.5 → 320.
    REQUIRE(render::ScaleViewRect(IntVec2(641, 16), IntVec2(639, 720), 0.5f, rect));
    CHECK(Is(rect.min, 328, 8) && Is(rect.size, 320, 360));
    // 홀수 크기 확대: 61 × 1.5 = 91.5 → 92, 45 × 1.5 = 67.5 → 68.
    REQUIRE(render::ScaleViewRect(IntVec2(0, 0), IntVec2(61, 45), 1.5f, rect));
    CHECK(Is(rect.size, 92, 68));
    // 100%는 그대로이고 min만 8의 배수로 올린다.
    REQUIRE(render::ScaleViewRect(IntVec2(3, 9), IntVec2(64, 48), 1.0f, rect));
    CHECK(Is(rect.min, 8, 16) && Is(rect.size, 64, 48));
    // 최소 비율에서 크기는 1 이상이다.
    REQUIRE(render::ScaleViewRect(IntVec2(0, 0), IntVec2(50, 20), 0.01f, rect));
    CHECK(Is(rect.size, 1, 1));
}

TEST(Renderer_ViewResolutionRejects) {
    render::ScaledViewRect rect;
    rect.min = IntVec2(7, 7);
    CHECK(!render::ScaleViewRect(IntVec2(0, 0), IntVec2(64, 48), 0.005f, rect));
    CHECK(!render::ScaleViewRect(IntVec2(0, 0), IntVec2(64, 48), 4.5f, rect));
    CHECK(!render::ScaleViewRect(IntVec2(0, 0), IntVec2(64, 48),
                                 platform::PlatformMath::QuietNaN<float>(), rect));
    CHECK(!render::ScaleViewRect(IntVec2(0, 0), IntVec2(0, 48), 1.0f, rect));
    CHECK(!render::ScaleViewRect(IntVec2(-1, 0), IntVec2(64, 48), 1.0f, rect));
    CHECK(Is(rect.min, 7, 7));
    // render 크기 비율: ceil(출력 × 0.01) 이상, 출력 × 4 이하.
    CHECK(render::IsViewResolutionValid(IntVec2(64, 48), IntVec2(64, 48)));
    CHECK(render::IsViewResolutionValid(IntVec2(1, 1), IntVec2(100, 100)));
    CHECK(!render::IsViewResolutionValid(IntVec2(1, 1), IntVec2(101, 100)));
    CHECK(render::IsViewResolutionValid(IntVec2(256, 192), IntVec2(64, 48)));
    CHECK(!render::IsViewResolutionValid(IntVec2(257, 192), IntVec2(64, 48)));
    CHECK(!render::IsViewResolutionValid(IntVec2(0, 48), IntVec2(64, 48)));
}

// 자동 비율: 720p 1, 1080p √(1101600 ÷ 2073600), 1440p √(1353600 ÷ 3686400), 2160p 0.5, 아주 큰
// 표시는 1/3(16:9 픽셀 수 = 높이² × 16/9).
TEST(Renderer_ViewResolutionAuto) {
    const auto fraction = [](int32 width, int32 height) noexcept {
        return static_cast<double>(
            render::AutoResolutionFraction(static_cast<int64>(width) * height));
    };
    const double tolerance = 1.0e-6;
    CHECK(math::Abs(fraction(1280, 720) - 1.0) <= tolerance);
    CHECK(math::Abs(fraction(640, 360) - 1.0) <= tolerance);
    CHECK(math::Abs(fraction(1920, 1080) - math::Sqrt(1101600.0 / 2073600.0)) <= tolerance);
    CHECK(math::Abs(fraction(2560, 1440) - math::Sqrt(1353600.0 / 3686400.0)) <= tolerance);
    CHECK(math::Abs(fraction(3840, 2160) - 0.5) <= tolerance);
    CHECK(math::Abs(fraction(15360, 8640) - 1.0 / 3.0) <= tolerance);
    CHECK(math::Abs(fraction(0, 0) - 1.0) <= tolerance);
}

// texel 중심(f = −0.5)은 가운데 표본 하나(가중 1, 그 texel 중심)다.
TEST(Renderer_PostCatmullRomTexelCenter) {
    render::CatmullRomSamples samples;
    render::ComputeCatmullRomSamples(10.5 / 64.0, 20.5 / 48.0, IntVec2(64, 48), samples);
    CHECK(Near(samples.weights[2], 1.0));
    CHECK(Near(samples.weights[0], 0.0) && Near(samples.weights[1], 0.0));
    CHECK(Near(samples.weights[3], 0.0) && Near(samples.weights[4], 0.0));
    CHECK(Near(samples.u[2], 10.5 / 64.0) && Near(samples.v[2], 20.5 / 48.0));
}

// texel 사이(f = 0): t0 = −0.0625 × 1.125, 양 끝 가중 t0, 가운데 1 − 4 t0, 가운데 위치는 두 texel
// 경계, 끝 표본은 가운데 쌍의 한 texel 바깥이다.
TEST(Renderer_PostCatmullRomBetweenTexels) {
    render::CatmullRomSamples samples;
    render::ComputeCatmullRomSamples(11.0 / 64.0, 21.0 / 48.0, IntVec2(64, 48), samples);
    const double t0 = -0.0625 * 1.125;
    CHECK(Near(samples.weights[0], t0) && Near(samples.weights[1], t0));
    CHECK(Near(samples.weights[3], t0) && Near(samples.weights[4], t0));
    CHECK(Near(samples.weights[2], 1.0 - 4.0 * t0));
    CHECK(Near(samples.u[2], 11.0 / 64.0) && Near(samples.v[2], 21.0 / 48.0));
    CHECK(Near(samples.u[0], 9.5 / 64.0) && Near(samples.u[1], 12.5 / 64.0));
    CHECK(Near(samples.v[3], 19.5 / 48.0) && Near(samples.v[4], 22.5 / 48.0));
    double sum = 0.0;
    for (uint32 sample = 0; sample < render::PostCatmullRomSampleCount; ++sample) {
        sum += samples.weights[sample];
    }

    CHECK(Near(sum, 1.0));
}

TEST(Renderer_PostGrainHalton) {
    CHECK(Near(render::PostHalton(0, 2), 0.0));
    CHECK(Near(render::PostHalton(1, 2), 0.5) && Near(render::PostHalton(3, 2), 0.75));
    CHECK(Near(render::PostHalton(2, 3), 2.0 / 3.0));
    CHECK(Near(render::PostHalton(5, 3), 2.0 / 3.0 + 1.0 / 9.0));
    double x = 1.0;
    double y = 1.0;
    render::PostGrainOffset(0, x, y);
    CHECK(Near(x, 0.0) && Near(y, 0.0));
    // 8 주기: 프레임 9는 1과 같다.
    render::PostGrainOffset(9, x, y);
    CHECK(Near(x, 0.5) && Near(y, 1.0 / 3.0));
}

// 내장 spatial 업스케일러(29.8절): 능력은 장치와 무관한 spatial·HDR 아님·비율 [0.01, 4],
// Configure는 ScaleViewRect 크기이고 범위 밖·빈 출력은 InvalidArgument다.
TEST(Renderer_SpatialUpscalerCapsAndConfigure) {
    const render::SpatialUpscaler upscaler(render::GraphicsPipelineRequest{}, 0,
                                           render::UpscaleMethod::CatmullRom);
    const render::UpscalerCaps caps = upscaler.QueryCaps(graphics::DeviceCaps{});
    CHECK(caps.supported);
    CHECK(caps.kind == render::UpscalerKind::Spatial);
    CHECK(!caps.hdrInput && !caps.needsDepth && !caps.needsMotion && !caps.needsJitter);
    CHECK(caps.minFraction == render::ViewMinResolutionFraction);
    CHECK(caps.maxFraction == render::ViewMaxResolutionFraction);

    auto plan = upscaler.Configure(render::UpscaleConfig{IntVec2(1280, 720), 0.5f});
    REQUIRE(plan);
    CHECK(Is(plan.Value().renderSize, 640, 360));
    plan = upscaler.Configure(render::UpscaleConfig{IntVec2(101, 73), 1.5f});
    REQUIRE(plan);
    CHECK(Is(plan.Value().renderSize, 152, 110));
    CHECK(upscaler.Configure(render::UpscaleConfig{IntVec2(1280, 720), 5.0f}).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(upscaler.Configure(render::UpscaleConfig{IntVec2(0, 720), 1.0f}).Error() ==
          ErrorCode::InvalidArgument);
}

// 사슬 마지막 단(29.8절 — 알파 반전 단, 46.4절 HO1): upscale이 있으면 upscale, 아니면 SMAA나 FXAA,
// 다 없으면 tone map이다.
TEST(Renderer_PostChainLastStage) {
    CHECK(render::PostChainLastStage({}) == render::PostChainStage::Tonemap);
    CHECK(render::PostChainLastStage({.fxaa = true}) == render::PostChainStage::Fxaa);
    CHECK(render::PostChainLastStage({.upscale = true}) == render::PostChainStage::Upscale);
    CHECK(render::PostChainLastStage({.fxaa = true, .upscale = true}) ==
          render::PostChainStage::Upscale);
    CHECK(render::PostChainLastStage({.smaa = true}) == render::PostChainStage::Smaa);
    CHECK(render::PostChainLastStage({.smaa = true, .upscale = true}) ==
          render::PostChainStage::Upscale);
    static_assert(render::PostChainLastStage({.fxaa = true}) == render::PostChainStage::Fxaa);
}

} // namespace post_upscale_tests_file
