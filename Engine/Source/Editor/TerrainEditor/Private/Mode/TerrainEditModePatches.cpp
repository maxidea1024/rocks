// 붙지 않은 지형 패치의 알림과 고치기, 새 스크립트 brush를 붙일 곳(Docs/Design/Terrain 15.11절,
// 18.9절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainEditMode.h"
#include "TerrainEditText.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EditorViewport/Modes/EditorModeManager.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainEditor/TerrainEditorBrushBindings.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainEditor/TerrainEditorPatchBindings.h>

namespace rocks {

usize TerrainEditMode::UnassignedPatchCount() const noexcept {
    TerrainEditorMerge* const merge = target_->Merge();
    return merge != nullptr && target_->Info() != nullptr ? merge->PatchBindings().UnassignedCount()
                                                          : 0;
}

Text TerrainEditMode::UnassignedPatchesText() const noexcept {
    const usize count = UnassignedPatchCount();
    return unfixedPatches_ != 0 && unfixedPatches_ == count ? TerrainUnfixedPatchesText(count)
                                                            : TerrainUnassignedPatchesText(count);
}

void TerrainEditMode::FixPatchBindings() noexcept {
    TerrainEditorMerge* const merge = target_->Merge();
    // 고른 layer를 칠할 수 없는 것은 상관없다.
    const TerrainEditBlock block = Block();
    if (merge == nullptr || (block != TerrainEditBlock::None && !IsTerrainLayerBlock(block))) {
        return;
    }

    auto fixed = merge->PatchBindings().FixAll();
    if (!fixed) {
        Log::Warning(LogTerrainEditor, "The terrain patches could not be fixed: {Error}",
                     ErrorCodeName(fixed.Error()));
    }

    unfixedPatches_ =
        !fixed || fixed.Value().failed != 0 ? merge->PatchBindings().UnassignedCount() : 0;
    // 붙인 것이 없으면 바뀐 것도 없어 패널이 스스로 갱신되지 않는다.
    modes_.RequestUpdate();
}

TerrainScriptBrushPlace TerrainEditMode::ScriptBrushPlace() const noexcept {
    const TerrainInfo* const info = target_->Info();
    return info != nullptr && !info->Owner().IsNull()
               ? TerrainScriptBrushPlace{.terrain = info->Owner(), .layer = target_->EditLayer()}
               : TerrainScriptBrushPlace{};
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
