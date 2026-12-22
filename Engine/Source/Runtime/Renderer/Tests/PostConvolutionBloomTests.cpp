#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PostConvolutionBloom.h>
#include <Renderer/PostConvolutionBloomGpu.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// convolution bloom의 크기 계획·커널 규칙·배율 시험이다(Docs/Design/Renderer 51.8.11절 PP5c).
using namespace rocks;

namespace post_convolution_bloom_tests_file {

namespace {

constexpr int32 LongLine = 4096;
constexpr int32 ShortLine = 2048;

render::PostSettings Convolution() noexcept {
    render::PostSettings settings;
    settings.bloomMethod = render::BloomMethod::Convolution;
    settings.bloomIntensity = 0.5f;
    return settings;
}

render::ConvolutionBloomPlan Plan(IntVec2 size, const render::PostSettings& settings,
                                  float screenPercentage = 100.0f,
                                  int32 maxLength = LongLine) noexcept {
    render::ViewBloomSettings view;
    view.screenPercentage = screenPercentage;
    render::ConvolutionBloomPlan plan;
    CHECK(render::PlanConvolutionBloom(size, settings, view, maxLength, plan));
    return plan;
}

bool Near(double actual, double expected, double tolerance = 1.0e-6) noexcept {
    return math::Abs(actual - expected) <= tolerance;
}

} // namespace

} // namespace post_convolution_bloom_tests_file

using namespace post_convolution_bloom_tests_file;

TEST(Renderer_ConvolutionBloomEnabledNeedsMethodAndIntensities) {
    render::PostSettings settings = Convolution();
    CHECK(render::ConvolutionBloomEnabled(settings));
    settings.bloomMethod = render::BloomMethod::Standard;
    CHECK(!render::ConvolutionBloomEnabled(settings));
    settings = Convolution();
    settings.bloomIntensity = 0.0f;
    CHECK(!render::ConvolutionBloomEnabled(settings));
    settings = Convolution();
    settings.convolutionBloom.intensity = 0.0f;
    CHECK(!render::ConvolutionBloomEnabled(settings));
    render::ConvolutionBloomPlan plan;
    CHECK(!render::PlanConvolutionBloom(IntVec2(64, 64), settings, render::ViewBloomSettings{},
                                        LongLine, plan));
    CHECK(!render::PlanConvolutionBloom(IntVec2(0, 64), Convolution(), render::ViewBloomSettings{},
                                        LongLine, plan));
}

TEST(Renderer_ConvolutionBloomPlanLandscapeAndPortrait) {
    // 가로: 여백 ⌈0.0665 × 1920⌉ = 128, 커널 한 변 1920.
    const render::ConvolutionBloomPlan wide = Plan(IntVec2(1920, 1080), Convolution());
    CHECK(wide.imageSize == IntVec2(1920, 1080));
    CHECK(wide.sourceExponent == 0u);
    CHECK(wide.frequencySize == IntVec2(2048, 2048));
    CHECK(!wide.verticalFirst);
    CHECK(wide.kernelPixels == 1920.0f);
    CHECK(wide.FirstImage() == 1920 && wide.SecondImage() == 1080);

    const render::ConvolutionBloomPlan tall = Plan(IntVec2(1080, 1920), Convolution());
    CHECK(tall.frequencySize == IntVec2(2048, 2048));
    CHECK(tall.verticalFirst);
    CHECK(tall.FirstLength() == 2048 && tall.FirstImage() == 1920 && tall.SecondImage() == 1080);

    // bufferScale이 0이면 여백은 커널 크기만 따른다: ⌈0.125 × 40⌉ = 5.
    render::PostSettings small = Convolution();
    small.convolutionBloom.size = 0.25f;
    small.convolutionBloom.bufferScale = 0.0f;
    const render::ConvolutionBloomPlan plan = Plan(IntVec2(40, 24), small);
    CHECK(plan.frequencySize == IntVec2(64, 32));
    CHECK(plan.verticalFirst);
    CHECK(plan.kernelPixels == 10.0f);
    CHECK(Plan(IntVec2(1, 1), Convolution()).frequencySize == IntVec2(4, 4));
}

TEST(Renderer_ConvolutionBloomPlanSourceStage) {
    const render::PostSettings settings = Convolution();
    const render::ConvolutionBloomPlan half = Plan(IntVec2(1921, 1081), settings, 50.0f);
    CHECK(half.imageSize == IntVec2(961, 541));
    CHECK(half.sourceExponent == 1u);
    CHECK(Plan(IntVec2(1920, 1080), settings, 51.0f).sourceExponent == 0u);
    CHECK(Plan(IntVec2(1920, 1080), settings, 25.0f).sourceExponent == 2u);
    CHECK(Plan(IntVec2(1920, 1080), settings, 26.0f).sourceExponent == 1u);
    CHECK(Plan(IntVec2(1920, 1080), settings, 10.0f).sourceExponent == 3u);
}

// 가장 긴 변환을 넘는 화면은 여백까지 들어가게 줄인다.
TEST(Renderer_ConvolutionBloomPlanFitsTransformLength) {
    const render::ConvolutionBloomPlan large = Plan(IntVec2(5120, 2880), Convolution());
    CHECK(large.imageSize == IntVec2(3840, 2160));
    CHECK(large.frequencySize == IntVec2(4096, 4096));
    CHECK(large.sourceExponent == 0u);
    const render::ConvolutionBloomPlan shortLine =
        Plan(IntVec2(3840, 2160), Convolution(), 100.0f, ShortLine);
    CHECK(shortLine.imageSize == IntVec2(1920, 1080));
    CHECK(shortLine.frequencySize == IntVec2(2048, 2048));
    CHECK(shortLine.sourceExponent == 1u);
    for (int32 width = 3700; width <= 9000; width += 53) {
        const render::ConvolutionBloomPlan plan = Plan(IntVec2(width, 1000), Convolution());
        CHECK(plan.frequencySize.x <= LongLine && plan.frequencySize.y <= LongLine);
        CHECK(plan.imageSize.x <= plan.frequencySize.x);
        CHECK(static_cast<float>(plan.frequencySize.x) >= plan.kernelPixels &&
              static_cast<float>(plan.frequencySize.y) >= plan.kernelPixels);
    }

    graphics::DeviceCaps caps;
    caps.limits.computeSharedMemoryBytes = 16 * 1024;
    CHECK(render::ConvolutionBloomMaxLength(caps) == ShortLine);
    caps.limits.computeSharedMemoryBytes = 32 * 1024;
    CHECK(render::ConvolutionBloomMaxLength(caps) == LongLine);
}

TEST(Renderer_BloomKernelSurveySizes) {
    const render::BloomKernelSurvey magnified =
        render::SurveyBloomKernel(IntVec2(256, 256), 1920.0f);
    CHECK(magnified.diameter == 1.0f && magnified.windowTiles == 2 && magnified.halvings == 0u);
    CHECK(magnified.wrap == IntVec2(256, 256));
    // 비율 6.4는 두 번 줄여 1.6이 된다. 고리는 7 + 5 texel까지다.
    const render::BloomKernelSurvey minified = render::SurveyBloomKernel(IntVec2(256, 256), 40.0f);
    CHECK(Near(minified.diameter, 6.4, 1.0e-5));
    CHECK(minified.windowTiles == 4 && minified.halvings == 2u);
    // 창이 커널보다 크면 여러 바퀴를 더한다.
    CHECK(render::SurveyBloomKernel(IntVec2(4, 4), 100.0f).wrap == IntVec2(8, 8));
    // 한 변이 1이면 더 줄이지 않는다.
    CHECK(render::SurveyBloomKernel(IntVec2(300, 3), 60.0f).halvings == 1u);
}

TEST(Renderer_ConvolutionBloomApplyKeepsEnergy) {
    const float center[3] = {3.0f, 1.0f, 0.0f};
    const float scatter[3] = {1.0f, 1.0f, 0.0f};
    const render::ConvolutionBloomApply apply =
        render::ComputeConvolutionBloomApply(center, scatter, 1.0f);
    CHECK(apply.scene[0] == 0.75f && apply.bloom[0] == 0.25f);
    CHECK(apply.scene[1] == 0.25f && apply.bloom[1] == 0.25f);
    // 에너지가 없는 채널은 장면만 남는다.
    CHECK(apply.scene[2] == 1.0f && apply.bloom[2] == 0.0f);
    const float intensities[] = {0.0f, 0.5f, 2.0f, 100.0f};
    for (const float intensity : intensities) {
        const render::ConvolutionBloomApply scaled =
            render::ComputeConvolutionBloomApply(center, scatter, intensity);
        CHECK(Near(scaled.scene[0] + scaled.bloom[0], 1.0));
        CHECK(Near(scaled.scene[1] + scaled.bloom[1], 0.5));
        CHECK(scaled.scene[0] >= 0.0f && scaled.bloom[0] >= 0.0f);
    }

    render::PostSettings settings = Convolution();
    settings.convolutionBloom.intensity = 2.0f;
    settings.convolutionBloom.scatterDispersion = 3.0f;
    CHECK(render::ConvolutionBloomIntensity(settings) == 3.0f);
}

TEST(Renderer_BuiltinBloomKernelShape) {
    static uint16 storage[render::BuiltinBloomKernelValues];
    const Span<uint16> halves(storage);
    CHECK(!render::MakeBuiltinBloomKernel(Span<uint16>(storage, halves.Size() - 1)));
    REQUIRE(render::MakeBuiltinBloomKernel(halves));
    constexpr int32 Size = render::BuiltinBloomKernelSize;
    constexpr int32 Center = Size / 2;
    const auto value = [&](int32 x, int32 y) noexcept {
        return static_cast<double>(platform::PlatformMath::HalfToFloat(
            halves[(static_cast<usize>(y) * static_cast<usize>(Size) + static_cast<usize>(x)) *
                   4]));
    };
    double scattered = 0.0;
    bool symmetric = true;
    bool falling = true;
    const double peak = value(Center, Center);
    for (int32 y = 1; y < Size; ++y) {
        for (int32 x = 1; x < Size; ++x) {
            if (x == Center && y == Center) {
                continue;
            }

            const double here = value(x, y);
            scattered += here;
            symmetric = symmetric && here == value(Size - x, Size - y);
            falling = falling && here < peak;
        }
    }

    CHECK(symmetric);
    CHECK(falling);
    CHECK(value(0, 0) == 0.0);
    // 번지는 몫은 전체의 35%다.
    CHECK(Near(scattered / (scattered + peak), 0.35, 0.005));
}

TEST(Renderer_BloomKernelKeyComparesEveryInput) {
    render::BloomKernelKey key;
    key.texture.slot = SlotHandle{3, 1};
    key.textureSize = IntVec2(64, 64);
    key.plan = Plan(IntVec2(320, 180), Convolution());
    const render::BloomKernelKey same = key;
    CHECK(same == key);
    render::BloomKernelKey other = key;
    other.texture.slot = SlotHandle{3, 2};
    CHECK(!(other == key));
    other = key;
    other.textureSize.x = 32;
    CHECK(!(other == key));
    other = key;
    other.textureMips = 2;
    CHECK(!(other == key));
    other = key;
    other.plan = Plan(IntVec2(321, 180), Convolution());
    CHECK(!(other == key));
}

TEST(Renderer_ViewValidatesAndCopiesBloomSettings) {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(960, 540);
    desc.bufferSize = IntVec2(960, 540);
    desc.outputSize = IntVec2(960, 540);
    desc.post = Convolution();
    desc.bloomSettings.screenPercentage = 50.0f;
    desc.bloomSettings.cacheKernel = false;
    {
        auto view = render::MakeRenderView(desc);
        REQUIRE(view);
        CHECK(view.Value().bloomSettings.screenPercentage == 50.0f);
        CHECK(!view.Value().bloomSettings.cacheKernel);
        CHECK(view.Value().post.bloomMethod == render::BloomMethod::Convolution);
    }

    render::ViewDesc bad = desc;
    bad.bloomSettings.screenPercentage = 5.0f;
    CHECK(!render::MakeRenderView(bad));
    bad = desc;
    bad.post.convolutionBloom.size = 1.5f;
    CHECK(!render::MakeRenderView(bad));
    bad = desc;
    bad.post.convolutionBloom.bufferScale = -0.1f;
    CHECK(!render::MakeRenderView(bad));
    bad = desc;
    bad.post.convolutionBloom.preFilterMax = platform::PlatformMath::QuietNaN<float>();
    CHECK(!render::MakeRenderView(bad));
    bad = desc;
    bad.post.convolutionBloom.scatterDispersion = -1.0f;
    CHECK(!render::MakeRenderView(bad));
    bad = desc;
    bad.post.bloomMethod = static_cast<render::BloomMethod>(9);
    CHECK(!render::MakeRenderView(bad));
}
