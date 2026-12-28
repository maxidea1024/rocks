// 스크립트 brush의 목록(Docs/Design/Terrain 18.10.2절): 줄 맞추기, 줄의 메뉴.
#include "TerrainScriptBrushListView.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../Mode/TerrainEditMode.h"
#include "../../ScriptBrush/TerrainScriptBrushEntry.h"
#include "../../ScriptBrush/TerrainScriptBrushList.h"
#include "../../TerrainEditorLog.h"
#include "TerrainScriptBrushCommands.h"
#include "TerrainScriptBrushMenu.h"
#include "TerrainScriptBrushRow.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <UiCore/PointerEvent.h>

namespace rocks {

TerrainScriptBrushListView::TerrainScriptBrushListView(
    Allocator& allocator, SharedPtr<TerrainScriptBrushCommands> commands) noexcept
    : TerrainLayerListFrame(allocator), allocator_(allocator), commands_(Move(commands)) {
}

TerrainScriptBrushListView::~TerrainScriptBrushListView() noexcept = default;

Result<SharedPtr<TerrainScriptBrushRow>>
TerrainScriptBrushListView::FindOrMakeRow(const TerrainScriptBrushEntry& entry) noexcept {
    using Made = Result<SharedPtr<TerrainScriptBrushRow>>;
    for (const SharedPtr<TerrainScriptBrushRow>& row : rows_) {
        if (row->Brush() == entry.brush) {
            return Made::Success(row);
        }
    }

    auto row = SharedPtr<TerrainScriptBrushRow>::TryMake(allocator_, allocator_, *this, commands_,
                                                         entry.brush);
    auto made = row ? row.Value()->Initialize() : Result<void>::Failure(row.Error());
    return made ? Move(row) : Made::Failure(made.Error());
}

Result<void>
TerrainScriptBrushListView::CollectRows(Array<SharedPtr<TerrainScriptBrushRow>>& out) noexcept {
    TerrainEditMode* const mode = commands_->Mode();
    if (mode == nullptr) {
        return Result<void>::Success();
    }

    for (const TerrainScriptBrushEntry& entry : mode->ScriptBrushList().Entries()) {
        auto row = FindOrMakeRow(entry);
        auto kept = row ? row.Value()->Sync(entry) : Result<void>::Failure(row.Error());
        if (kept) {
            kept = out.TryPushBack(Move(row.Value()));
        }

        if (!kept) {
            return kept;
        }
    }

    return Result<void>::Success();
}

void TerrainScriptBrushListView::Sync() noexcept {
    if (!IsInitialized()) {
        return;
    }

    Array<SharedPtr<TerrainScriptBrushRow>> rows(TerrainAllocator());
    const Result<void> collected = CollectRows(rows);
    const Result<void> shown = ShowRows(rows_, Move(rows));
    if (!collected || !shown) {
        Log::Error(LogTerrainEditor, "The script brush list could not be shown completely: {Error}",
                   ErrorCodeName(!collected ? collected.Error() : shown.Error()));
    }
}

void TerrainScriptBrushListView::OpenMenu(ObjectHandle brush,
                                          const ui::PointerEvent& event) noexcept {
    menuBrush_ = brush;
    OpenMenuAt(event);
}

Result<SharedPtr<ui::Element>> TerrainScriptBrushListView::MakeMenu() noexcept {
    return MakeTerrainScriptBrushMenu(allocator_, *this);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
