// 지형 크기 미리보기의 선(Docs/Design/Terrain 7.9.4절과 8.9.8절).
#include "TerrainPreviewLines.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPreviewColors.h"
#include "TerrainPreviewGrid.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

void TerrainPreviewLines::Add(bool isAlongX, double across, double from, double to, uint32 color,
                              render::RenderDepthGroup group) noexcept {
    if (!status_ || !(from < to)) {
        return;
    }

    const Vec3d start = isAlongX ? Vec3d(from, across, 0.0) : Vec3d(across, from, 0.0);
    const Vec3d end = isAlongX ? Vec3d(to, across, 0.0) : Vec3d(across, to, 0.0);
    status_ =
        elements_.AddLine(group, {frame_.TransformPoint(start), frame_.TransformPoint(end), color});
}

void TerrainPreviewLines::AddGrid(const TerrainPreviewGrid& grid) noexcept {
    if (grid.sectionQuads < 1 || grid.sections < 1) {
        return;
    }

    AddBorders(true, grid);
    AddBorders(false, grid);
}

void TerrainPreviewLines::AddBorders(bool isAlongX, const TerrainPreviewGrid& grid) noexcept {
    const double from = isAlongX ? grid.min.x : grid.min.y;
    const double to = isAlongX ? grid.max.x : grid.max.y;
    const double low = isAlongX ? grid.min.y : grid.min.x;
    const double high = isAlongX ? grid.max.y : grid.max.x;
    for (int32 index = 1;; ++index) {
        const double across = low + static_cast<double>(index) * grid.sectionQuads;
        if (!(across < high)) {
            break;
        }

        const bool isComponent = index % grid.sections == 0;
        const bool isRegion = isComponent && grid.regionComponents > 0 &&
                              index / grid.sections % grid.regionComponents == 0;
        Add(isAlongX, across, from, to,
            isRegion      ? TerrainPreviewColors::Edge
            : isComponent ? TerrainPreviewColors::Component
                          : TerrainPreviewColors::Section);
    }

    // component보다 작은 사각형에서는 두 모서리가 가운데에서 만난다.
    const double corner =
        math::Min(CornerLength * grid.sections * grid.sectionQuads, 0.5 * (to - from));
    for (const double across : {low, high}) {
        Add(isAlongX, across, from + corner, to - corner, TerrainPreviewColors::Edge);
        Add(isAlongX, across, from, from + corner, TerrainPreviewColors::Corner);
        Add(isAlongX, across, to - corner, to, TerrainPreviewColors::Corner);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
