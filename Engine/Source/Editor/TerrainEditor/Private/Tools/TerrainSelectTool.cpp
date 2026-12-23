// component 고르기 도구(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainSelectTool.h"
#include "TerrainSelectionStep.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainSelection.h>
#include <TerrainTools/World/TerrainComponentOps.h>

namespace rocks {

StringView TerrainSelectTool::TransactionTitle() const noexcept {
    return "Terrain Editing: Select";
}

Optional<TerrainToolHit> TerrainSelectTool::Locate(TerrainToolTarget& target,
                                                   const Ray<double>& ray) noexcept {
    return target.HitSurface(ray);
}

Result<void> TerrainSelectTool::Begin(TerrainToolTarget& target,
                                      const TerrainToolHit& hit) noexcept {
    const TerrainInfo* info = target.Info();
    const TerrainSelection* selection = target.Selection();
    if (info == nullptr || selection == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto copied = selection->SelectedComponents(before_); !copied) {
        return copied;
    }

    const IntRect cell = TerrainComponentBrushKeys(hit.position, info->ComponentSizeQuads(), 1);
    isRemoving_ = selection->IsComponentSelected(info->FindComponent(cell.min));
    return Result<void>::Success();
}

Result<void> TerrainSelectTool::Apply(TerrainToolTarget& target,
                                      TerrainToolTransaction& transaction,
                                      Span<const IntVec2> keys) noexcept {
    TerrainSelection* selection = target.Selection();
    if (selection == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto found = target.ComponentsAt(keys, found_); !found) {
        return found;
    }

    bool isChanging = false;
    for (const ObjectHandle component : found_) {
        isChanging = isChanging || selection->IsComponentSelected(component) == isRemoving_;
    }

    if (!isChanging) {
        return Result<void>::Success();
    }

    if (auto opened = transaction.Open(); !opened) {
        return opened;
    }

    if (isRemoving_) {
        selection->RemoveComponents(found_.View());
        return Result<void>::Success();
    }

    return selection->AddComponents(found_.View());
}

Result<void> TerrainSelectTool::End(TerrainToolTarget& target,
                                    TerrainToolTransaction& transaction) noexcept {
    const TerrainSelection* selection = target.Selection();
    if (!transaction.IsOpen() || selection == nullptr) {
        return Result<void>::Success();
    }

    if (auto copied = selection->SelectedComponents(found_); !copied) {
        return copied;
    }

    return TerrainSelectionStep::Record(target.History(), target.GetWorld(), target.TerrainGuid(),
                                        before_.View(), found_.View());
}

Result<void> TerrainSelectTool::Clear(TerrainToolTarget& target) noexcept {
    TerrainSelection* selection = target.Selection();
    if (selection == nullptr || selection->ComponentCount() == 0) {
        return Result<void>::Success();
    }

    Array<ObjectHandle> before(TerrainAllocator());
    if (auto copied = selection->SelectedComponents(before); !copied) {
        return copied;
    }

    TerrainToolTransaction transaction(target, "Clearing Selection");
    if (auto opened = transaction.Open(); !opened) {
        return opened;
    }

    // 기록한 뒤에 비운다. 기록하지 못하면 선택이 그대로다.
    auto cleared = TerrainSelectionStep::Record(target.History(), target.GetWorld(),
                                                target.TerrainGuid(), before.View(), {});
    if (cleared) {
        cleared = selection->SetComponents({});
    }

    if (!cleared) {
        transaction.Cancel();
        return cleared;
    }

    transaction.Close();
    return Result<void>::Success();
}

void TerrainSelectTool::Cancel(TerrainToolTarget& target) noexcept {
    TerrainSelection* selection = target.Selection();
    if (selection == nullptr) {
        return;
    }

    if (auto restored = selection->SetComponents(before_.View()); !restored) {
        Log::Error(LogTerrainEditor, "The component selection could not be restored: {Error}",
                   ErrorCodeName(restored.Error()));
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
