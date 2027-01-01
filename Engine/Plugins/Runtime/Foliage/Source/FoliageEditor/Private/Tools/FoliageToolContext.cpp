#include "FoliageToolContext.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Selection/FoliageSelectionStep.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>

namespace rocks {

namespace {

constexpr StringView FoliageSelectTitle = "Select Foliage";

} // namespace

FoliageToolContext::FoliageToolContext(Parts&& parts) noexcept
    : world(*parts.world), history(*parts.history), selection(Move(parts.selection)),
      sources(*parts.sources), prompter(*parts.prompter), canEditLevel(Move(parts.canEditLevel)),
      notify(Move(parts.notify)), gridSize(parts.gridSize), seed(parts.seed), sink(history, world),
      search(world), types(world, *parts.sources) {
}

void FoliageToolContext::Notify(FoliageEditNoticeKind kind, usize count) const noexcept {
    (void)notify.ExecuteIfBound({.kind = kind, .count = count});
}

void FoliageToolContext::Fail(StringView what, ErrorCode error) const noexcept {
    Log::Warning(LogFoliageEditor, "Foliage could not be {What}: {Error}", what,
                 ErrorCodeName(error));
    Notify(FoliageEditNoticeKind::EditFailed);
}

bool FoliageToolContext::BeginEdit(StringView title) noexcept {
    sink.SetLevelEditable(CanEditLevel());
    auto begun = sink.Begin(title);
    if (!begun) {
        Fail("edited", begun.Error());
    }

    return begun.IsOk();
}

bool FoliageToolContext::CanEditLevel() const noexcept {
    return canEditLevel.IsBound() && canEditLevel.Execute();
}

bool FoliageToolContext::Select(FoliageSelection next) noexcept {
    if (next == selection->current) {
        return true;
    }

    editor::TransactionScope scope(history, FoliageSelectTitle);
    auto changed = FoliageSelectionStep::Change(history, selection, Move(next));
    if (!changed) {
        Fail("selected", changed.Error());
    }

    return changed.IsOk();
}

uint64 FoliageToolContext::TakeSeed() noexcept {
    return MixHash(seed++);
}

void FoliageToolContext::NotifyUnusableTypes() const noexcept {
    Notify(!types.HasEnabled() ? FoliageEditNoticeKind::NoTypes
           : types.IsWaiting() ? FoliageEditNoticeKind::TypesNotReady
                               : FoliageEditNoticeKind::TypesBroken);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
