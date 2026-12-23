// 도구 누름 하나의 Transaction(Docs/Design/Terrain 7.9.4절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"
#include "TerrainToolTarget.h"
#include "TerrainToolTransaction.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainEditor/TerrainEditorChangeSink.h>
#include <TerrainEditor/TerrainEditorMerge.h>

namespace rocks {

TerrainToolTransaction::TerrainToolTransaction(TerrainToolTarget& target, StringView title) noexcept
    : target_(target), title_(title) {
}

TerrainToolTransaction::~TerrainToolTransaction() = default;

Result<void> TerrainToolTransaction::Open() noexcept {
    if (scope_ != nullptr) {
        return Result<void>::Success();
    }

    editor::TransactionHistory& history = target_.History();
    if (!history.IsOpen()) {
        auto made =
            UniquePtr<editor::TransactionScope>::TryMake(TerrainAllocator(), history, title_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        if (made.Value()->IsOpen()) {
            scope_ = Move(made.Value());
            return Result<void>::Success();
        }
    }

    Log::Warning(LogTerrainEditor,
                 "\"{Title}\" cannot start because another edit is still in progress", title_);
    return Result<void>::Failure(ErrorCode::Busy);
}

Result<void> TerrainToolTransaction::Run(const Edit& edit) noexcept {
    if (auto opened = Open(); !opened) {
        return opened;
    }

    Result<void> edited = Result<void>::Success();
    {
        TerrainEditorChangeSink sink(target_.History(), target_.GetWorld());
        if (auto begun = sink.BeginOperation(); !begun) {
            return begun;
        }

        edited = edit.Execute(sink);
        sink.EndOperation();
    }

    if (edited) {
        ProcessMerge();
    }

    return edited;
}

void TerrainToolTransaction::Close() noexcept {
    scope_.Reset();
}

void TerrainToolTransaction::Cancel() noexcept {
    if (scope_ == nullptr) {
        return;
    }

    isCancelling_ = true;
    if (auto cancelled = scope_->Cancel(); !cancelled) {
        Log::Error(LogTerrainEditor, "\"{Title}\" could not be cancelled: {Error}", title_,
                   ErrorCodeName(cancelled.Error()));
    }

    isCancelling_ = false;
    scope_.Reset();
    ProcessMerge();
}

bool TerrainToolTransaction::IsTakenBy(uint64 canceledId) const noexcept {
    return scope_ != nullptr && !isCancelling_ && scope_->Id() == canceledId;
}

void TerrainToolTransaction::Abandon() noexcept {
    if (scope_ == nullptr) {
        return;
    }

    scope_->Abandon();
    scope_.Reset();
    ProcessMerge();
}

void TerrainToolTransaction::ProcessMerge() noexcept {
    if (TerrainEditorMerge* merge = target_.Merge()) {
        (void)merge->ProcessPending();
    }

    target_.InvalidateCandidates();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
