// World 병합이 끝난 component에 적용한 패치를 적기(Docs/Design/Terrain 15.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainWorldMergeState.h"

#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Math/IntVector.h>
#include <Object/AssetId.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Patch/TerrainPatchSet.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<void> TerrainWorldStorePatchRows(TerrainWorldMergeState& state, usize index,
                                        TerrainMergeKind merged,
                                        Array<AssetId>& missingLevels) noexcept {
    const ObjectHandle component = state.edit.ComponentAt(index);
    auto level = state.world.GetActorLevel(state.world.GetOwningActor(component));
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    return state.appliedPatches->UpdateRows(state.edit.ComponentKey(index), level.Value(), merged,
                                            state.edit.EditData(index).merged.patches,
                                            missingLevels);
}

} // namespace

Result<void> TerrainWorldLoadPatchImages(TerrainWorldMergeState& state) noexcept {
    if (state.patches == nullptr) {
        return Result<void>::Success();
    }

    Array<IntVec2> keys(TerrainAllocator());
    for (const TerrainMergeKind kind : {TerrainMergeKind::Heightmap, TerrainMergeKind::Weightmap}) {
        keys.Clear();
        for (usize index = 0; index < state.entries.Size(); ++index) {
            if (!HasTerrainMergeKind(state.entries[index].requested, kind)) {
                continue;
            }

            if (auto added = keys.TryPushBack(state.edit.ComponentKey(index)); !added) {
                return added;
            }
        }

        if (auto loaded = state.edit.LoadPatchImages(state.edit.LayerCount(), keys.View(), kind);
            !loaded) {
            return loaded;
        }
    }

    return Result<void>::Success();
}

void TerrainWorldMergeStorePatches(TerrainWorldMergeState& state) noexcept {
    if (state.appliedPatches == nullptr) {
        return;
    }

    Array<AssetId> found(TerrainAllocator());
    Array<AssetId>& missingLevels =
        state.missingPatchLevels != nullptr ? *state.missingPatchLevels : found;
    for (usize index = 0; index < state.entries.Size(); ++index) {
        TerrainWorldMergeEntry& entry = state.entries[index];
        TerrainMergeKind merged = TerrainMergeKind::None;
        if (entry.heightsMerged) {
            merged = merged | TerrainMergeKind::Heightmap;
        }

        if (entry.weightsMerged) {
            merged = merged | TerrainMergeKind::Weightmap;
        }

        if (merged == TerrainMergeKind::None) {
            continue;
        }

        if (auto stored = TerrainWorldStorePatchRows(state, index, merged, missingLevels);
            !stored) {
            // 행이 옛 상태로 남았으니 병합도 다시 한다.
            TerrainWorldMergeLogFailure(state, index, "patch", stored.Error());
            state.Fail(stored.Error());
            entry.heightsFailed = entry.heightsFailed || entry.heightsMerged;
            entry.weightsFailed = entry.weightsFailed || entry.weightsMerged;
        }
    }

    for (const AssetId& level : found) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} was updated without the terrain patches of level {Level}, "
                     "which is not loaded; the patches are applied again when that level is "
                     "loaded, and the terrain cannot be cooked until then",
                     state.info.TerrainGuid(), level);
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
