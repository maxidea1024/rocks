#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class OutlinerView;

// Outliner 트리의 행 원본이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD64). 키는 모델
// 항목 키(entityGuid 해시)이고, 자식은 모델이 거르기·정렬한 순서다. 뿌리는 World 줄 하나(키
// OutlinerWorldItemKey — 41장 41.4절 1, 모델에 World 표지가 있을 때)이고 그 자식이 모델 뿌리
// Actor다. 행은 OutlinerRow다.
class OutlinerRowSource final : public ui::TableRowSource {
public:
    explicit OutlinerRowSource(OutlinerView& view) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    Result<void> AppendSelectionAncestors(Array<uint64>& keys) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    OutlinerView& view_;
};

} // namespace rocks::editor
