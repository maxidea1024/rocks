#include <Renderer/PolyteVisualizeLabels.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringView.h>
#include <Renderer/PolyteFallbackRows.h>
#include <Renderer/PolyteStatistics.h>
#include <Renderer/PostCanvasText.h>
#include <Renderer/PostChainGpu.h>
#include <Renderer/RenderView.h>
#include <TestSupport/Test.h>

// Polyte 시각화 시험이다(Docs/Design/Polyte 6.5절).

using namespace rocks;

namespace polyte_visualize_tests_file {

uint32 LabelCount(const render::PolyteVisualizationLabels& labels) {
    render::PostCanvasText canvas;
    const uint32 added = render::AddPolyteVisualizationLabels(canvas, labels);
    return canvas.Lines().Size() == added && !canvas.Dropped() ? added : 100u;
}

// 종류마다 이름이 있고, 색이 뜻을 갖는 종류는 그 뜻도 쓴다.
TEST(PolyteVisualize_Labels) {
    using render::PolyteVisualization;
    CHECK(LabelCount({}) == 0);
    for (uint32 index = 1; index <= render::LastPolyteVisualization; ++index) {
        const PolyteVisualization mode = static_cast<PolyteVisualization>(index);
        uint32 expected = 1;
        switch (mode) {
        case PolyteVisualization::RasterMode:
            expected = 5;
            break;
        case PolyteVisualization::RasterBins:
        case PolyteVisualization::Overdraw:
        case PolyteVisualization::Fallback:
            expected = 2;
            break;
        case PolyteVisualization::AssemblyParts:
            expected = 4;
            break;
        case PolyteVisualization::Overview:
            // 첫 칸 뒤의 칸마다 이름이 있다.
            expected = 12;
            break;
        default:
            break;
        }

        CHECK(LabelCount({mode, IntVec2(1280, 720)}) == expected);
    }
}

// 있는 이유만 쓰고, 통계는 여덟 줄이다.
TEST(PolyteVisualize_LabelsWriteTheNumbers) {
    SystemAllocator allocator;
    render::PolyteFallbackRows fallbacks(allocator);
    fallbacks.counts[static_cast<uint32>(render::PolyteFallbackReason::NoData)] = 12;
    fallbacks.counts[static_cast<uint32>(render::PolyteFallbackReason::Component)] = 1;
    render::PolyteStatistics statistics;
    statistics.culling.softwareTriangles = 4000000000u;
    statistics.culling.hardwareTriangles = 4000000000u;
    statistics.culling.voxelClusters = 41;
    statistics.culling.hardwareVoxels = 3;
    statistics.culling.bricks = 5123;
    statistics.culling.patches = 321;
    statistics.culling.microTriangles = 4567;
    statistics.culling.queuedPatches = 654;
    statistics.culling.finishedPatches = 1987;
    statistics.culling.immediateTriangles = 76543;
    statistics.streaming.evictedPages = 77;
    render::PolyteVisualizationLabels labels;
    labels.mode = render::PolyteVisualization::Fallback;
    labels.size = IntVec2(1280, 720);
    labels.fallbacks = &fallbacks;
    CHECK(LabelCount(labels) == 4);
    labels.statistics = &statistics;
    CHECK(LabelCount(labels) == 13);

    render::PostCanvasText canvas;
    (void)render::AddPolyteVisualizationLabels(canvas, labels);
    const auto has = [&canvas](StringView text) {
        for (const render::PostCanvasLine& line : canvas.Lines()) {
            const Span<const uint8> chars = canvas.Chars().Slice(line.first, line.count);
            if (StringView(reinterpret_cast<const char*>(chars.Data()), chars.Size()) == text) {
                return true;
            }
        }

        return false;
    };
    CHECK(has("The mesh has no Polyte data: 12"));
    CHECK(has("Triangles 8000000000: software 4000000000, hardware 4000000000"));
    CHECK(has("Voxels: clusters 41 (hardware 3), bricks 5123"));
    CHECK(has("Displacement: patches 321, small triangles 4567 (largest pass)"));
    CHECK(has("Displacement by compute: patches split 654, drawn 1987, small triangles 76543"));
    CHECK(has("Pages evicted 77, failed 0, quality 1.00"));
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
