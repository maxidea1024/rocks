#include <RenderData/PostSuperResolutionSettings.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostVisualizeSuperResolution.h>
#include <TestSupport/Test.h>

// temporal super resolution 가시화 시험이다(Docs/Design/Renderer 54.9절 TS5d).
using namespace rocks;

namespace post_visualize_super_resolution_tests_file {

namespace {

using View = render::SuperResolutionVisualization;

// 출력 400 × 240 — 칸 100 × 60이다.
constexpr IntVec2 LabelOutput(400, 240);

bool LabelIs(const render::PostCanvasText& canvas, usize index, StringView text) noexcept {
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

uint32 UsedTiles(const int32 (&tiles)[render::SuperResolutionOverviewTileCount]) noexcept {
    uint32 used = 0;
    for (const int32 tile : tiles) {
        used += tile != render::SuperResolutionEmptyTile ? 1u : 0u;
    }

    return used;
}

} // namespace

// 기본(−1)은 show flag를 켠 view만, 다른 값은 모든 view가 가시화한다.
TEST(Renderer_SuperResolutionVisualizationSelection) {
    render::PostSuperResolutionSettings settings;
    CHECK(settings.visualizationMode == -1);
    CHECK(!render::SuperResolutionVisualized(settings, false));
    CHECK(render::SuperResolutionVisualized(settings, true));
    CHECK(render::ResolveSuperResolutionVisualization(settings) == View::Overview);
    settings.visualizationMode = -2;
    CHECK(render::SuperResolutionVisualized(settings, false));
    CHECK(render::ResolveSuperResolutionVisualization(settings) == View::Overview);
    settings.visualizationMode = -3;
    CHECK(render::ResolveSuperResolutionVisualization(settings) == View::FieldOverview);
    settings.visualizationMode = 7;
    CHECK(render::SuperResolutionVisualized(settings, false));
    CHECK(render::ResolveSuperResolutionVisualization(settings) == View::Flickering);
    settings.visualizationMode = 99;
    CHECK(render::ResolveSuperResolutionVisualization(settings) == View::ThinGeometry);
    settings.visualizationMode = -9;
    CHECK(render::ResolveSuperResolutionVisualization(settings) == View::FieldOverview);
    CHECK(render::IsSuperResolutionOverview(View::Overview));
    CHECK(render::IsSuperResolutionOverview(View::FieldOverview));
    CHECK(!render::IsSuperResolutionOverview(View::SampleCount));
}

TEST(Renderer_SuperResolutionOverviewTiles) {
    render::PostSuperResolutionSettings settings;
    settings.resurrection = false;
    settings.thinGeometry = false;
    int32 tiles[render::SuperResolutionOverviewTileCount];
    render::SuperResolutionOverviewTiles(View::Overview, settings, tiles);
    CHECK(UsedTiles(tiles) == 8);
    CHECK(tiles[0] == static_cast<int32>(View::SampleCount));
    CHECK(tiles[3] == static_cast<int32>(View::Clamp));
    CHECK(tiles[4] == static_cast<int32>(View::Resurrection));
    CHECK(tiles[7] == static_cast<int32>(View::Flickering));
    CHECK(tiles[8] == render::SuperResolutionEmptyTile);
    CHECK(tiles[11] == render::SuperResolutionEmptyTile);
    CHECK(tiles[13] == static_cast<int32>(View::Field));
    settings.resurrection = true;
    settings.thinGeometry = true;
    render::SuperResolutionOverviewTiles(View::Overview, settings, tiles);
    CHECK(UsedTiles(tiles) == 10);
    CHECK(tiles[8] == static_cast<int32>(View::ResurrectedColor));
    CHECK(tiles[11] == static_cast<int32>(View::ThinGeometry));

    render::SuperResolutionOverviewTiles(View::FieldOverview, settings, tiles);
    CHECK(UsedTiles(tiles) == 7);
    CHECK(tiles[0] == static_cast<int32>(View::Field));
    CHECK(tiles[3] == static_cast<int32>(View::FieldDilatedJacobian));
    CHECK(tiles[12] == static_cast<int32>(View::FieldAntiAliasing));

    // 값 하나를 고르면 칸이 없다.
    render::SuperResolutionOverviewTiles(View::Rejection, settings, tiles);
    CHECK(UsedTiles(tiles) == 0);
}

// 이름마다 그 값만 볼 CVar가 붙는다.
TEST(Renderer_SuperResolutionOverviewLabels) {
    render::PostSuperResolutionSettings settings;
    settings.resurrection = false;
    settings.thinGeometry = false;
    render::PostCanvasText canvas;
    CHECK(render::AddSuperResolutionOverviewLabels(canvas, LabelOutput, settings) == 8);
    REQUIRE(canvas.Lines().Size() == 8);
    CHECK(LabelIs(canvas, 0, "Accumulated Samples (render.tsr.visualization_mode=0)"));
    // field 칸은 field Overview의 값을 알려 준다.
    CHECK(LabelIs(canvas, 7, "Reprojection Field (render.tsr.visualization_mode=-3)"));

    settings.visualizationMode = -3;
    render::PostCanvasText field;
    CHECK(render::AddSuperResolutionOverviewLabels(field, LabelOutput, settings) == 7);
    CHECK(LabelIs(field, 0, "Reprojection Field (render.tsr.visualization_mode=8)"));

    settings.visualizationMode = 4;
    render::PostCanvasText single;
    CHECK(render::AddSuperResolutionOverviewLabels(single, LabelOutput, settings) == 0);
    CHECK(single.Lines().Size() == 0);
}

// 이름은 다른 가시화보다 먼저, AA 뒤에 쓴다.
TEST(Renderer_SuperResolutionLabelStageOrder) {
    using Stage = render::PostChainStage;
    CHECK(render::PostChainLastStage({.visualizeSuperResolution = true}) ==
          Stage::VisualizeSuperResolution);
    CHECK(render::PostChainLastStage({.visualizeSuperResolution = true,
                                      .visualizeMotionBlur = true}) == Stage::VisualizeMotionBlur);
    CHECK(render::PostChainLastStage({.visualizeSuperResolution = true, .upscale = true}) ==
          Stage::Upscale);
}

} // namespace post_visualize_super_resolution_tests_file
