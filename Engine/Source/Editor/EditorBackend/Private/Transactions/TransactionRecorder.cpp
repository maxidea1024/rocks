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
    // origin Undo도 열린 편집 세기를 닫아야 한다 — 기록 철회는 WithdrawEdit가 거른다.
    history_.WithdrawEdit(batch);
}

void TransactionRecorder::OnUndoApplied(const EditBatch& batch) noexcept {
    history_.CollectApplied(batch);
}

} // namespace rocks::editor
