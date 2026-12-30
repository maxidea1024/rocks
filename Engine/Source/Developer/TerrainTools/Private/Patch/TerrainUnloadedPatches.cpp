// 로드되지 않은 레벨의 지형 패치 알리기(Docs/Design/Terrain 15.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainUnloadedPatches.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/World/TerrainWorldEdit.h>

namespace rocks {

Result<void> ListUnloadedPatchLevels(const TerrainWorldEdit& edit,
                                     Array<AssetId>& levels) noexcept {
    auto patches = edit.AppliedPatches();
    if (!patches) {
        return Result<void>::Failure(patches.Error());
    }

    if (patches.Value() == nullptr) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        if (auto listed = patches.Value()->AppendUnloadedLevels(
                edit.EditData(index).merged.patches.View(), levels);
            !listed) {
            return listed;
        }
    }

    return Result<void>::Success();
}

void WarnUnloadedPatchLevels(const Guid& terrainGuid, StringView operation,
                             Span<const AssetId> levels) noexcept {
    for (const AssetId& level : levels) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} was {Operation} while level {Level} was not loaded. The "
                     "terrain patches of that level no longer change the terrain; load the level "
                     "and run terrain.fix_patch_bindings to assign them again",
                     terrainGuid, operation, level);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
