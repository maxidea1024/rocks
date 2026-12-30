#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostVisualizeColorGrading.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// 색 보정 가시화 시험이다(Docs/Design/Renderer 51.8.7절 PP5b).
using namespace rocks;

namespace post_visualize_color_grading_tests_file {

namespace {

render::ViewDesc VisualizedView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(960, 480);
    desc.bufferSize = desc.renderSize;
    desc.visualizeColorGrading = true;
    return desc;
}

StringView TextOf(const render::PostCanvasText& canvas, usize index) noexcept {
    const render::PostCanvasLine& line = canvas.Lines()[index];
    return StringView(reinterpret_cast<const char*>(canvas.Chars().Data()) + line.first,
                      line.count);
}

} // namespace

TEST(Renderer_ColorScopesEnableRules) {
    render::ViewDesc desc = VisualizedView();
    CHECK(render::ColorGradingVisualized(render::MakeRenderView(desc).Value()));
    // 후처리를 하지 않는 보기 모드에는 그림도 없다.
    desc.viewMode = render::RenderViewMode::Unlit;
    CHECK(!render::ColorGradingVisualized(render::MakeRenderView(desc).Value()));
    desc = VisualizedView();
    desc.visualizeColorGrading = false;
    CHECK(!render::ColorGradingVisualized(render::MakeRenderView(desc).Value()));
    CHECK(!render::ViewDesc{}.visualizeColorGrading);
}

// UE 배치다: parade는 짧은 변의 1/2, 나머지 둘은 1/3이고 정수로 나눈다.
TEST(Renderer_ColorScopesLayout) {
    const render::ColorScopeLayout wide = render::MakeColorScopeLayout(IntVec2(1920, 1080));
    CHECK(wide.paradeSize == IntVec2(540, 303));
    CHECK(wide.paradeMin == IntVec2(1380, 777));
    CHECK(wide.paradeColumnPixels == 1 && wide.paradeColumns == 1920);
    CHECK(wide.vectorSize == 360 && wide.vectorMin == IntVec2(0, 720));
    CHECK(wide.histogramSize == IntVec2(360, 180) && wide.histogramMin == IntVec2(1560, 0));
    CHECK(wide.BufferWords() == uint64{1920} * 3 * 1024 + 1024 * 1024 + 3 * 1024 + 3);

    const render::ColorScopeLayout tall = render::MakeColorScopeLayout(IntVec2(720, 1280));
    CHECK(tall.paradeSize == IntVec2(360, 640) && tall.paradeMin == IntVec2(360, 640));
    CHECK(tall.vectorSize == 240 && tall.histogramSize == IntVec2(240, 120));

    // 네 배로 그린 parade보다 넓은 화면은 픽셀 열을 묶는다. 남는 열은 세지 않는다.
    const render::ColorScopeLayout strip = render::MakeColorScopeLayout(IntVec2(1001, 200));
    CHECK(strip.paradeSize == IntVec2(100, 19));
    CHECK(strip.paradeColumnPixels == 3 && strip.paradeColumns == 333);

    // 그림을 넣을 수 없게 작은 화면이다.
    const render::ColorScopeLayout tiny = render::MakeColorScopeLayout(IntVec2(1, 1));
    CHECK(tiny.paradeSize == IntVec2(0, 0) && tiny.vectorSize == 0 &&
          tiny.histogramSize == IntVec2(0, 0));
    CHECK(tiny.paradeColumns == 1 && tiny.paradeColumnPixels == 1);
}

TEST(Renderer_ColorScopesLabels) {
    render::PostCanvasText canvas;
    const render::ColorScopeLayout layout = render::MakeColorScopeLayout(IntVec2(1920, 1080));
    REQUIRE(render::AddColorScopeLabels(canvas, layout) == 13);
    CHECK(TextOf(canvas, 0) == StringView("-0.10"));
    CHECK(TextOf(canvas, 1) == StringView(" 0.00"));
    CHECK(TextOf(canvas, 6) == StringView(" 0.50"));
    CHECK(TextOf(canvas, 12) == StringView(" 1.10"));
    const Span<const render::PostCanvasLine> lines = canvas.Lines();
    for (const render::PostCanvasLine& line : lines) {
        CHECK(line.x == 1380 - render::ColorScopeLabelWidth);
    }

    // 아래 끝은 선 위, 위 끝은 선 아래, 나머지는 선 가운데다.
    CHECK(lines[0].y == 777 + 303 - 8);
    CHECK(lines[6].y == 777 + 151 - 4);
    CHECK(lines[12].y == 777);

    render::PostCanvasText empty;
    CHECK(render::AddColorScopeLabels(empty, render::MakeColorScopeLayout(IntVec2(1, 1))) == 0);
    CHECK(empty.Lines().Size() == 0);
}

TEST(Renderer_ColorScopesStageOrder) {
    using Stage = render::PostChainStage;
    render::PostChainStages stages;
    stages.fxaa = true;
    stages.visualizeDepthOfField = true;
    stages.visualizeColorGrading = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeColorGrading);
    stages.visualizeHdr = true;
    CHECK(render::PostChainLastStage(stages) == Stage::VisualizeHdr);
}

} // namespace post_visualize_color_grading_tests_file
