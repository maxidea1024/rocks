#include <Renderer/PolyteVisualizeLabels.h>

#include <Core/Math/Color.h>
#include <Renderer/PolyteFallbackRows.h>
#include <Renderer/PolyteStatistics.h>
#include <Renderer/PostCanvasText.h>
#include <Shared/PolyteVisibilityLayout.h>

#include "VisualizationLabelWriter.h"

namespace rocks::render {

namespace polyte_visualize_labels {

// Overview의 칸 안에서 이름의 자리다.
constexpr int32 TileInset = 6;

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

void AddMeaning(VisualizationLabelWriter& writer,
                const PolyteVisualizationLabels& labels) noexcept {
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
                writer.FormatColored(LinearColor::FromSRGB(PolyteFallbackColorOf(reason)), "{}: {}",
                                     PolyteFallbackNameOf(reason), labels.fallbacks->counts[index]);
            }
        }

        break;
    default:
        break;
    }
}

void AddStatistics(VisualizationLabelWriter& writer, const PolyteStatistics& statistics) noexcept {
    const PolyteCullCounters& culling = statistics.culling;
    const PolyteStreamingStats& streaming = statistics.streaming;
    writer.Format("Instances {} ({} tested twice), nodes {}, candidate clusters {}",
                  culling.instances, culling.postInstances, culling.nodes, culling.clusters);
    writer.Format("Clusters {}: software {}, hardware {}", culling.visible,
                  culling.softwareClusters, culling.hardwareClusters);
    writer.Format("Triangles {}: software {}, hardware {}",
                  uint64{culling.softwareTriangles} + culling.hardwareTriangles,
                  culling.softwareTriangles, culling.hardwareTriangles);
    writer.Format("Voxels: clusters {} (hardware {}), bricks {}", culling.voxelClusters,
                  culling.hardwareVoxels, culling.bricks);
    writer.Format("Displacement: patches {}, small triangles {} (largest pass)", culling.patches,
                  culling.microTriangles);
    writer.Format("Displacement by compute: patches split {}, drawn {}, small triangles {}",
                  culling.queuedPatches, culling.finishedPatches, culling.immediateTriangles);
    if (culling.dicedTriangles != 0) {
        writer.Format("Displacement, first pass: small triangles {}, hidden {} (patches {})",
                      culling.dicedTriangles, culling.hiddenMicroTriangles, culling.hiddenPatches);
        writer.Format("  no pixel {}, no area {}; patches split by 1: {}, 2: {}, 4: {}, 8: {}",
                      culling.emptyMicroTriangles, culling.flatMicroTriangles,
                      culling.patchSizes[0], culling.patchSizes[1], culling.patchSizes[2],
                      culling.patchSizes[3]);
    }

    writer.Format("Meshes {} of {} ready, list overflows {}", streaming.readyMeshes,
                  streaming.meshes, statistics.overflows);
    writer.Format("Pages: root {}, streamed {}, requested {}, reading {}", streaming.rootPages,
                  streaming.streamingPages, streaming.requestedPages, streaming.pendingReads);
    writer.Format("Pages evicted {}, failed {}, quality {:.2f}", streaming.evictedPages,
                  streaming.failedPages, statistics.quality);
}

// 첫 칸은 원래 화면이고 이름 대신 위의 줄이 있다.
void AddTileNames(VisualizationLabelWriter& writer, IntVec2 size) noexcept {
    constexpr int32 Columns = static_cast<int32>(polyte_layout::PolyteOverviewColumns);
    constexpr int32 Rows = static_cast<int32>(polyte_layout::PolyteOverviewRows);
    for (int32 tile = 1; tile < Columns * Rows; ++tile) {
        writer.AddAt(tile % Columns * size.x / Columns + TileInset,
                     tile / Columns * size.y / Rows + TileInset,
                     StringView(NameOf(static_cast<PolyteVisualization>(tile))),
                     VisualizationLabelWriter::TitleColor);
    }
}

} // namespace polyte_visualize_labels

uint32 AddPolyteVisualizationLabels(PostCanvasText& canvas,
                                    const PolyteVisualizationLabels& labels) noexcept {
    using namespace polyte_visualize_labels;
    if (labels.mode == PolyteVisualization::None) {
        return 0;
    }

    VisualizationLabelWriter writer(canvas);
    writer.Title(NameOf(labels.mode));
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
