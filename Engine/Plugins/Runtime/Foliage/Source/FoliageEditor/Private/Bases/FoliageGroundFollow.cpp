// 지형이 바뀐 것을 따라가기(Docs/Design/Foliage 12.5절, 12.6절).
#include "FoliageBaseFollower.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Transactions/FoliageUnrecordedSink.h"
#include "FoliageFollowTypes.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/UnrecordedEditScope.h>
#include <Foliage/Cells/FoliageCellComponent.generated.h>
#include <Foliage/Cells/FoliageCellComponent.h>
#include <FoliageTools/Edit/FoliageBaseEdit.h>
#include <FoliageTools/Edit/FoliageKeyChange.h>
#include <FoliageTools/Edit/FoliageTerrainSnap.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>

namespace rocks {

TerrainWorldSubsystem* FoliageBaseFollower::Terrains() const noexcept {
    return world_.GetSubsystem<TerrainWorldSubsystem>();
}

void FoliageBaseFollower::DropEdited() noexcept {
    edited_.Clear();
    replacements_.Clear();
}

void FoliageBaseFollower::OnHeightsChanged(const TerrainHeightsChange& change) noexcept {
    // 되돌리기가 지형을 돌려놓을 때 식생도 자기 단계로 돌아온다.
    if (change.kind == TerrainHeightsChangeKind::Restored) {
        return;
    }

    const TerrainInfo* const info = Terrains()->FindInfo(change.terrainGuid);
    if (info == nullptr || info->ComponentSizeQuads() <= 0) {
        return;
    }

    const bool isEdited = change.kind == TerrainHeightsChangeKind::Edited;
    auto added = (isEdited ? edited_ : unrecorded_).Add(change, info->ComponentSizeQuads());
    needsSnap_ = needsSnap_ || !isEdited;
    if (!added) {
        Log::Warning(LogFoliageEditor, "Foliage will not follow a terrain change: {Error}",
                     ErrorCodeName(added.Error()));
    }
}

void FoliageBaseFollower::OnTerrainReplaced(const TerrainReplacement& change) noexcept {
    if (auto kept = replacements_.TryPushBack(change); !kept) {
        Log::Warning(LogFoliageEditor, "Foliage will not follow a resized terrain: {Error}",
                     ErrorCodeName(kept.Error()));
    }
}

Result<void> FoliageBaseFollower::PlanTerrain(const FoliageRowKey& row, const Guid& terrain,
                                              FoliageBasePlan& out) const noexcept {
    Guid target = terrain;
    for (const TerrainReplacement& each : replacements_) {
        // 온 차례대로 따라가면 여러 번 바꾼 것도 마지막 지형에 닿는다.
        target = each.oldTerrain == target ? each.newTerrain : target;
    }

    const TerrainWorldSubsystem* const terrains = Terrains();
    return terrains != nullptr && terrains->FindInfo(target) != nullptr
               ? out.rebinds.TryPushBack(FoliageBaseRebind{row, target})
               : out.gone.TryPushBack(row);
}

Result<void> FoliageBaseFollower::SnapGrounds(FoliageBaseEdit& edit,
                                              const FoliageGroundChanges& changes,
                                              bool removesOverHoles) noexcept {
    if (!hooks_.followsTerrain.Execute()) {
        return Result<void>::Success();
    }

    // 지형의 컴포넌트에 새로 이은 줄이 있다.
    if (auto refreshed = index_.Refresh(world_); !refreshed) {
        return refreshed;
    }

    FoliageFollowTypes types(world_, hooks_.openType);
    Array<FoliageRowKey> rows(FoliageAllocator());
    for (const FoliageGroundChanges::Ground& ground : changes.Grounds()) {
        rows.Clear();
        for (const FoliageBaseCell& cell : index_.Cells()) {
            for (const FoliageBaseStart& base : cell.bases) {
                if (!(base.terrain == ground.terrain)) {
                    continue;
                }

                if (auto pushed = rows.TryPushBack(FoliageRowKey{cell.component, base.row});
                    !pushed) {
                    return pushed;
                }
            }
        }

        if (rows.IsEmpty()) {
            continue;
        }

        auto snapped = edit.SnapToTerrain({.terrain = ground.terrain,
                                           .areas = ground.areas.View(),
                                           .rows = rows.View(),
                                           .types = &types,
                                           .removesOverHoles = removesOverHoles});
        if (!snapped) {
            return snapped;
        }
    }

    return Result<void>::Success();
}

uint64 FoliageBaseFollower::PlantRevision() const noexcept {
    uint64 latest = 0;
    for (const FoliageBaseCell& cell : index_.Cells()) {
        (void)world_.With<FoliageCellComponent>(
            cell.component, [&latest](const FoliageCellComponent& value) noexcept {
                for (usize block = 0; block < value.Blocks().Size(); ++block) {
                    latest = math::Max(latest, value.BlockRevision(static_cast<uint32>(block)));
                }
            });
    }

    return latest;
}

void FoliageBaseFollower::Tick() noexcept {
    if ((!needsSnap_ && !wasReplayed_) || history_.IsOpen()) {
        return;
    }

    const bool hasNewGround = needsSnap_;
    needsSnap_ = false;
    wasReplayed_ = false;
    if (unrecorded_.IsEmpty() || !hooks_.canWrite.Execute() || !hooks_.followsTerrain.Execute()) {
        return;
    }

    auto snapped = index_.Refresh(world_);
    if (snapped) {
        // 되돌리기가 식생을 건드리지 않았으면 이미 맞아 있다.
        if (!hasNewGround && PlantRevision() == snappedRevision_) {
            return;
        }

        snapped = SnapUnrecorded();
        snappedRevision_ = PlantRevision();
        if (!snapped && snapped.Error() == ErrorCode::Busy) {
            // 끌고 있는 편집이 있다. 끝난 뒤에 한다.
            needsSnap_ = true;
            return;
        }
    }

    if (!snapped) {
        Log::Warning(LogFoliageEditor, "Foliage could not follow a terrain change: {Error}",
                     ErrorCodeName(snapped.Error()));
    }
}

Result<void> FoliageBaseFollower::SnapUnrecorded() noexcept {
    using Out = Result<void>;
    auto scope = history_.BeginUnrecorded();
    if (!scope) {
        return Out::Failure(scope.Error());
    }

    FoliageUnrecordedSink sink(history_);
    auto edit = FoliageBaseEdit::Begin(world_, sink);
    if (!edit) {
        return Out::Failure(edit.Error());
    }

    // 앞선 기록이 그 칸에서 그 번호의 식생을 찾아야 한다. 그래서 지우지도 옮겨 넣지도 않는다.
    edit.Value().KeepInCells();
    if (auto snapped = SnapGrounds(edit.Value(), unrecorded_, false); !snapped) {
        return snapped;
    }

    Array<FoliageKeyChange> changes(FoliageAllocator());
    auto finished = edit.Value().Finish(changes);
    return finished ? Out::Success() : Out::Failure(finished.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
