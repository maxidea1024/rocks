#include <Core/Math/MathUtility.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/PostExposure.h>
#include <Renderer/PostLocalExposure.h>
#include <Renderer/PostVisualizeLocalExposure.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// PP1e2 지역 노출 가시화 시험이다(Docs/Design/Renderer 51.4.5절).
using namespace rocks;

namespace post_visualize_local_exposure_tests_file {

namespace {

// 출력 300 × 180 — 칸 75 × 45, 칸 텍스처 ⌈300 ÷ 4⌉ × ⌈180 ÷ 4⌉ = 75 × 45다. 301 × 181이면 칸
// 텍스처 76 × 46, 칸 75 × 45다.
constexpr IntVec2 OverviewOutput(300, 180);
constexpr double DistanceTolerance = 1e-12;
constexpr double ViewNearPlane = 10.0;

// 줄 index의 문자열이 text와 같은가다.
bool LineIs(const render::PostCanvasText& canvas, usize index, StringView text) noexcept {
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

} // namespace

TEST(Renderer_LocalExposureVisualizationModeClamps) {
    using Mode = render::LocalExposureVisualizationMode;
    CHECK(render::ClampLocalExposureVisualizationMode(-1) == Mode::Overview);
    CHECK(render::ClampLocalExposureVisualizationMode(0) == Mode::Overview);
    CHECK(render::ClampLocalExposureVisualizationMode(3) == Mode::BaseLuminance);
    CHECK(render::ClampLocalExposureVisualizationMode(9) == Mode::FusionWeights);
    CHECK(render::ClampLocalExposureVisualizationMode(12) == Mode::FusionWeights);
}

TEST(Renderer_LocalExposureOverviewTilesAndSizes) {
    using Mode = render::LocalExposureVisualizationMode;
    render::LocalExposureOverviewTile tiles[render::LocalExposureOverviewMaxTiles];
    const uint32 bilateral =
        render::LocalExposureOverviewTiles(false, Span<render::LocalExposureOverviewTile>(tiles));
    REQUIRE(bilateral == 4);
    CHECK(tiles[0].index == 0 && tiles[0].mode == Mode::LocalExposure);
    CHECK(tiles[1].index == 3 && tiles[1].mode == Mode::Thresholds);
    CHECK(tiles[2].index == 12 && tiles[2].mode == Mode::BaseLuminance);
    CHECK(tiles[3].index == 13 && tiles[3].mode == Mode::DetailLuminance);
    const uint32 fusion =
        render::LocalExposureOverviewTiles(true, Span<render::LocalExposureOverviewTile>(tiles));
    REQUIRE(fusion == 6);
    CHECK(tiles[2].index == 12 && tiles[2].mode == Mode::FusionShadows);
    CHECK(tiles[3].index == 13 && tiles[3].mode == Mode::FusionBase);
    CHECK(tiles[4].index == 14 && tiles[4].mode == Mode::FusionHighlights);
    CHECK(tiles[5].index == 15 && tiles[5].mode == Mode::FusionWeights);
    render::LocalExposureOverviewTile two[2];
    CHECK(render::LocalExposureOverviewTiles(true, Span<render::LocalExposureOverviewTile>(two)) ==
          2);

    CHECK(render::LocalExposureOverviewTileTextureSize(IntVec2(301, 181)) == IntVec2(76, 46));
    CHECK(render::VisualizeBufferTileSize(IntVec2(301, 181)) == IntVec2(75, 45));
    CHECK(render::LocalExposureOverviewTileTextureSize(OverviewOutput) == IntVec2(75, 45));
}

TEST(Renderer_LocalExposureOverviewLabels) {
    render::LocalExposureParameters local;
    local.highlightContrast = 0.8;
    local.shadowContrast = 0.6;
    local.highlightThreshold = 0.3;
    local.shadowThreshold = 1.0;
    render::PostCanvasText canvas;
    REQUIRE(render::AddLocalExposureOverviewLabels(canvas, OverviewOutput, local) == 4);
    const Span<const render::PostCanvasLine> lines = canvas.Lines();
    REQUIRE(lines.Size() == 4);
    CHECK(LineIs(canvas, 0, StringView("Local Exposure (H=0.80 / S=0.60)")));
    CHECK(lines[0].x == 8 && lines[0].y == 45 - 19);
    // 0.3f는 0.30000001192…라 %.2f가 0.30이다.
    CHECK(LineIs(canvas, 1, StringView("Thresholds (H=0.30 / S=1.00)")));
    CHECK(lines[1].x == 8 + 3 * 75 && lines[1].y == 45 - 19);
    CHECK(LineIs(canvas, 2, StringView("Base Luminance")));
    CHECK(lines[2].x == 8 && lines[2].y == 4 * 45 - 19);
    CHECK(LineIs(canvas, 3, StringView("Detail Luminance")));
    CHECK(lines[3].x == 8 + 75);
    CHECK(lines[0].color.r == 1.0f && lines[0].color.g == 1.0f && lines[0].color.b == 0.0f);

    local.fusion = true;
    canvas.Clear();
    REQUIRE(render::AddLocalExposureOverviewLabels(canvas, OverviewOutput, local) == 6);
    CHECK(LineIs(canvas, 2, StringView("Shadows")));
    CHECK(LineIs(canvas, 3, StringView("Base")));
    CHECK(LineIs(canvas, 4, StringView("Highlights")));
    CHECK(LineIs(canvas, 5, StringView("Weights")));
    CHECK(canvas.Lines()[5].x == 8 + 3 * 75);
}

TEST(Renderer_VisualizeBufferBorder) {
    const IntVec2 tile(75, 45);
    // 안쪽 사각형 (10, 10)–(64, 34)(UE RightBottom = 10 + 55 − 1)이다.
    CHECK(math::Abs(render::VisualizeBufferBorderDistance(IntVec2(10, 10), tile)) <=
          DistanceTolerance);
    CHECK(math::Abs(render::VisualizeBufferBorderDistance(IntVec2(64, 34), tile)) <=
          DistanceTolerance);
    CHECK(math::Abs(render::VisualizeBufferBorderDistance(IntVec2(5, 20), tile) - 5.0) <=
          DistanceTolerance);
    CHECK(math::Abs(render::VisualizeBufferBorderDistance(IntVec2(70, 20), tile) - 6.0) <=
          DistanceTolerance);
    CHECK(math::Abs(render::VisualizeBufferBorderDistance(IntVec2(0, 0), tile) *
                        render::VisualizeBufferBorderDistance(IntVec2(0, 0), tile) -
                    200.0) <= 1e-9);

    double colorScale = 0.0;
    double alpha = 0.0;
    render::VisualizeBufferBlendFactors(0.0, colorScale, alpha);
    CHECK(colorScale == 1.0 && alpha == 1.0);
    render::VisualizeBufferBlendFactors(8.5, colorScale, alpha);
    CHECK(math::Abs(colorScale - 0.5) <= DistanceTolerance);
    CHECK(math::Abs(alpha - 0.375) <= DistanceTolerance);
    render::VisualizeBufferBlendFactors(9.0, colorScale, alpha);
    CHECK(colorScale == 0.0 && alpha == 0.0);
}

TEST(Renderer_LocalExposureVisualizeForcesLocalExposure) {
    render::PostSettings settings;
    const render::EyeAdaptationParameters eye = render::ComputeEyeAdaptationParameters(settings);
    const IntVec2 half(160, 100);
    CHECK(!render::ComputeLocalExposureParameters(settings, eye, half, 0.0).enabled);
    const render::LocalExposureParameters forced =
        render::ComputeLocalExposureParameters(settings, eye, half, 0.0, true);
    CHECK(forced.enabled);
    CHECK(!forced.fusion);
    settings.localExposureMethod = render::LocalExposureMethod::Fusion;
    const render::LocalExposureParameters fused =
        render::ComputeLocalExposureParameters(settings, eye, half, 0.0, true);
    CHECK(fused.fusion && !fused.enabled);

    render::PostChainStages stages;
    stages.visualizeLocalExposure = true;
    CHECK(render::PostChainLastStage(stages) == render::PostChainStage::VisualizeLocalExposure);
    stages.fxaa = true;
    CHECK(render::PostChainLastStage(stages) == render::PostChainStage::VisualizeLocalExposure);
    stages.upscale = true;
    CHECK(render::PostChainLastStage(stages) == render::PostChainStage::Upscale);

    render::ViewDesc desc;
    CHECK(!desc.visualizeLocalExposure);
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.horizontalFov = math::HalfPi<double>;
    desc.nearPlane = ViewNearPlane;
    desc.renderSize = IntVec2(OverviewOutput.x, OverviewOutput.y);
    desc.bufferSize = desc.renderSize;
    desc.visualizeLocalExposure = true;
    auto view = render::MakeRenderView(desc);
    REQUIRE(view);
    CHECK(view.Value().visualizeLocalExposure);
}

} // namespace post_visualize_local_exposure_tests_file
