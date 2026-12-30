// 기록 없이 바뀐 지형 proxy를 저장할 것으로 표시하기(Docs/Design/Terrain 5.7절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLog.h"
#include "TerrainEditorModifiedProxies.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

void MarkModifiedTerrainProxies(World& world, editor::TransactionHistory& history) noexcept {
    auto* const subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    if (subsystem == nullptr || !history.HasPackageTracker()) {
        return;
    }

    bool cleared = false;
    for (usize index = 0; index < subsystem->InfoCount(); ++index) {
        const TerrainInfo& info = subsystem->InfoAt(index);
        if (info.ModifiedProxyCount() == 0) {
            continue;
        }

        // 열린 Transaction 안의 MarkPackages는 그 Transaction에 기록 밖 변경 마커를 켠다.
        if (history.IsOpen()) {
            Log::Debug(LogTerrainEditor,
                       "Terrain proxies adjusted at registration are marked modified after the "
                       "open transaction ends");
            return;
        }

        history.MarkPackages(info.ModifiedProxies());
        // 방금 읽은 색인이라 지형이 있다.
        (void)subsystem->ClearModifiedProxies(info.TerrainGuid());
        cleared = true;
    }

    if (cleared) {
        history.NoteUnrecorded();
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
