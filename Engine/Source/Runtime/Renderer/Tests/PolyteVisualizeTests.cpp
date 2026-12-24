#include <Renderer/RenderView.h>
#include <Renderer/PolyteVisualizeGpu.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostChainGpu.h>
#include <TestSupport/Test.h>

// Polyte 시각화 시험이다(Docs/Design/Polyte 6.5절).

using namespace rocks;

namespace polyte_visualize_tests_file {

// 종류마다 이름이 있고 Raster Mode는 색의 뜻도 쓴다.
TEST(PolyteVisualize_Labels) {
    using render::PolyteVisualization;
    const auto count = [](PolyteVisualization mode) noexcept {
        render::PostCanvasText canvas;
        const uint32 added = render::AddPolyteVisualizationLabels(canvas, mode);
        return canvas.Lines().Size() == added && !canvas.Dropped() ? added : 100u;
    };
    CHECK(count(PolyteVisualization::None) == 0);
    CHECK(count(PolyteVisualization::Triangles) == 1);
    CHECK(count(PolyteVisualization::Clusters) == 1);
    CHECK(count(PolyteVisualization::RasterMode) == 3);
}

// AA 뒤, 다른 가시화 앞이다.
TEST(PolyteVisualize_StageOrder) {
    using Stage = render::PostChainStage;
    CHECK(render::PostChainLastStage({.smaa = true, .visualizePolyte = true}) ==
          Stage::VisualizePolyte);
    CHECK(render::PostChainLastStage({.visualizePolyte = true, .visualizeSuperResolution = true}) ==
          Stage::VisualizeSuperResolution);
    CHECK(render::PostChainLastStage({.visualizePolyte = true, .upscale = true}) == Stage::Upscale);
}

// view는 종류를 그대로 옮기고, 모르는 종류면 만들지 않는다.
TEST(PolyteVisualize_ViewCopiesMode) {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(64, 64);
    desc.bufferSize = desc.renderSize;
    desc.outputSize = desc.renderSize;
    desc.polyteVisualization = render::PolyteVisualization::RasterMode;
    auto view = render::MakeRenderView(desc);
    CHECK(view.IsOk());
    if (view) {
        CHECK(view.Value().polyteVisualization == desc.polyteVisualization);
    }

    desc.polyteVisualization =
        static_cast<render::PolyteVisualization>(render::LastPolyteVisualization + 1);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
}

} // namespace polyte_visualize_tests_file
