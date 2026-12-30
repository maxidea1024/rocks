// New 도구의 Create가 만들 지형(Docs/Design/Terrain 8.10.6절 TN8e3).
#include "TerrainNewCreatePlan.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks {

namespace {

bool PlanIsSameSizing(const TerrainSizing& left, const TerrainSizing& right) noexcept {
    return left.subsectionSizeQuads == right.subsectionSizeQuads &&
           left.numSubsections == right.numSubsections &&
           left.componentCountX == right.componentCountX &&
           left.componentCountY == right.componentCountY;
}

} // namespace

bool operator==(const TerrainNewCreatePlan& left, const TerrainNewCreatePlan& right) noexcept {
    const TerrainCreateParams& before = left.params;
    const TerrainCreateParams& after = right.params;
    if (!PlanIsSameSizing(before.sizing, after.sizing) ||
        before.gridSizeInComponents != after.gridSizeInComponents ||
        !(before.location == after.location) || !(before.rotation == after.rotation) ||
        !(before.scale == after.scale) || !(before.material == after.material) ||
        left.alphamapType != right.alphamapType || left.rows.Size() != right.rows.Size()) {
        return false;
    }

    for (usize index = 0; index < left.rows.Size(); ++index) {
        const TerrainNewLayer& row = left.rows[index];
        const TerrainNewLayer& other = right.rows[index];
        if (!(row.name == other.name) || !(row.layerInfo == other.layerInfo) ||
            !(row.file.View() == other.file.View())) {
            return false;
        }
    }

    return true;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
