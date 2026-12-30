// component 지우기 도구(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainDeleteTool.h"
#include "TerrainRegionStep.h"
#include "TerrainSelectionStep.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Error.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/World/TerrainComponentOps.h>

namespace rocks {

StringView TerrainDeleteTool::TransactionTitle() const noexcept {
    return "Terrain Editing: Delete";
}

Optional<TerrainToolHit> TerrainDeleteTool::Locate(TerrainToolTarget& target,
                                                   const Ray<double>& ray) noexcept {
    return target.HitSurface(ray);
}

Result<void> TerrainDeleteTool::Begin(TerrainToolTarget& target,
                                      const TerrainToolHit& hit) noexcept {
    (void)hit;
    const TerrainSelection* selection = target.Selection();
    if (selection == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    mode_ = selection->ComponentCount() != 0 ? Mode::Selection : Mode::Brush;
    return Result<void>::Success();
}

Result<void> TerrainDeleteTool::DeleteSelected(TerrainToolTarget& target,
                                               TerrainToolTransaction& transaction) noexcept {
    TerrainSelection* selection = target.Selection();
    if (selection == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto copied = selection->SelectedComponents(components_); !copied) {
        return copied;
    }

    return transaction.Run(TerrainToolTransaction::Edit::CreateLambda(
        [&](TerrainChangeSink& sink) noexcept -> Result<void> {
            // 지우기 전에 기록한다. undo가 component를 먼저 되살리고 선택을 돌려놓는다.
            auto recorded = TerrainSelectionStep::Record(
                target.History(), target.GetWorld(), target.TerrainGuid(), components_.View(), {});
            if (!recorded) {
                return recorded;
            }

            selection->ClearComponents();
            return RemoveFound(target, sink);
        }));
}

Result<void> TerrainDeleteTool::Apply(TerrainToolTarget& target,
                                      TerrainToolTransaction& transaction,
                                      Span<const IntVec2> keys) noexcept {
    if (mode_ == Mode::Done) {
        return Result<void>::Success();
    }

    if (mode_ == Mode::Selection) {
        mode_ = Mode::Done;
        return DeleteSelected(target, transaction);
    }

    if (auto found = target.ComponentsAt(keys, components_); !found) {
        return found;
    }

    if (components_.IsEmpty()) {
        return Result<void>::Success();
    }

    return transaction.Run(TerrainToolTransaction::Edit::CreateLambda(
        [&](TerrainChangeSink& sink) noexcept { return RemoveFound(target, sink); }));
}

Result<void> TerrainDeleteTool::RemoveFound(TerrainToolTarget& target,
                                            TerrainChangeSink& sink) noexcept {
    const TerrainInfo* info = target.Info();
    keys_.Clear();
    for (const ObjectHandle component : components_) {
        const Optional<IntVec2> key =
            info != nullptr ? info->ComponentKey(component) : Optional<IntVec2>();
        if (!key) {
            continue;
        }

        if (auto added = keys_.TryPushBack(*key); !added) {
            return added;
        }
    }

    // 지우기 전에 기록한다. undo가 component를 먼저 되살리고 영역을 돌려놓는다.
    if (auto cleared = TerrainRegionStep::ClearTiles(target, keys_.View()); !cleared) {
        return cleared;
    }

    return RemoveTerrainComponents(target.GetWorld(), target.TerrainGuid(), components_.View(),
                                   sink);
}

Result<void> TerrainDeleteTool::End(TerrainToolTarget& target,
                                    TerrainToolTransaction& transaction) noexcept {
    (void)target;
    (void)transaction;
    return Result<void>::Success();
}

void TerrainDeleteTool::Cancel(TerrainToolTarget& target) noexcept {
    (void)target; // 선택도 Transaction에 들어 있다
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
