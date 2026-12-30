#pragma once

#include <EditorBackend/Selection/SelectionTypes.h>

namespace rocks::editor {

class SelectionSet;

// 선택 구독자다(Outliner 강조·Inspector 대상·viewport 외곽선 — 18.4절). 소유 스레드에서 바뀔 때마다
// 불린다(SelectionBatch 범위 안이면 범위 끝에 한 번). 발행 중 추가는 다음 발행부터, 제거는 즉시다.
// undo·redo 적용 중에도 불리므로 콜백 안의 기록부 연산은 Busy일 수 있다.
class SelectionListener {
public:
    virtual void OnSelectionChanged(const SelectionSet& selection,
                                    const SelectionEvent& event) noexcept = 0;

protected:
    ~SelectionListener() = default;
};

} // namespace rocks::editor
