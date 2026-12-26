// Target Layers의 목록(Docs/Design/Terrain 8.10.5절): 줄 맞추기, 이름 고치기의 시작, 메뉴의 자리.
#include "TerrainLayerListView.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Layers/TerrainLayerEntry.h"
#include "../../Layers/TerrainLayerList.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../TerrainEditorLog.h"
#include "TerrainLayerCommands.h"
#include "TerrainLayerMenu.h"
#include "TerrainLayerRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Inspector/InspectorAssetEntryBox.h>

namespace rocks {

TerrainLayerListView::TerrainLayerListView(Allocator& allocator,
                                           SharedPtr<TerrainLayerCommands> commands,
                                           TerrainLayerTarget target) noexcept
    : TerrainLayerListFrame(allocator), allocator_(allocator), commands_(Move(commands)),
      target_(target) {
}

TerrainLayerListView::~TerrainLayerListView() noexcept = default;

// --- 줄

SharedPtr<TerrainLayerRow> TerrainLayerListView::FindRow(Name layer) const noexcept {
    for (const SharedPtr<TerrainLayerRow>& row : rows_) {
        if (row->Layer() == layer) {
            return row;
        }
    }

    return {};
}

Result<SharedPtr<TerrainLayerRow>> TerrainLayerListView::MakeRow(Name layer) noexcept {
    auto row = SharedPtr<TerrainLayerRow>::TryMake(allocator_, allocator_, *this, commands_,
                                                   target_, layer);
    auto made = row ? row.Value()->Initialize() : Result<void>::Failure(row.Error());
    return made ? Move(row) : Result<SharedPtr<TerrainLayerRow>>::Failure(made.Error());
}

Result<void> TerrainLayerListView::CollectRows(Array<SharedPtr<TerrainLayerRow>>& out) noexcept {
    if (target_ != TerrainLayerTarget::Weight) {
        SharedPtr<TerrainLayerRow> only = FindRow({});
        if (!only) {
            auto made = MakeRow({});
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            only = made.Value();
        }

        return out.TryPushBack(Move(only));
    }

    TerrainEditMode* mode = commands_->Mode();
    if (mode == nullptr) {
        return Result<void>::Success();
    }

    for (const TerrainLayerEntry& entry : mode->LayerList().Entries()) {
        if (!entry.isShown) {
            continue;
        }

        SharedPtr<TerrainLayerRow> row = FindRow(entry.layer);
        if (!row) {
            auto made = MakeRow(entry.layer);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            row = made.Value();
        }

        if (auto synced = row->Sync(entry); !synced) {
            return synced;
        }

        if (auto added = out.TryPushBack(Move(row)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

void TerrainLayerListView::Sync() noexcept {
    if (!IsInitialized()) {
        return;
    }

    Array<SharedPtr<TerrainLayerRow>> rows(TerrainAllocator());
    const Result<void> collected = CollectRows(rows);
    const Result<void> shown = ShowRows(rows_, Move(rows));
    if (!collected || !shown) {
        Log::Error(LogTerrainEditor,
                   "The terrain layer list could not be shown completely: {Error}",
                   ErrorCodeName(!collected ? collected.Error() : shown.Error()));
    }

    const Name renamed = commands_->PendingRename();
    if (WaitsForRename()) {
        ScheduleRename();
    } else if (!renamed.IsNone() && commands_->Find(renamed) != nullptr) {
        // 걸러져 보이지 않는다. 나중에 보일 때 갑자기 고치기 시작하지 않게 잊는다.
        commands_->ForgetRename();
    }
}

// --- 이름 고치기

bool TerrainLayerListView::WaitsForRename() const noexcept {
    const Name renamed = commands_->PendingRename();
    return !renamed.IsNone() && FindRow(renamed);
}

void TerrainLayerListView::StartRename() noexcept {
    const SharedPtr<TerrainLayerRow> row = FindRow(commands_->PendingRename());
    commands_->ForgetRename();
    if (row && target_ == TerrainLayerTarget::Weight) {
        row->BeginRename();
    }
}

void TerrainLayerListView::ForgetRename() noexcept {
    commands_->ForgetRename();
}

// --- 메뉴

void TerrainLayerListView::OpenMenu(TerrainLayerTarget target, Name layer,
                                    const ui::PointerEvent& event) noexcept {
    menuTarget_ = target;
    menuLayer_ = layer;
    OpenMenuAt(event);
}

Result<SharedPtr<ui::Element>> TerrainLayerListView::MakeMenu() noexcept {
    return MakeTerrainLayerMenu(allocator_, *this);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
