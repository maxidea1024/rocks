// 복사본을 내보낼 파일을 하나씩 묻는 차례(Docs/Design/Terrain 8.10.6절 TN8e4).
#include "TerrainRegionExportSteps.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Mode/TerrainEditMode.h"
#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>

namespace rocks {

void TerrainRegionExportSteps::Start(const TerrainEditMode& mode) noexcept {
    Clear();
    if (auto collected = mode.CollectRegionExport(files_); !collected) {
        Log::Error(LogTerrainEditor, "The copied data to export could not be listed: {Error}",
                   ErrorCodeName(collected.Error()));
        Clear();
    }
}

void TerrainRegionExportSteps::Take(StringView path) noexcept {
    if (Current() == nullptr || path.IsEmpty()) {
        return;
    }

    if (auto kept = files_.items[next_].path.TryAssign(path); !kept) {
        Log::Error(LogTerrainEditor, "The export file {File} could not be chosen: {Error}", path,
                   ErrorCodeName(kept.Error()));
        Clear();
        return;
    }

    ++next_;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
