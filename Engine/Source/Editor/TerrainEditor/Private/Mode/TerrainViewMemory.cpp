// 지형 모드 전용 보기의 기억(Docs/Design/Terrain 7.9.7절).
#include "TerrainViewMemory.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Terrain/Render/TerrainConsoleSettings.h>

namespace rocks {

void TerrainViewMemory::Enter() noexcept {
    restored_.Reset();
    if (IsEditModeOnly(kept_)) {
        restored_ = terrain::WatchConsoleViewMode();
        (void)restored_->Changed();
        Set(kept_);
    }
}

void TerrainViewMemory::Exit() noexcept {
    const TerrainViewMode current = terrain::ConsoleViewMode();
    const bool isExclusive = IsEditModeOnly(current);
    // Enter가 쓴 값이 아직 적용되지 않았으면 지금 값을 다시 써서 거둔다. 그러지 않으면 모드가 끝난
    // 뒤에 전용 보기가 된다. 사용자가 보기를 바꾼 것이 아니므로 기억은 그대로 둔다.
    const bool isPending = !isExclusive && restored_ && !restored_->Changed();
    if (isExclusive || isPending) {
        Set(isExclusive ? TerrainViewMode::Normal : current);
    }

    if (!isPending) {
        kept_ = isExclusive ? current : TerrainViewMode::Normal;
    }

    restored_.Reset();
}

void TerrainViewMemory::Set(TerrainViewMode mode) noexcept {
    if (auto set = terrain::SetConsoleViewMode(mode); !set) {
        Log::Error(LogTerrainEditor, "The terrain view mode could not be restored: {Error}",
                   ErrorCodeName(set.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
