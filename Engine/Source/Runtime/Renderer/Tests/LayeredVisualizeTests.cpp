#include <Renderer/LayeredVisualizeLabels.h>

#include <Core/Text/StringView.h>
#include <Renderer/LayeredVisualizeGpu.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Shared/LayeredSurfaceLayout.h>
#include <Shared/LayeredVisualizeLayout.h>
#include <TestSupport/Test.h>

// 표면 저장 시각화 시험이다(Docs/Design/LayeredSurface 13.6절).

using namespace rocks;

namespace layered_visualize_tests_file {

using render::LayeredVisualization;

constexpr IntVec2 FullSize(1280, 720);
constexpr render::LayeredVisualizeStorage Layered{true, 52, 4};
constexpr render::LayeredVisualizeStorage GBuffer{false, 16, 1};

uint32 LabelCount(LayeredVisualization mode, IntVec2 size,
                  const render::LayeredVisualizeStorage& storage) {
    render::PostCanvasText canvas;
    const uint32 added = render::AddLayeredVisualizationLabels(canvas, mode, size, storage);
    return canvas.Lines().Size() == added && !canvas.Dropped() ? added : 1000u;
}

const render::PostCanvasLine* FindLine(const render::PostCanvasText& canvas, StringView text) {
    for (const render::PostCanvasLine& line : canvas.Lines()) {
        const Span<const uint8> chars = canvas.Chars().Slice(line.first, line.count);
        if (StringView(reinterpret_cast<const char*>(chars.Data()), chars.Size()) == text) {
            return &line;
        }
    }

    return nullptr;
}

// 제목과 저장 방식 두 줄 뒤에 색 표본의 뜻이나 표의 줄 이름, 칸 이름이 온다.
TEST(LayeredVisualize_Labels) {
    CHECK(LabelCount(LayeredVisualization::None, FullSize, Layered) == 0);
    CHECK(LabelCount(LayeredVisualization::ClosureCount, FullSize, Layered) ==
          2 + render::LayeredMaxClosures);
    CHECK(LabelCount(LayeredVisualization::ClosureCount, FullSize, GBuffer) == 3);
    CHECK(LabelCount(LayeredVisualization::ByteCount, FullSize, Layered) == 7);
    CHECK(LabelCount(LayeredVisualization::StorageKind, FullSize, Layered) == 16);
    CHECK(LabelCount(LayeredVisualization::StorageKind, FullSize, GBuffer) == 3);
    CHECK(LabelCount(LayeredVisualization::Closures, FullSize, Layered) == 10);
    constexpr uint32 Rows = render::LayeredVisualizePixelRows + render::LayeredVisualizeClosureRows;
    CHECK(LabelCount(LayeredVisualization::Properties, FullSize, Layered) == 2 + Rows);
    // 열이 넘쳐 묶음이 둘이어도 글자 용량 안이다.
    CHECK(LabelCount(LayeredVisualization::Properties, FullSize, {true, 256, 8}) ==
          2 + Rows + render::LayeredVisualizeClosureRows);

    render::PostCanvasText canvas;
    (void)render::AddLayeredVisualizationLabels(canvas, LayeredVisualization::StorageKind, FullSize,
                                                Layered);
    CHECK(FindLine(canvas, "Layered storage: 52 bytes per pixel, up to 4 closures") != nullptr);
    // 표본의 첫 배치는 Simple이고 줄마다 배치 하나다.
    const render::PostCanvasLine* complex = FindLine(canvas, "Complex");
    CHECK(complex != nullptr &&
          complex->y ==
              static_cast<int32>(render::LayeredVisualizeTableY +
                                 (render::LayeredKindComplex - render::LayeredKindSimple) *
                                     render::LayeredVisualizeRowStep));
    CHECK(FindLine(canvas, "Rough refraction") != nullptr);
    CHECK(FindLine(canvas, "GBuffer") == nullptr);

    // 구운 조명이 있는 view는 AO 줄의 이름이 바뀐다.
    render::LayeredVisualizeStorage baked = Layered;
    baked.irradianceExposure = 1.0f;
    canvas.Clear();
    (void)render::AddLayeredVisualizationLabels(canvas, LayeredVisualization::Properties, FullSize,
                                                baked);
    CHECK(FindLine(canvas, "Indirect irradiance") != nullptr);
    CHECK(FindLine(canvas, "Ambient occlusion") == nullptr);
}

// 화면 폭이 열의 수를 정하고, 넘치는 closure는 다음 묶음으로 간다.
TEST(LayeredVisualize_Table) {
    const auto matches = [](IntVec2 size, uint32 closures, uint32 columns, uint32 blocks) {
        const render::LayeredVisualizeTable table =
            render::MakeLayeredVisualizeTable(size, closures);
        return table.columns == columns && table.blocks == blocks;
    };
    CHECK(matches(FullSize, 1, 1, 1));
    CHECK(matches(FullSize, 4, 4, 1));
    CHECK(matches(FullSize, 8, 6, 2));
    CHECK(matches(IntVec2(1920, 1080), 8, 8, 1));
    // 좁으면 열 하나와 묶음 둘까지다. 범위 밖 수는 잘라 쓴다.
    CHECK(matches(IntVec2(100, 100), 8, 1, 2));
    CHECK(matches(IntVec2(0, 0), 0, 1, 1));
    CHECK(matches(IntVec2(8000, 100), 99, render::LayeredMaxClosures, 1));

    // 다 찬 표가 720줄 화면에 든다.
    CHECK(render::LayeredVisualizeBlockY + 2 * render::LayeredVisualizeBlockHeight <= 720);
}

// Polyte 시각화 뒤, 다른 가시화 앞이다.
TEST(LayeredVisualize_StageOrder) {
    using Stage = render::PostChainStage;
    CHECK(render::PostChainLastStage({.visualizePolyte = true, .visualizeLayers = true}) ==
          Stage::VisualizeLayers);
    CHECK(render::PostChainLastStage({.visualizeLayers = true, .visualizeSuperResolution = true}) ==
          Stage::VisualizeSuperResolution);
    CHECK(render::PostChainLastStage({.visualizeLayers = true, .upscale = true}) == Stage::Upscale);
}

render::ViewDesc SampleView() {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(64, 32);
    desc.bufferSize = desc.renderSize;
    desc.outputSize = IntVec2(128, 64);
    desc.layeredVisualization = LayeredVisualization::Properties;
    desc.layeredVisualizationPixel = IntVec2(101, 41);
    return desc;
}

// view는 종류와 자리를 그대로 옮기고, 모르는 종류면 만들지 않는다.
TEST(LayeredVisualize_ViewCopiesMode) {
    render::ViewDesc desc = SampleView();
    auto view = render::MakeRenderView(desc);
    REQUIRE(view.IsOk());
    CHECK(view.Value().layeredVisualization == desc.layeredVisualization);
    CHECK(view.Value().layeredVisualizationPixel == desc.layeredVisualizationPixel);
    desc.layeredVisualization =
        static_cast<LayeredVisualization>(render::LastLayeredVisualization + 1);
    CHECK(render::ValidateViewDesc(desc) != nullptr);
}

// 저장 방식과 크기, 출력 픽셀이 가리키는 render 픽셀이다.
TEST(LayeredVisualize_InputsFromTheView) {
    auto view = render::MakeRenderView(SampleView());
    REQUIRE(view.IsOk());
    render::RendererSceneOutput output;
    output.gbufferA = render::GraphTexture{1};
    output.gbufferB = render::GraphTexture{2};
    output.gbufferC = render::GraphTexture{3};
    render::LayeredVisualizeInputs inputs =
        render::MakeLayeredVisualizeInputs(view.Value(), output, 0.0f);
    CHECK(inputs.mode == LayeredVisualization::Properties);
    CHECK(!inputs.storage.layered && inputs.storage.bytesPerPixel == 12);
    CHECK(inputs.probe == IntVec2(50, 20));
    CHECK(inputs.viewRectSize == IntVec2(64, 32));
    output.gbufferD = render::GraphTexture{4};
    CHECK(render::MakeLayeredVisualizeInputs(view.Value(), output, 0.0f).storage.bytesPerPixel ==
          16);

    // 단어 열에 산란 데이터 둘과 최상층 데이터 하나를 더한다.
    output.layeredSurface = render::GraphTexture{5};
    output.layeredWords = 10;
    output.layeredClosureCount = 3;
    view.Value().layeredVisualizationPixel = IntVec2(128, 3);
    inputs = render::MakeLayeredVisualizeInputs(view.Value(), output, 0.0f);
    CHECK(inputs.storage.layered && inputs.storage.bytesPerPixel == 52);
    CHECK(inputs.storage.closures == 3);
    // 출력 밖이면 자리가 없다.
    CHECK(inputs.probe == IntVec2(-1, -1));
}

// 구운 조명이 있는 view는 노출 배율을 옮기고, 구운 그림자 단어를 센다.
TEST(LayeredVisualize_InputsFromABakedView) {
    auto view = render::MakeRenderView(SampleView());
    REQUIRE(view.IsOk());
    render::RendererSceneOutput output;
    output.gbufferD = render::GraphTexture{4};
    output.gbufferStaticShadow = true;
    render::LayeredVisualizeInputs inputs =
        render::MakeLayeredVisualizeInputs(view.Value(), output, 0.5f);
    CHECK(inputs.storage.irradianceExposure == 0.5f && inputs.storage.staticShadow);
    CHECK(inputs.storage.bytesPerPixel == 20);

    output.layeredSurface = render::GraphTexture{5};
    output.layeredWords = 10;
    inputs = render::MakeLayeredVisualizeInputs(view.Value(), output, 0.5f);
    CHECK(inputs.storage.layered && inputs.storage.bytesPerPixel == 56);
}

} // namespace layered_visualize_tests_file
