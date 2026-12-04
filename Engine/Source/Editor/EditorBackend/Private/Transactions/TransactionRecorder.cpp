#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionRecorder.h>

namespace rocks::editor {

void TransactionRecorder::OnBeforeEdit(const EditBatch& batch) noexcept {
    history_.RecordBefore(batch);
}

void TransactionRecorder::OnAfterEdit(const EditBatch& batch) noexcept {
    history_.ResolveAfter(batch);
}

void TransactionRecorder::OnEditCancelled(const EditBatch& batch) noexcept {
    if (batch.origin != EditOrigin::Undo) {
        history_.WithdrawEdit(batch);
    }
}

void TransactionRecorder::OnUndoApplied(const EditBatch& batch) noexcept {
    history_.CollectApplied(batch);
}

} // namespace rocks::editor
