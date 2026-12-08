#pragma once

#include <EditorBackend/Selection/SelectionSet.h>

namespace rocks::editor {

// 범위 안의 선택 변경을 범위 끝에 한 번 알린다(18.4절 — UE FScopedClearNewPendingChange·
// NotifyPendingChanges). 겹치면 가장 바깥 범위 끝에서 한 번이다.
//
// 사용 예(박스 선택 — 여러 번 바꾸고 한 번 알림):
//   SelectionBatch batch(document.Selection());
//   (void)document.Selection().Apply({SelectionMode::Clear, {}});
//   (void)document.Selection().Apply({SelectionMode::Add, hits});
class SelectionBatch {
public:
    explicit SelectionBatch(SelectionSet& selection) noexcept : selection_(selection) {
        selection_.BeginBatch();
    }

    ~SelectionBatch() {
        selection_.EndBatch();
    }

    SelectionBatch(const SelectionBatch&) = delete;
    SelectionBatch& operator=(const SelectionBatch&) = delete;

private:
    SelectionSet& selection_;
};

} // namespace rocks::editor
