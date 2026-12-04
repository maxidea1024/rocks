#pragma once

#include <Object/EditObjects.h>

namespace rocks::editor {

class TransactionHistory;

// 편집 관찰자로서 열린 Transaction에 기록을 더하고 확정·철회한다(UE GUndo->SaveObject —
// Docs/Design/RocksStrata/15-Transactions.ko.md 15.4절). TransactionHistory가 소유하고 그 관찰자
// 목록에 건다. OnBeforeEdit가 잠정 기록을 만들고, 같은 편집(EditBatch::serial)의 OnAfterEdit가 쓰인
// 객체를 확정하고 나머지를 철회한다(Interactive는 Commit에서), OnEditCancelled는 전부 철회한다.
// 기록부 자신의 적용(undo·redo·Cancel) 중에는 OnUndoApplied로 객체별 결과를 받는다.
class ROCKS_EDITORBACKEND_API TransactionRecorder final : public EditObserver {
public:
    explicit TransactionRecorder(TransactionHistory& history) noexcept : history_(history) {
    }

    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;

private:
    TransactionHistory& history_;
};

} // namespace rocks::editor
