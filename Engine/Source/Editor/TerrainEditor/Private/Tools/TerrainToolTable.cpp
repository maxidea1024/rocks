// 지형 편집 도구의 테이블(Docs/Design/Terrain 8.9.3–8.9.6절).
#include "TerrainToolTable.h"

namespace rocks {

namespace {

constexpr TerrainToolKind ToolTableManage[] = {
    TerrainToolKind::New,     TerrainToolKind::ImportExport, TerrainToolKind::Select,
    TerrainToolKind::Add,     TerrainToolKind::Delete,       TerrainToolKind::Resize,
    TerrainToolKind::Splines, TerrainToolKind::ScriptBrush};
constexpr TerrainToolKind ToolTableSculpt[] = {
    TerrainToolKind::Sculpt,       TerrainToolKind::Erase,     TerrainToolKind::Smooth,
    TerrainToolKind::Flatten,      TerrainToolKind::Ramp,      TerrainToolKind::Erosion,
    TerrainToolKind::HydroErosion, TerrainToolKind::Noise,     TerrainToolKind::Visibility,
    TerrainToolKind::Mirror,       TerrainToolKind::CopyPaste, TerrainToolKind::Mask};
constexpr TerrainToolKind ToolTablePaint[] = {
    TerrainToolKind::Paint, TerrainToolKind::PaintSmooth, TerrainToolKind::PaintFlatten,
    TerrainToolKind::PaintNoise, TerrainToolKind::PaintMask};
// Component는 Sculpt와 Paint만 쓰고 끝에 있다. 다른 도구는 앞의 셋이나 하나를 쓴다.
constexpr TerrainBrushKind ToolTableBrushes[] = {TerrainBrushKind::Circle, TerrainBrushKind::Alpha,
                                                 TerrainBrushKind::Pattern,
                                                 TerrainBrushKind::Component};
constexpr usize ToolTableRoundBrushCount = 3;
// 영역을 붙이는 붓이다(UE BrushSet_Gizmo).
constexpr TerrainBrushKind ToolTablePasteBrushes[] = {
    TerrainBrushKind::Circle, TerrainBrushKind::Alpha, TerrainBrushKind::Pattern,
    TerrainBrushKind::Region};

} // namespace

TerrainToolMode TerrainToolModeOf(TerrainToolKind kind) noexcept {
    // 도구의 값은 탭마다 이어져 있다.
    if (kind < TerrainToolKind::Sculpt) {
        return TerrainToolMode::Manage;
    }

    return kind < TerrainToolKind::Paint ? TerrainToolMode::Sculpt : TerrainToolMode::Paint;
}

Span<const TerrainToolKind> TerrainToolsOf(TerrainToolMode mode) noexcept {
    switch (mode) {
    case TerrainToolMode::Manage:
        return Span<const TerrainToolKind>(ToolTableManage);
    case TerrainToolMode::Sculpt:
        return Span<const TerrainToolKind>(ToolTableSculpt);
    case TerrainToolMode::Paint:
        break;
    }

    return Span<const TerrainToolKind>(ToolTablePaint);
}

Optional<TerrainSculptTool> TerrainSculptToolOf(TerrainToolKind kind) noexcept {
    switch (kind) {
    case TerrainToolKind::Sculpt:
        return TerrainSculptTool::Sculpt;
    case TerrainToolKind::Erase:
        return TerrainSculptTool::Erase;
    case TerrainToolKind::Smooth:
        return TerrainSculptTool::Smooth;
    case TerrainToolKind::Flatten:
        return TerrainSculptTool::Flatten;
    case TerrainToolKind::Erosion:
        return TerrainSculptTool::Erosion;
    case TerrainToolKind::HydroErosion:
        return TerrainSculptTool::HydroErosion;
    case TerrainToolKind::Noise:
        return TerrainSculptTool::Noise;
    case TerrainToolKind::Visibility:
    case TerrainToolKind::Mirror:
    case TerrainToolKind::CopyPaste:
    case TerrainToolKind::Mask:
    case TerrainToolKind::Ramp:
    case TerrainToolKind::Paint:
    case TerrainToolKind::PaintSmooth:
    case TerrainToolKind::PaintFlatten:
    case TerrainToolKind::PaintNoise:
    case TerrainToolKind::PaintMask:
    case TerrainToolKind::New:
    case TerrainToolKind::ImportExport:
    case TerrainToolKind::Select:
    case TerrainToolKind::Add:
    case TerrainToolKind::Delete:
    case TerrainToolKind::Resize:
    case TerrainToolKind::Splines:
    case TerrainToolKind::ScriptBrush:
        break;
    }

    return {};
}

Optional<TerrainPaintTool> TerrainPaintToolOf(TerrainToolKind kind) noexcept {
    switch (kind) {
    case TerrainToolKind::Paint:
        return TerrainPaintTool::Paint;
    case TerrainToolKind::PaintSmooth:
        return TerrainPaintTool::Smooth;
    case TerrainToolKind::PaintFlatten:
        return TerrainPaintTool::Flatten;
    case TerrainToolKind::PaintNoise:
        return TerrainPaintTool::Noise;
    default:
        return {};
    }
}

Optional<TerrainToolTargetType> TerrainTargetTypeOf(TerrainToolKind kind) noexcept {
    if (IsTerrainMaskTool(kind)) {
        return {};
    }

    switch (TerrainToolModeOf(kind)) {
    case TerrainToolMode::Manage:
        break;
    case TerrainToolMode::Sculpt:
        return kind == TerrainToolKind::Visibility ? TerrainToolTargetType::Visibility
                                                   : TerrainToolTargetType::Heightmap;
    case TerrainToolMode::Paint:
        return TerrainToolTargetType::Weightmap;
    }

    return {};
}

bool AffectsTerrainEditLayers(TerrainToolKind kind) noexcept {
    return kind == TerrainToolKind::ImportExport || TerrainTargetTypeOf(kind).HasValue();
}

Span<const TerrainBrushKind> TerrainBrushesOf(TerrainToolKind kind) noexcept {
    const Span<const TerrainBrushKind> every(ToolTableBrushes);
    switch (kind) {
    case TerrainToolKind::Sculpt:
    case TerrainToolKind::Paint:
        return every;
    case TerrainToolKind::Smooth:
    case TerrainToolKind::Flatten:
    case TerrainToolKind::Erosion:
    case TerrainToolKind::HydroErosion:
    case TerrainToolKind::Noise:
    case TerrainToolKind::Visibility:
    case TerrainToolKind::Mask:
    case TerrainToolKind::PaintSmooth:
    case TerrainToolKind::PaintFlatten:
    case TerrainToolKind::PaintNoise:
    case TerrainToolKind::PaintMask:
        return every.Left(ToolTableRoundBrushCount);
    case TerrainToolKind::CopyPaste:
        return Span<const TerrainBrushKind>(ToolTablePasteBrushes);
    case TerrainToolKind::Erase:
        return every.Left(1);
    case TerrainToolKind::Ramp:
    case TerrainToolKind::Mirror:
    case TerrainToolKind::New:
    case TerrainToolKind::ImportExport:
    case TerrainToolKind::Select:
    case TerrainToolKind::Add:
    case TerrainToolKind::Delete:
    case TerrainToolKind::Resize:
    case TerrainToolKind::Splines:
    case TerrainToolKind::ScriptBrush:
        break;
    }

    return {};
}

bool UsesTerrainBrushStrength(TerrainToolKind kind) noexcept {
    return !TerrainBrushesOf(kind).IsEmpty() && kind != TerrainToolKind::Visibility;
}

bool ShowsTerrainRegionMask(TerrainToolKind kind) noexcept {
    return !TerrainBrushesOf(kind).IsEmpty() && kind != TerrainToolKind::Visibility;
}

StringView TerrainSculptTitle(TerrainSculptTool tool) noexcept {
    switch (tool) {
    case TerrainSculptTool::Sculpt:
        return "Terrain Editing: Sculpt";
    case TerrainSculptTool::Erase:
        return "Terrain Editing: Erase";
    case TerrainSculptTool::Smooth:
        return "Terrain Editing: Smooth";
    case TerrainSculptTool::Flatten:
        return "Terrain Editing: Flatten";
    case TerrainSculptTool::Noise:
        return "Terrain Editing: Noise";
    case TerrainSculptTool::Erosion:
        return "Terrain Editing: Erosion";
    case TerrainSculptTool::HydroErosion:
        return "Terrain Editing: Hydro Erosion";
    }

    return "Terrain Editing";
}

StringView TerrainPaintTitle(TerrainPaintTool tool) noexcept {
    switch (tool) {
    case TerrainPaintTool::Paint:
        return "Terrain Editing: Paint";
    case TerrainPaintTool::Smooth:
        return "Terrain Editing: Smooth";
    case TerrainPaintTool::Flatten:
        return "Terrain Editing: Flatten";
    case TerrainPaintTool::Noise:
        return "Terrain Editing: Noise";
    }

    return "Terrain Editing";
}

} // namespace rocks
