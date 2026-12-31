#include <Renderer/PolyteVisualizeLabels.h>

#include <Core/Math/Color.h>
#include <Core/Text/StringBuilder.h>
#include <Renderer/PolyteFallbackRows.h>
#include <Renderer/PolyteStatistics.h>
#include <Renderer/PostCanvasText.h>
#include <Shared/PolyteVisibilityLayout.h>

namespace rocks::render {

namespace polyte_visualize_labels {

constexpr int32 LabelX = 20;
constexpr int32 LabelY = 20;
constexpr int32 LabelStep = 14;
// Overview의 칸 안에서 이름의 자리다.
constexpr int32 TileInset = 6;
constexpr usize LineBytes = 160;
constexpr LinearColor TitleColor{1.0f, 1.0f, 0.0f, 1.0f};
constexpr LinearColor TextColor{1.0f, 1.0f, 1.0f, 1.0f};

const char* NameOf(PolyteVisualization mode) noexcept {
    switch (mode) {
    case PolyteVisualization::None:
        return "";
    case PolyteVisualization::Triangles:
        return "Polyte Triangles";
    case PolyteVisualization::Clusters:
        return "Polyte Clusters";
    case PolyteVisualization::RasterMode:
        return "Polyte Raster Mode";
    case PolyteVisualization::Mask:
        return "Polyte Mask";
    case PolyteVisualization::Groups:
        return "Polyte Groups";
    case PolyteVisualization::Instances:
        return "Polyte Instances";
    case PolyteVisualization::Pages:
        return "Polyte Pages";
    case PolyteVisualization::RasterBins:
        return "Polyte Raster Bins";
    case PolyteVisualization::ShadingBins:
        return "Polyte Shading Bins";
    case PolyteVisualization::MaterialCount:
        return "Polyte Material Count";
    case PolyteVisualization::Overdraw:
        return "Polyte Overdraw";
    case PolyteVisualization::Overview:
        return "Polyte Overview";
    case PolyteVisualization::Fallback:
        return "Polyte Fallback";
    case PolyteVisualization::AssemblyParts:
        return "Polyte Assembly Parts";
    }

    return "";
}

// 줄을 위에서 아래로 쌓는다.
class LabelWriter {
public:
    explicit LabelWriter(PostCanvasText& canvas) noexcept : canvas_(canvas) {
    }

    void Text(const char* text, LinearColor color = TextColor) noexcept {
        Add(LabelX, y_, StringView(text), color);
        y_ += LabelStep;
    }

    template <class... Arguments>
    void Format(LinearColor color, StringView format, const Arguments&... arguments) noexcept {
        char storage[LineBytes];
        FixedStringBuilder line{Span<char>(storage)};
        if (line.TryAppendFormat(format, arguments...).IsOk()) {
            Add(LabelX, y_, line.View(), color);
            y_ += LabelStep;
        }
    }

    void Add(int32 x, int32 y, StringView text, LinearColor color) noexcept {
        count_ += canvas_.AddShadowedString(x, y, text, color) ? 1u : 0u;
    }

    uint32 Count() const noexcept {
        return count_;
    }

private:
    PostCanvasText& canvas_;
    int32 y_ = LabelY;
    uint32 count_ = 0;
};

void AddMeaning(LabelWriter& writer, const PolyteVisualizationLabels& labels) noexcept {
    switch (labels.mode) {
    case PolyteVisualization::RasterMode:
        writer.Text("Blue: software");
        writer.Text("Orange: hardware");
        writer.Text("Cyan: software voxels");
        writer.Text("Yellow: hardware voxels");
        break;
    case PolyteVisualization::RasterBins:
        writer.Text("Dark purple: fixed function");
        break;
    case PolyteVisualization::Overdraw:
        writer.Text("Brighter: more triangles or voxel bricks over the pixel");
        break;
    case PolyteVisualization::AssemblyParts:
        writer.Text("A color for each part of the assembly");
        writer.Text("Dark blue: the assembly itself");
        writer.Text("Gray: not an assembly");
        break;
    case PolyteVisualization::Fallback:
        writer.Text("Green: drawn with Polyte");
        for (uint32 index = 1; labels.fallbacks != nullptr && index < PolyteFallbackReasonCount;
             ++index) {
            const PolyteFallbackReason reason = static_cast<PolyteFallbackReason>(index);
            if (labels.fallbacks->counts[index] != 0) {
                writer.Format(LinearColor::FromSRGB(PolyteFallbackColorOf(reason)), "{}: {}",
                              PolyteFallbackNameOf(reason), labels.fallbacks->counts[index]);
            }
        }

        break;
    default:
        break;
    }
}

void AddStatistics(LabelWriter& writer, const PolyteStatistics& statistics) noexcept {
    const PolyteCullCounters& culling = statistics.culling;
    const PolyteStreamingStats& streaming = statistics.streaming;
    writer.Format(TextColor, "Instances {} ({} tested twice), nodes {}, candidate clusters {}",
                  culling.instances, culling.postInstances, culling.nodes, culling.clusters);
    writer.Format(TextColor, "Clusters {}: software {}, hardware {}", culling.visible,
                  culling.softwareClusters, culling.hardwareClusters);
    writer.Format(TextColor, "Triangles {}: software {}, hardware {}",
                  uint64{culling.softwareTriangles} + culling.hardwareTriangles,
                  culling.softwareTriangles, culling.hardwareTriangles);
    writer.Format(TextColor, "Voxels: clusters {} (hardware {}), bricks {}", culling.voxelClusters,
                  culling.hardwareVoxels, culling.bricks);
    writer.Format(TextColor, "Displacement: patches {}, small triangles {} (largest pass)",
                  culling.patches, culling.microTriangles);
    writer.Format(TextColor, "Meshes {} of {} ready, list overflows {}", streaming.readyMeshes,
                  streaming.meshes, statistics.overflows);
    writer.Format(TextColor, "Pages: root {}, streamed {}, requested {}, reading {}",
                  streaming.rootPages, streaming.streamingPages, streaming.requestedPages,
                  streaming.pendingReads);
    writer.Format(TextColor, "Pages evicted {}, failed {}, quality {:.2f}", streaming.evictedPages,
                  streaming.failedPages, statistics.quality);
}

// 첫 칸은 원래 화면이고 이름 대신 위의 줄이 있다.
void AddTileNames(LabelWriter& writer, IntVec2 size) noexcept {
    constexpr int32 Columns = static_cast<int32>(polyte_layout::PolyteOverviewColumns);
    constexpr int32 Rows = static_cast<int32>(polyte_layout::PolyteOverviewRows);
    for (int32 tile = 1; tile < Columns * Rows; ++tile) {
        writer.Add(tile % Columns * size.x / Columns + TileInset,
                   tile / Columns * size.y / Rows + TileInset,
                   StringView(NameOf(static_cast<PolyteVisualization>(tile))), TitleColor);
    }
}

} // namespace polyte_visualize_labels

uint32 AddPolyteVisualizationLabels(PostCanvasText& canvas,
                                    const PolyteVisualizationLabels& labels) noexcept {
    using namespace polyte_visualize_labels;
    if (labels.mode == PolyteVisualization::None) {
        return 0;
    }

    LabelWriter writer(canvas);
    writer.Text(NameOf(labels.mode), TitleColor);
    AddMeaning(writer, labels);
    if (labels.statistics != nullptr) {
        AddStatistics(writer, *labels.statistics);
    }

    if (labels.mode == PolyteVisualization::Overview) {
        AddTileNames(writer, labels.size);
    }

    return writer.Count();
}

} // namespace rocks::render
