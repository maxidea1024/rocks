#include "FoliageSelectionStep.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"

#include <Base/InitializerList.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/ObjectRemapTable.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

namespace rocks {

namespace {

Result<void> RecordFoliageSelection(editor::TransactionHistory& history,
                                    const SharedPtr<FoliageSelectionState>& state,
                                    const FoliageSelection& next) noexcept {
    auto made =
        UniquePtr<FoliageSelectionStep>::TryMake(FoliageAllocator(), state, state->current, next);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto reserved = history.ReserveStructural(); !reserved) {
        return reserved;
    }

    UniquePtr<editor::StructuralStep> step = Move(made.Value());
    auto recorded = history.RecordStructural(step);
    if (!recorded) {
        history.CancelReservation(1);
    }

    return recorded;
}

// 바뀐 것이 있으면 참이다. 없으면 selection을 그대로 둔다.
Result<bool> RemapFoliageSelection(const editor::ObjectRemapTable& table,
                                   FoliageSelection& selection) noexcept {
    Array<FoliageInstanceKey> keys(FoliageAllocator());
    if (auto reserved = keys.TryReserve(selection.Count()); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }

    bool isChanged = false;
    for (const FoliageInstanceKey& key : selection.Keys()) {
        FoliageInstanceKey mapped = key;
        mapped.cell = table.Map(key.cell);
        isChanged = isChanged || mapped.cell != key.cell;
        if (!mapped.cell.IsNull()) {
            (void)keys.TryPushBack(mapped);
        }
    }

    if (isChanged) {
        auto remapped = FoliageSelection::Make(keys.View());
        if (!remapped) {
            return Result<bool>::Failure(remapped.Error());
        }

        selection = Move(remapped.Value());
    }

    return Result<bool>::Success(isChanged);
}

} // namespace

FoliageSelectionStep::FoliageSelectionStep(SharedPtr<FoliageSelectionState> state,
                                           FoliageSelection before, FoliageSelection after) noexcept
    : state_(Move(state)), before_(Move(before)), after_(Move(after)) {
}

Result<void> FoliageSelectionStep::Change(editor::TransactionHistory& history,
                                          const SharedPtr<FoliageSelectionState>& state,
                                          FoliageSelection next) noexcept {
    if (state->current == next) {
        return Result<void>::Success();
    }

    auto recorded = RecordFoliageSelection(history, state, next);
    if (!recorded) {
        Log::Error(LogFoliageEditor, "The foliage selection could not be recorded: {Error}",
                   ErrorCodeName(recorded.Error()));
        return recorded;
    }

    state->current = Move(next);
    ++state->revision;
    return recorded;
}

Result<void> FoliageSelectionStep::CheckApply() const noexcept {
    return Result<void>::Success();
}

Result<void> FoliageSelectionStep::Apply(bool toRedoSide) noexcept {
    hasChanged_ = false;
    if (isUndone_ == toRedoSide) {
        return Result<void>::Success();
    }

    isUndone_ = toRedoSide;
    const FoliageSelection& target = toRedoSide ? before_ : after_;
    if (!(state_->current == target)) {
        state_->current = target;
        ++state_->revision;
        hasChanged_ = true;
    }

    return Result<void>::Success();
}

usize FoliageSelectionStep::AppendChanged(Array<ObjectHandle>&,
                                          Array<ObjectHandle>&) const noexcept {
    return hasChanged_ ? 1 : 0;
}

bool FoliageSelectionStep::Covers(ObjectHandle) const noexcept {
    return false;
}

Result<bool> FoliageSelectionStep::RemapObjects(const editor::ObjectRemapTable& table) noexcept {
    bool isChanged = false;
    for (FoliageSelection* const side : {&before_, &after_}) {
        auto remapped = RemapFoliageSelection(table, *side);
        if (!remapped) {
            return remapped;
        }

        isChanged = isChanged || remapped.Value();
    }

    return Result<bool>::Success(isChanged);
}

usize FoliageSelectionStep::SnapshotBytes() const noexcept {
    return (before_.Count() + after_.Count()) * sizeof(FoliageInstanceKey);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
