#include "FoliageCleanupRun.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../FoliageEditorLog.h"
#include "../Selection/FoliageSelectionStep.h"
#include "FoliageCellSwapStep.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<void> SwapFoliageCellsRecorded(editor::TransactionHistory& history, World& world,
                                      Array<FoliageCellSwap>&& swaps) noexcept {
    auto step = FoliageCellSwapStep::Make(world, Move(swaps));
    if (!step) {
        return Result<void>::Failure(step.Error());
    }

    if (auto reserved = history.ReserveStructural(); !reserved) {
        return reserved;
    }

    auto done = step.Value()->Apply(false);
    if (done) {
        done = history.RecordStructural(step.Value());
    }

    if (!done) {
        // 기록하지 못한 단계는 취소가 모르므로 여기서 되돌린다.
        (void)step.Value()->Apply(true);
        history.CancelReservation(1);
    }

    return done;
}

} // namespace

Result<void> RunFoliageCleanup(editor::TransactionHistory& history, World& world,
                               const SharedPtr<FoliageSelectionState>& state, StringView title,
                               FoliageCleanup&& cleanup) noexcept {
    if (cleanup.IsEmpty()) {
        return Result<void>::Success();
    }

    if (history.IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 여기서 거르지 않으면 맞바꾼 뒤에 Actor를 지우지 못하고, 취소도 같은 까닭으로 실패한다.
    if (auto settled = world.CheckSettle(); !settled) {
        return settled;
    }

    editor::TransactionScope scope(history, title);
    if (!scope.IsOpen()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    auto done = cleanup.swaps.IsEmpty()
                    ? Result<void>::Success()
                    : SwapFoliageCellsRecorded(history, world, Move(cleanup.swaps));
    if (done && !cleanup.emptyActors.IsEmpty()) {
        done = editor::DestroyActorsRecorded(history, world, cleanup.emptyActors.View());
    }

    if (done) {
        done = FoliageSelectionStep::Change(history, state, FoliageSelection());
    }

    if (!done) {
        if (auto canceled = scope.Cancel(); !canceled) {
            Log::Error(LogFoliageEditor, "A failed foliage cleanup could not be undone: {Error}",
                       ErrorCodeName(canceled.Error()));
        }
    }

    return done;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
