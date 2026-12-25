#include <Renderer/PostVisualizeSuperResolution.h>

#include <Core/Math/MathUtility.h>
#include <Core/Text/StringBuilder.h>
#include <Shared/SuperResolutionLayout.h>

namespace rocks::render {

namespace {

using SuperResolutionView = SuperResolutionVisualization;

static_assert(static_cast<int32>(SuperResolutionView::SampleCount) ==
              SUPER_RESOLUTION_VIEW_SAMPLE_COUNT);
static_assert(static_cast<int32>(SuperResolutionView::Disocclusion) ==
              SUPER_RESOLUTION_VIEW_DISOCCLUSION);
static_assert(static_cast<int32>(SuperResolutionView::Rejection) ==
              SUPER_RESOLUTION_VIEW_REJECTION);
static_assert(static_cast<int32>(SuperResolutionView::Clamp) == SUPER_RESOLUTION_VIEW_CLAMP);
static_assert(static_cast<int32>(SuperResolutionView::Resurrection) ==
              SUPER_RESOLUTION_VIEW_RESURRECTION);
static_assert(static_cast<int32>(SuperResolutionView::ResurrectedColor) ==
              SUPER_RESOLUTION_VIEW_RESURRECTED_COLOR);
static_assert(static_cast<int32>(SuperResolutionView::AntiAliasing) ==
              SUPER_RESOLUTION_VIEW_ANTI_ALIASING);
static_assert(static_cast<int32>(SuperResolutionView::Flickering) ==
              SUPER_RESOLUTION_VIEW_FLICKERING);
static_assert(static_cast<int32>(SuperResolutionView::Field) == SUPER_RESOLUTION_VIEW_FIELD);
static_assert(static_cast<int32>(SuperResolutionView::FieldOffset) ==
              SUPER_RESOLUTION_VIEW_FIELD_OFFSET);
static_assert(static_cast<int32>(SuperResolutionView::FieldCoverage) ==
              SUPER_RESOLUTION_VIEW_FIELD_COVERAGE);
static_assert(static_cast<int32>(SuperResolutionView::FieldAntiAliasing) ==
              SUPER_RESOLUTION_VIEW_FIELD_ANTI_ALIASING);
static_assert(static_cast<int32>(SuperResolutionView::FieldNullJacobian) ==
              SUPER_RESOLUTION_VIEW_FIELD_NULL_JACOBIAN);
static_assert(static_cast<int32>(SuperResolutionView::FieldClampedJacobian) ==
              SUPER_RESOLUTION_VIEW_FIELD_CLAMPED_JACOBIAN);
static_assert(static_cast<int32>(SuperResolutionView::FieldDilatedJacobian) ==
              SUPER_RESOLUTION_VIEW_FIELD_DILATED_JACOBIAN);
static_assert(static_cast<int32>(SuperResolutionView::ThinGeometry) ==
              SUPER_RESOLUTION_VIEW_THIN_GEOMETRY);
static_assert(LastSuperResolutionVisualizationMode == SUPER_RESOLUTION_VIEW_COUNT - 1);
static_assert(FirstSuperResolutionVisualizationMode ==
              static_cast<int32>(SuperResolutionView::FieldOverview));
static_assert(SuperResolutionEmptyTile == SUPER_RESOLUTION_VIEW_NONE);

// 칸 이름의 최대 byte다.
constexpr usize SuperResolutionLabelBytes = 96;

const char* SuperResolutionTileName(SuperResolutionView view) noexcept {
    switch (view) {
    case SuperResolutionView::SampleCount:
        return "Accumulated Samples";
    case SuperResolutionView::Disocclusion:
        return "Disocclusion";
    case SuperResolutionView::Rejection:
        return "History Rejection";
    case SuperResolutionView::Clamp:
        return "History Clamp";
    case SuperResolutionView::Resurrection:
        return "Resurrection";
    case SuperResolutionView::ResurrectedColor:
        return "Resurrected Frame";
    case SuperResolutionView::AntiAliasing:
        return "Spatial Anti-Aliasing";
    case SuperResolutionView::Flickering:
        return "Flickering";
    case SuperResolutionView::Field:
        return "Reprojection Field";
    case SuperResolutionView::FieldOffset:
        return "Field Offset";
    case SuperResolutionView::FieldCoverage:
        return "Field Offset Coverage";
    case SuperResolutionView::FieldAntiAliasing:
        return "Field Anti-Aliasing";
    case SuperResolutionView::FieldNullJacobian:
        return "Field Null Jacobian";
    case SuperResolutionView::FieldClampedJacobian:
        return "Field Clamped Jacobian";
    case SuperResolutionView::FieldDilatedJacobian:
        return "Field Dilated Jacobian";
    case SuperResolutionView::ThinGeometry:
        return "Thin Geometry";
    case SuperResolutionView::FieldOverview:
    case SuperResolutionView::Overview:
    case SuperResolutionView::ShowFlag:
        break;
    }

    return "";
}

} // namespace

bool SuperResolutionVisualized(const PostSuperResolutionSettings& settings,
                               bool showFlag) noexcept {
    return showFlag || settings.visualizationMode != DefaultSuperResolutionVisualizationMode;
}

SuperResolutionVisualization
ResolveSuperResolutionVisualization(const PostSuperResolutionSettings& settings) noexcept {
    const auto visualization = static_cast<SuperResolutionVisualization>(
        math::Clamp(settings.visualizationMode, FirstSuperResolutionVisualizationMode,
                    LastSuperResolutionVisualizationMode));
    return visualization == SuperResolutionVisualization::ShowFlag
               ? SuperResolutionVisualization::Overview
               : visualization;
}

void SuperResolutionOverviewTiles(SuperResolutionVisualization overview,
                                  const PostSuperResolutionSettings& settings,
                                  int32 (&tiles)[SuperResolutionOverviewTileCount]) noexcept {
    for (int32& tile : tiles) {
        tile = SuperResolutionEmptyTile;
    }

    const auto put = [&tiles](uint32 x, uint32 y, SuperResolutionView view) noexcept {
        tiles[y * static_cast<uint32>(VisualizeBufferTilesPerSide) + x] = static_cast<int32>(view);
    };
    if (overview == SuperResolutionView::FieldOverview) {
        put(0, 0, SuperResolutionView::Field);
        put(1, 0, SuperResolutionView::FieldNullJacobian);
        put(2, 0, SuperResolutionView::FieldClampedJacobian);
        put(3, 0, SuperResolutionView::FieldDilatedJacobian);
        put(0, 1, SuperResolutionView::FieldOffset);
        put(0, 2, SuperResolutionView::FieldCoverage);
        put(0, 3, SuperResolutionView::FieldAntiAliasing);
        return;
    }

    if (!IsSuperResolutionOverview(overview)) {
        return;
    }

    put(0, 0, SuperResolutionView::SampleCount);
    put(1, 0, SuperResolutionView::Disocclusion);
    put(2, 0, SuperResolutionView::Rejection);
    put(3, 0, SuperResolutionView::Clamp);
    put(0, 1, SuperResolutionView::Resurrection);
    put(3, 1, SuperResolutionView::Flickering);
    put(0, 3, SuperResolutionView::AntiAliasing);
    put(1, 3, SuperResolutionView::Field);
    if (settings.resurrection) {
        put(0, 2, SuperResolutionView::ResurrectedColor);
    }

    if (settings.thinGeometry) {
        put(3, 2, SuperResolutionView::ThinGeometry);
    }
}

uint32 AddSuperResolutionOverviewLabels(PostCanvasText& canvas, IntVec2 outputSize,
                                        const PostSuperResolutionSettings& settings) noexcept {
    const SuperResolutionVisualization overview = ResolveSuperResolutionVisualization(settings);
    int32 tiles[SuperResolutionOverviewTileCount];
    SuperResolutionOverviewTiles(overview, settings, tiles);
    const IntVec2 tileSize = VisualizeBufferTileSize(outputSize);
    uint32 added = 0;
    for (uint32 index = 0; index < SuperResolutionOverviewTileCount; ++index) {
        if (tiles[index] == SuperResolutionEmptyTile) {
            continue;
        }

        const auto view = static_cast<SuperResolutionView>(tiles[index]);
        // field 칸은 나머지 여섯 칸이 있는 field Overview를 알려 준다.
        const bool opensField =
            view == SuperResolutionView::Field && overview != SuperResolutionView::FieldOverview;
        const int32 mode =
            opensField ? static_cast<int32>(SuperResolutionView::FieldOverview) : tiles[index];
        char storage[SuperResolutionLabelBytes];
        FixedStringBuilder label{Span<char>(storage)};
        if (!label.TryAppendFormat("{} (render.tsr.visualization_mode={})",
                                   SuperResolutionTileName(view), mode)) {
            continue;
        }

        const int32 tileX = static_cast<int32>(index) % VisualizeBufferTilesPerSide;
        const int32 tileY = static_cast<int32>(index) / VisualizeBufferTilesPerSide;
        if (canvas.AddShadowedString(VisualizeBufferLabelX + tileX * tileSize.x,
                                     (tileY + 1) * tileSize.y - VisualizeBufferLabelRise,
                                     label.View(), VisualizeBufferLabelColor)) {
            ++added;
        }
    }

    return added;
}

} // namespace rocks::render
