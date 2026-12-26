// 내보내기 전에 남은 병합 끝내기(Docs/Design/Terrain 8.9.8절).
#include "TerrainMergeFinish.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainToolTarget.h"

#include <Core/Error.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorMerge.h>

namespace rocks {

Result<void> FinishTerrainMerge(TerrainToolTarget& target) noexcept {
    if (TerrainEditorMerge* merge = target.Merge()) {
        merge->Tick();
    }

    const TerrainWorldSubsystem* subsystem = target.Subsystem();
    return subsystem != nullptr && subsystem->HasMergeRequests(target.TerrainGuid())
               ? Result<void>::Failure(ErrorCode::NotReady)
               : Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
