// 지형 편집 도구의 테이블(Docs/Design/Terrain 8.9.3절과 8.9.4절).
#include "TerrainToolTable.h"

namespace rocks {

namespace {

constexpr TerrainToolKind ToolTableManage[] = {TerrainToolKind::New, TerrainToolKind::Select,
                                               TerrainToolKind::Add, TerrainToolKind::Delete};
constexpr TerrainToolKind ToolTableSculpt[] = {TerrainToolKind::Sculpt, TerrainToolKind::Erase,
                                               TerrainToolKind::Smooth, TerrainToolKind::Flatten,
                                               TerrainToolKind::Noise};
// Component는 Sculpt만 쓰고 끝에 있다. 다른 도구는 앞의 셋이나 하나를 쓴다.
constexpr TerrainBrushKind ToolTableBrushes[] = {TerrainBrushKind::Circle, TerrainBrushKind::Alpha,
                                                 TerrainBrushKind::Pattern,
                                                 TerrainBrushKind::Component};
constexpr usize ToolTableRoundBrushCount = 3;

} // namespace

TerrainToolMode TerrainToolModeOf(TerrainToolKind kind) noexcept {
    return kind < TerrainToolKind::Sculpt ? TerrainToolMode::Manage : TerrainToolMode::Sculpt;
}

Span<const TerrainToolKind> TerrainToolsOf(TerrainToolMode mode) noexcept {
    return mode == TerrainToolMode::Manage ? Span<const TerrainToolKind>(ToolTableManage)
                                           : Span<const TerrainToolKind>(ToolTableSculpt);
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
    case TerrainToolKind::Noise:
        return TerrainSculptTool::Noise;
    case TerrainToolKind::New:
    case TerrainToolKind::Select:
    case TerrainToolKind::Add:
    case TerrainToolKind::Delete:
        break;
    }

    return {};
}

Span<const TerrainBrushKind> TerrainBrushesOf(TerrainToolKind kind) noexcept {
    const Span<const TerrainBrushKind> every(ToolTableBrushes);
    switch (kind) {
    case TerrainToolKind::Sculpt:
        return every;
    case TerrainToolKind::Smooth:
    case TerrainToolKind::Flatten:
    case TerrainToolKind::Noise:
        return every.Left(ToolTableRoundBrushCount);
    case TerrainToolKind::Erase:
        return every.Left(1);
    case TerrainToolKind::New:
    case TerrainToolKind::Select:
    case TerrainToolKind::Add:
    case TerrainToolKind::Delete:
        break;
    }

    return {};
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

} // namespace rocks
