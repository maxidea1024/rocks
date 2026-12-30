#include <Core/Math/MathUtility.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostExposure.h>
#include <Renderer/PostVisualizeHdr.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// PP1e3 HDR 가시화 시험이다(Docs/Design/Renderer 51.4.5절).
using namespace rocks;

namespace post_visualize_hdr_tests_file {

namespace {

// 641 × 401 출력 — 가운데 (320.5, 200.5)라 계 설명 위치가 내림(310, 60·160)이다.
constexpr IntVec2 HdrOutput(641, 401);
constexpr double HdrViewNearPlane = 10.0;
// 눈금이 반 올림 경계에 걸리지 않는 histogram 범위(−8 … 16 → −8, −2, 4, 10, 16)다.
constexpr float HdrHistogramMin = -8.0f;
constexpr float HdrHistogramMax = 16.0f;
// 직전 평균 장면 휘도 = 2 × LuminanceMax → EV100 1 + log2(1 ÷ 0.18) ≈ 3.47이다.
constexpr float HdrAverageScale = 2.0f;
constexpr float HdrPreExposure = 2.5f;
// 줄 수: 제목, 방식·백분율·EV100·속도·평균·보정 셋(둘씩), 휘도 계, 눈금 다섯, 보정 합·histogram
// 범위·preExposure(둘씩) — illuminance 설명은 한 줄 또는 두 줄.
constexpr uint32 HdrLinesWithoutIlluminance = 1 + 2 * 7 + 1 + 5 + 2 * 3;

bool HdrLineIs(const render::PostCanvasText& canvas, usize index, StringView text) noexcept {
    const Span<const render::PostCanvasLine> lines = canvas.Lines();
    if (index >= lines.Size() || lines[index].count != text.ByteCount()) {
        return false;
    }

    const Span<const uint8> chars = canvas.Chars();
    for (usize offset = 0; offset < text.ByteCount(); ++offset) {
        if (chars[lines[index].first + offset] != static_cast<uint8>(text.Data()[offset])) {
            return false;
        }
    }

    return true;
}

// text 줄을 찾는다(없으면 줄 수).
usize HdrFindLine(const render::PostCanvasText& canvas, StringView text) noexcept {
    for (usize index = 0; index < canvas.Lines().Size(); ++index) {
        if (HdrLineIs(canvas, index, text)) {
            return index;
        }
    }

    return canvas.Lines().Size();
}

} // namespace

TEST(Renderer_VisualizeHdrLabels) {
    render::PostSettings settings;
    settings.histogramLogMin = HdrHistogramMin;
    settings.histogramLogMax = HdrHistogramMax;
    const render::EyeAdaptationParameters eye = render::ComputeEyeAdaptationParameters(settings);
    render::VisualizeHdrLabelInputs inputs;
    inputs.settings = &settings;
    inputs.eye = &eye;
    inputs.lastAverageSceneLuminance = HdrAverageScale * static_cast<float>(eye.luminanceMax);
    inputs.preExposure = HdrPreExposure;
    inputs.illuminanceMeter = true;
    render::PostCanvasText canvas;
    REQUIRE(render::AddVisualizeHdrLabels(canvas, HdrOutput, inputs) ==
            HdrLinesWithoutIlluminance + 2);
    const Span<const render::PostCanvasLine> lines = canvas.Lines();
    CHECK(HdrLineIs(canvas, 0, StringView("HDR Histogram (EV100, max of RGB)")));
    CHECK(lines[0].x == 30 && lines[0].y == 28 + 14);
    CHECK(HdrLineIs(canvas, 1, StringView("Auto Exposure Method:")));
    CHECK(HdrLineIs(canvas, 2, StringView("Histogram")));
    CHECK(lines[1].y == 28 + 14 + 160 + 14 && lines[2].x == 30 + 250 && lines[2].y == lines[1].y);
    CHECK(HdrLineIs(canvas, 4, StringView("10% .. 90%")));
    CHECK(HdrLineIs(canvas, 6, StringView("-10.0 .. 20.0")));
    CHECK(lines[6].color.r == 0.3f && lines[6].color.b == 1.0f);
    CHECK(HdrLineIs(canvas, 8, StringView("3 / 1")));
    CHECK(HdrLineIs(canvas, 10, StringView("3.47")));
    CHECK(HdrLineIs(canvas, 12, StringView("1")));
    CHECK(HdrLineIs(canvas, 14, StringView("0")));

    const usize illuminance = HdrFindLine(
        canvas, StringView("Illuminance meter - over the hemisphere of the surface patch"));
    REQUIRE(illuminance < lines.Size());
    CHECK(lines[illuminance].x == 310 && lines[illuminance].y == 60);
    CHECK(lines[illuminance + 1].y == 75);
    const usize meter = HdrFindLine(canvas, StringView("Luminance meter"));
    REQUIRE(meter < lines.Size());
    CHECK(lines[meter].x == 310 && lines[meter].y == 160);

    const char* const ticks[] = {"-8", "-2", "4", "10", "16"};
    for (usize index = 0; index < 5; ++index) {
        const usize line = meter + 1 + index;
        REQUIRE(line < lines.Size());
        CHECK(HdrLineIs(canvas, line, StringView(ticks[index])));
        // x = 72 + int(i × (641 − 148) ÷ 4) − 5, y = 401 − 68 + 14.
        CHECK(lines[line].x ==
              72 + static_cast<int32>(static_cast<float>(index) * 493.0f / 4.0f) - 5);
        CHECK(lines[line].y == 401 - 68 + 14);
        CHECK(lines[line].color.r == 1.0f && lines[line].color.g == 0.3f);
    }

    CHECK(HdrFindLine(canvas, StringView("Exposure Compensation (All): ")) < lines.Size());
    CHECK(HdrFindLine(canvas, StringView("-8.0 .. 16.0")) < lines.Size());
    CHECK(HdrFindLine(canvas, StringView("2.5")) < lines.Size());

    settings.exposureMethod = render::AutoExposureMethod::Basic;
    const render::EyeAdaptationParameters basic = render::ComputeEyeAdaptationParameters(settings);
    inputs.eye = &basic;
    inputs.illuminanceMeter = false;
    inputs.lastAverageSceneLuminance = 0.0f;
    canvas.Clear();
    REQUIRE(render::AddVisualizeHdrLabels(canvas, HdrOutput, inputs) ==
            HdrLinesWithoutIlluminance + 1);
    CHECK(HdrLineIs(canvas, 2, StringView("Basic")));
    CHECK(HdrLineIs(canvas, 10, StringView("0")));
    CHECK(
        HdrFindLine(canvas, StringView("Illuminance meter - not available with Forward Shading")) <
        canvas.Lines().Size());

    // 확장 끔(PP1f1 리뷰 S1-1 — UE LuminanceToEV100·Log2ToEV100): 밝기 0.05–4 cd/m²는
    // log2(휘도 ÷ 1), histogram −8–4는 log2 휘도 − log2 1 그대로다. 렌즈 0.65라도 끄면
    // LuminanceMax는 1이다.
    render::PostSettings luminance;
    luminance.exposureMinEv100 = 0.05f;
    luminance.exposureMaxEv100 = 4.0f;
    luminance.histogramLogMin = -8.0f;
    luminance.histogramLogMax = 4.0f;
    render::EyeAdaptationOptions narrow;
    narrow.extendLuminanceRange = false;
    narrow.lensAttenuation = 0.65;
    const render::EyeAdaptationParameters narrowEye =
        render::ComputeEyeAdaptationParameters(luminance, narrow);
    inputs.settings = &luminance;
    inputs.eye = &narrowEye;
    inputs.extendLuminanceRange = false;
    canvas.Clear();
    REQUIRE(render::AddVisualizeHdrLabels(canvas, HdrOutput, inputs) ==
            HdrLinesWithoutIlluminance + 1);
    CHECK(HdrLineIs(canvas, 6, StringView("-4.3 .. 2.0")));
    CHECK(HdrFindLine(canvas, StringView("-8.0 .. 4.0")) < canvas.Lines().Size());
    const usize narrowMeter = HdrFindLine(canvas, StringView("Luminance meter"));
    REQUIRE(narrowMeter + 5 < canvas.Lines().Size());
    CHECK(HdrLineIs(canvas, narrowMeter + 1, StringView("-8")));
    CHECK(HdrLineIs(canvas, narrowMeter + 5, StringView("4")));

    // 확장이면 렌즈 0.65의 눈금은 설정 값 그대로다(LuminanceMax 1.2와 무관).
    render::EyeAdaptationOptions lens;
    lens.lensAttenuation = 0.65;
    const render::EyeAdaptationParameters lensEye =
        render::ComputeEyeAdaptationParameters(settings, lens);
    inputs.settings = &settings;
    inputs.eye = &lensEye;
    inputs.extendLuminanceRange = true;
    canvas.Clear();
    REQUIRE(render::AddVisualizeHdrLabels(canvas, HdrOutput, inputs) ==
            HdrLinesWithoutIlluminance + 1);
    CHECK(HdrLineIs(canvas, 6, StringView("-10.0 .. 20.0")));
    CHECK(HdrFindLine(canvas, StringView("-8.0 .. 16.0")) < canvas.Lines().Size());

    inputs.settings = nullptr;
    canvas.Clear();
    CHECK(render::AddVisualizeHdrLabels(canvas, HdrOutput, inputs) == 0);
}

TEST(Renderer_VisualizeHdrViewAndStages) {
    render::ViewDesc desc;
    CHECK(!desc.visualizeHdr);
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = HdrViewNearPlane;
    desc.renderSize = IntVec2(HdrOutput.x, HdrOutput.y);
    desc.bufferSize = desc.renderSize;
    desc.visualizeHdr = true;
    auto view = render::MakeRenderView(desc);
    REQUIRE(view);
    CHECK(view.Value().visualizeHdr);
    // UE bVisualizeHDR = VisualizeHDR && !Wireframe.
    desc.viewMode = render::RenderViewMode::Wireframe;
    auto wireframe = render::MakeRenderView(desc);
    REQUIRE(wireframe);
    CHECK(!wireframe.Value().visualizeHdr);

    using Stage = render::PostChainStage;
    render::PostChainStages stages;
    stages.fxaa = true;
    CHECK(render::PostChainLastStage(stages) == Stage::Fxaa);
    stages.visualizeHdr = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeHdr);
    stages.fxaa = false;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeHdr);
    stages.visualizeLocalExposure = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeLocalExposure);
    stages.upscale = true;
    CHECK(render::PostChainLastStage(stages) == Stage::Upscale);
}

// PP1e4 illuminance 계 stamp 자리(UE DebugProbes.usf — 가운데 위 100 px, 반변 10, 경계 제외).
TEST(Renderer_VisualizeHdrIlluminanceMeterStamp) {
    // 짝수 크기·원점: 가운데 (320, 100) → x 311–329, y 91–109.
    const render::IlluminanceMeterStamp even =
        render::ComputeIlluminanceMeterStamp(IntVec2(0, 0), IntVec2(640, 400));
    CHECK(even.centerX == 320.0f);
    CHECK(even.centerY == 100.0f);
    CHECK(even.halfSize == render::IlluminanceMeterHalfSize);
    CHECK(render::IlluminanceMeterStampCovers(even, 311, 91));
    CHECK(render::IlluminanceMeterStampCovers(even, 329, 109));
    CHECK(!render::IlluminanceMeterStampCovers(even, 310, 100));
    CHECK(!render::IlluminanceMeterStampCovers(even, 330, 100));
    CHECK(!render::IlluminanceMeterStampCovers(even, 320, 90));
    CHECK(!render::IlluminanceMeterStampCovers(even, 320, 110));
    // 홀수 크기·view min (4, 2): 가운데 (4 + 320.5, 2 + 200.5 − 100) → x 315–334, y 93–112.
    const render::IlluminanceMeterStamp odd =
        render::ComputeIlluminanceMeterStamp(IntVec2(4, 2), HdrOutput);
    CHECK(odd.centerX == 324.5f);
    CHECK(odd.centerY == 102.5f);
    CHECK(render::IlluminanceMeterStampCovers(odd, 315, 93));
    CHECK(render::IlluminanceMeterStampCovers(odd, 334, 112));
    CHECK(!render::IlluminanceMeterStampCovers(odd, 314, 100));
    CHECK(!render::IlluminanceMeterStampCovers(odd, 335, 100));
    CHECK(!render::IlluminanceMeterStampCovers(odd, 320, 92));
    CHECK(!render::IlluminanceMeterStampCovers(odd, 320, 113));
    CHECK(render::IlluminanceMeterStampDeviceZ == 0.999999f);
    // 해상도 비(개정 546 — 시간 upsampling render 320 × 200 → 출력 640 × 400, f 0.5): 가운데
    // (160, 100 − 50), 반변 5 → x 156..164, y 46..54.
    const float fraction =
        render::IlluminanceMeterResolutionFraction(true, IntVec2(320, 200), IntVec2(640, 400));
    CHECK(fraction == 0.5f);
    CHECK(render::IlluminanceMeterResolutionFraction(false, IntVec2(320, 200), IntVec2(640, 400)) ==
          1.0f);
    CHECK(render::IlluminanceMeterResolutionFraction(true, IntVec2(320, 200), IntVec2(0, 0)) ==
          1.0f);
    const render::IlluminanceMeterStamp scaled =
        render::ComputeIlluminanceMeterStamp(IntVec2(0, 0), IntVec2(320, 200), fraction);
    CHECK(scaled.centerX == 160.0f);
    CHECK(scaled.centerY == 50.0f);
    CHECK(scaled.halfSize == 5.0f);
    CHECK(render::IlluminanceMeterStampCovers(scaled, 156, 46));
    CHECK(render::IlluminanceMeterStampCovers(scaled, 164, 54));
    CHECK(!render::IlluminanceMeterStampCovers(scaled, 155, 50));
    CHECK(!render::IlluminanceMeterStampCovers(scaled, 165, 50));
    CHECK(!render::IlluminanceMeterStampCovers(scaled, 160, 45));
    CHECK(!render::IlluminanceMeterStampCovers(scaled, 160, 55));

    // UE ViewRequiresAndSupportsIlluminanceMeter: HDR 가시화 ∧ Deferred ∧ ¬capture.
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = HdrViewNearPlane;
    desc.renderSize = IntVec2(HdrOutput.x, HdrOutput.y);
    desc.bufferSize = desc.renderSize;
    desc.visualizeHdr = true;
    desc.renderPath = render::RenderPath::Deferred;
    auto deferred = render::MakeRenderView(desc);
    REQUIRE(deferred);
    CHECK(render::ViewUsesIlluminanceMeter(deferred.Value(), false));
    CHECK(!render::ViewUsesIlluminanceMeter(deferred.Value(), true));
    desc.renderPath = render::RenderPath::ForwardPlus;
    auto forward = render::MakeRenderView(desc);
    REQUIRE(forward);
    CHECK(!render::ViewUsesIlluminanceMeter(forward.Value(), false));
    desc.renderPath = render::RenderPath::Deferred;
    desc.visualizeHdr = false;
    auto plain = render::MakeRenderView(desc);
    REQUIRE(plain);
    CHECK(!render::ViewUsesIlluminanceMeter(plain.Value(), false));
}

} // namespace post_visualize_hdr_tests_file
