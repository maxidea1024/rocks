#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class ComponentTreeView;

// 컴포넌트 트리의 행 원본이다(Docs/Design/RocksStrata 47.4절). 키는 모델 항목 키이고 뿌리는 Actor
// 행 하나다. 행은 ComponentTreeRow다.
class ComponentTreeRowSource final : public ui::TableRowSource {
public:
    explicit ComponentTreeRowSource(ComponentTreeView& view) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;
    void SetRowSelected(ui::Element& row, ui::TableItem item, bool selected) noexcept override;

private:
    ComponentTreeView& view_;
};

} // namespace rocks::editor
