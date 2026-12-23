// 높이 파일의 값을 지형과 주고받기(Docs/Design/Terrain 8.9.8절).
#include "TerrainHeightTransfer.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "../Tools/TerrainToolTransaction.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Text/StringView.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainHeightImport.h>
#include <TerrainTools/World/TerrainImportPlacement.h>

namespace rocks {

namespace {

// 레벨의 undo 메뉴에 보이는 이름이다(UE).
constexpr StringView TransferImportTitle("Importing Terrain Heightmap");

} // namespace

Result<IntRect> ApplyTerrainHeights(TerrainToolTarget& target, const TerrainHeightImage& image,
                                    const TerrainImportPlacement& placement) noexcept {
    IntRect changed;
    TerrainToolTransaction transaction(target, TransferImportTitle);
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        auto imported = ImportTerrainHeights(target.GetWorld(), target.TerrainGuid(),
                                             target.EditLayer(), image, placement, sink);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        changed = imported.Value();
        return Result<void>::Success();
    };
    if (auto applied = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(edit));
        !applied) {
        // 다른 편집에 막혀 열지 못한 것은 Transaction이 이미 알렸다.
        if (transaction.IsOpen() || applied.Error() != ErrorCode::Busy) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}",
                       TransferImportTitle, ErrorCodeName(applied.Error()));
        }

        transaction.Cancel();
        return Result<IntRect>::Failure(applied.Error());
    }

    transaction.Close();
    return Result<IntRect>::Success(changed);
}

Result<void> ReadTerrainExportHeights(TerrainToolTarget& target, bool usesLayer,
                                      TerrainHeightImage& image) noexcept {
    if (usesLayer) {
        return ReadTerrainLayerHeights(target.GetWorld(), target.TerrainGuid(), target.EditLayer(),
                                       image);
    }

    // 병합 높이는 마지막 병합의 결과다. 병합하지 못한 것이 남았으면 낡은 값을 쓰지 않는다.
    if (TerrainEditorMerge* merge = target.Merge()) {
        merge->Tick();
    }

    const TerrainWorldSubsystem* subsystem = target.Subsystem();
    return subsystem != nullptr && subsystem->HasMergeRequests(target.TerrainGuid())
               ? Result<void>::Failure(ErrorCode::NotReady)
               : ReadTerrainMergedHeights(target.GetWorld(), target.TerrainGuid(), image);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
