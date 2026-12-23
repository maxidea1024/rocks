// 높이와 weight 파일의 값을 지형과 주고받기(Docs/Design/Terrain 8.9.8절, 8.10.6절).
#include "TerrainFileTransfer.h"

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "../Tools/TerrainToolTarget.h"
#include "../Tools/TerrainToolTransaction.h"
#include "TerrainWeightImport.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/StringView.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainEditor/TerrainEditorMerge.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainHeightImport.h>
#include <TerrainTools/World/TerrainImportPlacement.h>
#include <TerrainTools/World/TerrainWeightExport.h>
#include <TerrainTools/World/TerrainWeightImport.h>

namespace rocks {

namespace {

// 레벨의 undo 메뉴에 보이는 이름이다(UE).
constexpr StringView TransferHeightsTitle("Importing Terrain Heightmap");
constexpr StringView TransferLayersTitle("Importing Terrain Layers");
constexpr StringView TransferBothTitle("Importing Terrain Heightmap and Layers");

// 둘을 모두 덮는 사각형이다. 빈 것은 보지 않는다.
IntRect TransferUnion(const IntRect& left, const IntRect& right) noexcept {
    if (left.IsEmpty() || right.IsEmpty()) {
        return left.IsEmpty() ? right : left;
    }

    return IntRect(IntVec2(math::Min(left.min.x, right.min.x), math::Min(left.min.y, right.min.y)),
                   IntVec2(math::Max(left.max.x, right.max.x), math::Max(left.max.y, right.max.y)));
}

// 병합한 값은 마지막 병합의 결과다. 병합하지 못한 것이 남았으면 낡은 값을 쓰지 않는다.
Result<void> TransferFinishMerge(TerrainToolTarget& target) noexcept {
    if (TerrainEditorMerge* merge = target.Merge()) {
        merge->Tick();
    }

    const TerrainWorldSubsystem* subsystem = target.Subsystem();
    return subsystem != nullptr && subsystem->HasMergeRequests(target.TerrainGuid())
               ? Result<void>::Failure(ErrorCode::NotReady)
               : Result<void>::Success();
}

} // namespace

Result<IntRect> ApplyTerrainImport(TerrainToolTarget& target, const TerrainHeightImage* heights,
                                   Span<const TerrainWeightImport> weights,
                                   const TerrainImportPlacement& placement) noexcept {
    if (heights == nullptr && weights.IsEmpty()) {
        return Result<IntRect>::Failure(ErrorCode::InvalidArgument);
    }

    const StringView title = heights == nullptr  ? TransferLayersTitle
                             : weights.IsEmpty() ? TransferHeightsTitle
                                                 : TransferBothTitle;
    IntRect changed;
    TerrainToolTransaction transaction(target, title);
    const auto edit = [&](TerrainChangeSink& sink) noexcept -> Result<void> {
        if (heights != nullptr) {
            auto imported = ImportTerrainHeights(target.GetWorld(), target.TerrainGuid(),
                                                 target.EditLayer(), *heights, placement, sink);
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            changed = imported.Value();
        }

        for (const TerrainWeightImport& one : weights) {
            auto imported =
                ImportTerrainWeights(target.GetWorld(), target.TerrainGuid(), target.EditLayer(),
                                     one.layerInfo, *one.image, placement, sink);
            if (!imported) {
                return Result<void>::Failure(imported.Error());
            }

            changed = TransferUnion(changed, imported.Value());
        }

        return Result<void>::Success();
    };
    if (auto applied = transaction.Run(TerrainToolTransaction::Edit::CreateLambda(edit));
        !applied) {
        // 다른 편집에 막혀 열지 못한 것은 Transaction이 이미 알렸다.
        if (transaction.IsOpen() || applied.Error() != ErrorCode::Busy) {
            Log::Error(LogTerrainEditor, "\"{Title}\" failed and was undone: {Error}", title,
                       ErrorCodeName(applied.Error()));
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

    auto merged = TransferFinishMerge(target);
    return merged ? ReadTerrainMergedHeights(target.GetWorld(), target.TerrainGuid(), image)
                  : Move(merged);
}

Result<void> ReadTerrainExportWeights(TerrainToolTarget& target, bool usesLayer,
                                      const AssetId& layerInfo,
                                      TerrainWeightImage& image) noexcept {
    if (usesLayer) {
        return ReadTerrainLayerWeights(target.GetWorld(), target.TerrainGuid(), target.EditLayer(),
                                       layerInfo, image);
    }

    auto merged = TransferFinishMerge(target);
    return merged
               ? ReadTerrainMergedWeights(target.GetWorld(), target.TerrainGuid(), layerInfo, image)
               : Move(merged);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
