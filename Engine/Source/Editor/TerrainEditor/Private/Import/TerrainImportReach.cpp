// 높이 파일이 지형에 닿는지(Docs/Design/Terrain 8.9.8절).
#include "TerrainImportReach.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainComponentCells.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Files/TerrainFileSize.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainImportPlacement.h>

namespace rocks {

bool ReachesTerrain(const TerrainBrushSpace& space, const TerrainImportPlacement& placement,
                    const TerrainFileSize& size) noexcept {
    // Original이 아니면 지형 전체를 바꾼다. component는 하나 이상 있다.
    if (placement.transform != TerrainImportTransform::Original) {
        return true;
    }

    const IntRect target = placement.TargetRect(size, space.extent);
    Array<IntVec2> keys(TerrainAllocator());
    if (target.IsEmpty() || !ReadTerrainComponentKeys(*space.info, keys)) {
        return false;
    }

    for (const IntVec2& key : keys) {
        if (target.Overlaps(TerrainComponentVertices(key, space.quads))) {
            return true;
        }
    }

    return false;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
