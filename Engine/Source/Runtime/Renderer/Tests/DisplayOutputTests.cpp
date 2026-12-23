#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/AcesTransform.h>
#include <Renderer/DisplayOutput.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// view 표시 출력 규칙의 시험이다(Docs/Design/Renderer 51.8.15절 PP5d1). 화면 값은 Sandbox
// PostColor·DisplayOutput self-test가 본다.
using namespace rocks;

namespace display_output_tests_file {

using render::DisplayEncoding;
using render::ViewDisplayOutput;

// HDR와 선형 출력만 float 대상과 float 중간을 쓴다.
TEST(Renderer_DisplayOutputFormats) {
    for (const DisplayEncoding encoding :
         {DisplayEncoding::Srgb, DisplayEncoding::Rec709, DisplayEncoding::Gamma}) {
        ViewDisplayOutput output;
        output.encoding = encoding;
        CHECK(!render::IsFloatDisplayOutput(output));
        CHECK(render::DisplayOutputFormat(output) == render::RendererDisplayFormat);
        CHECK(render::IntermediateOutputFormat(output) == render::PostLdrFormat);
    }

    for (const DisplayEncoding encoding : {DisplayEncoding::Hdr, DisplayEncoding::LinearNoToneCurve,
                                           DisplayEncoding::LinearWithToneCurve}) {
        ViewDisplayOutput output;
        output.encoding = encoding;
        CHECK(render::IsFloatDisplayOutput(output));
        CHECK(render::DisplayOutputFormat(output) == render::FloatDisplayFormat);
        CHECK(render::IntermediateOutputFormat(output) == render::FloatDisplayFormat);
    }
}

TEST(Renderer_DisplayOutputValidation) {
    CHECK(render::ValidateDisplayOutput(ViewDisplayOutput{}) == nullptr);
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const auto rejects = [](auto change) noexcept {
        ViewDisplayOutput output;
        change(output);
        return render::ValidateDisplayOutput(output) != nullptr;
    };
    CHECK(rejects([](ViewDisplayOutput& o) { o.encoding = static_cast<DisplayEncoding>(6); }));
    CHECK(rejects([](ViewDisplayOutput& o) { o.gamut = static_cast<render::ColorGamut>(9); }));
    CHECK(rejects([](ViewDisplayOutput& o) { o.displayGamma = 0.0f; }));
    CHECK(rejects([nan](ViewDisplayOutput& o) { o.displayGamma = nan; }));
    CHECK(rejects([](ViewDisplayOutput& o) { o.encodingGamma = 6.0f; }));
    CHECK(rejects([](ViewDisplayOutput& o) { o.minNits = 0.0f; }));
    CHECK(rejects([](ViewDisplayOutput& o) { o.middleNits = o.minNits; }));
    CHECK(rejects([nan](ViewDisplayOutput& o) { o.middleNits = nan; }));
    CHECK(rejects([](ViewDisplayOutput& o) { o.peakNits = 99.0f; }));
    CHECK(rejects([](ViewDisplayOutput& o) { o.peakNits = 10001.0f; }));
    CHECK(rejects([](ViewDisplayOutput& o) { o.paperWhiteNits = 0.0f; }));
    CHECK(rejects([nan](ViewDisplayOutput& o) { o.paperWhiteNits = nan; }));
    CHECK(rejects([nan](ViewDisplayOutput& o) { o.limiting.red[0] = static_cast<double>(nan); }));
    CHECK(rejects([](ViewDisplayOutput& o) { o.limiting.white[1] = 0.0; }));
    CHECK(rejects([](ViewDisplayOutput& o) {
        o.limiting.green[0] = o.limiting.red[0];
        o.limiting.green[1] = o.limiting.red[1];
    }));
}

// view는 출력을 그대로 옮기고, 범위 밖이면 만들지 않는다.
TEST(Renderer_ViewCopiesDisplayOutput) {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(64, 64);
    desc.bufferSize = desc.renderSize;
    desc.outputSize = desc.renderSize;
    desc.displayOutput.encoding = DisplayEncoding::Hdr;
    desc.displayOutput.peakNits = 700.0f;
    auto view = render::MakeRenderView(desc);
    CHECK(view.IsOk());
    if (view) {
        CHECK(view.Value().displayOutput == desc.displayOutput);
    }

    desc.displayOutput.peakNits = 10.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    CHECK(!render::MakeRenderView(desc));
}

// 되돌릴 수 있는 상한은 화면의 최대 휘도보다 크고, 곡선은 그 값에 닿는다.
TEST(Renderer_AcesToneCurveLimit) {
    for (const double peak : {100.0, 1000.0, 4000.0}) {
        const render::AcesToneCurve curve = render::MakeAcesToneCurve(peak);
        const double limit = render::AcesToneCurveLimit(curve);
        CHECK(limit > peak / render::AcesReferenceNits);
        CHECK(limit < peak / render::AcesReferenceNits * 1.05);
        CHECK(render::EvaluateAcesToneCurve(curve, 1.0e9) > limit);
    }
}

} // namespace display_output_tests_file
