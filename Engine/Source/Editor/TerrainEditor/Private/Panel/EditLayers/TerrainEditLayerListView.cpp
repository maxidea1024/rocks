// Edit Layers의 목록(Docs/Design/Terrain 8.11.3절): 줄 맞추기, 이름 고치기의 시작.
#include "TerrainEditLayerListView.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../EditLayers/TerrainEditLayerEntry.h"
#include "../../EditLayers/TerrainEditLayerList.h"
#include "../../Mode/TerrainEditMode.h"
#include "../../TerrainEditorLog.h"
#include "TerrainEditLayerCommands.h"
#include "TerrainEditLayerMenu.h"
#include "TerrainEditLayerRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>

namespace rocks {

TerrainEditLayerListView::TerrainEditLayerListView(
    Allocator& allocator, SharedPtr<TerrainEditLayerCommands> commands) noexcept
    : TerrainLayerListFrame(allocator), allocator_(allocator), commands_(Move(commands)) {
}

TerrainEditLayerListView::~TerrainEditLayerListView() noexcept = default;

// --- 줄

SharedPtr<TerrainEditLayerRow> TerrainEditLayerListView::FindRow(const Guid& layer) const noexcept {
    for (const SharedPtr<TerrainEditLayerRow>& row : rows_) {
        if (row->Layer() == layer) {
            return row;
        }
    }

    return {};
}

Result<SharedPtr<TerrainEditLayerRow>>
TerrainEditLayerListView::MakeRow(const TerrainEditLayerEntry& entry) noexcept {
    auto row = SharedPtr<TerrainEditLayerRow>::TryMake(allocator_, allocator_, *this, commands_,
                                                       entry.layer);
    auto made = row ? row.Value()->Initialize(entry) : Result<void>::Failure(row.Error());
    return made ? Move(row) : Result<SharedPtr<TerrainEditLayerRow>>::Failure(made.Error());
}

Result<void>
TerrainEditLayerListView::CollectRows(Array<SharedPtr<TerrainEditLayerRow>>& out) noexcept {
    TerrainEditMode* mode = commands_->Mode();
    if (mode == nullptr) {
        return Result<void>::Success();
    }

    for (const TerrainEditLayerEntry& entry : mode->EditLayerList().Entries()) {
        SharedPtr<TerrainEditLayerRow> row = FindRow(entry.layer);
        if (!row) {
            auto made = MakeRow(entry);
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

void TerrainEditLayerListView::Sync() noexcept {
    if (!IsInitialized()) {
        return;
    }

    Array<SharedPtr<TerrainEditLayerRow>> rows(TerrainAllocator());
    const Result<void> collected = CollectRows(rows);
    const Result<void> shown = ShowRows(rows_, Move(rows));
    if (!collected || !shown) {
        Log::Error(LogTerrainEditor, "The edit layer list could not be shown completely: {Error}",
                   ErrorCodeName(!collected ? collected.Error() : shown.Error()));
    }

    if (WaitsForRename()) {
        ScheduleRename();
    } else {
        // 기다리던 layer가 사라졌다. undo로 돌아와도 고치기를 시작하지 않는다.
        commands_->ForgetRename();
    }
}

// --- 이름 고치기

bool TerrainEditLayerListView::WaitsForRename() const noexcept {
    const Guid& renamed = commands_->PendingRename();
    return !(renamed == Guid{}) && FindRow(renamed);
}

void TerrainEditLayerListView::StartRename() noexcept {
    const SharedPtr<TerrainEditLayerRow> row = FindRow(commands_->PendingRename());
    commands_->ForgetRename();
    if (row) {
        row->BeginRename();
    }
}

void TerrainEditLayerListView::ForgetRename() noexcept {
    commands_->ForgetRename();
}

// --- 메뉴

void TerrainEditLayerListView::OpenMenu(const Guid& layer, const ui::PointerEvent& event) noexcept {
    menuLayer_ = layer;
    OpenMenuAt(event);
}

Result<SharedPtr<ui::Element>> TerrainEditLayerListView::MakeMenu() noexcept {
    return MakeTerrainEditLayerMenu(allocator_, *this);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
