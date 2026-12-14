#pragma once

#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::editor {

class GraphActionMenu;

// 노드 생성 메뉴 분류 나무의 행 원본이다(Docs/Design/NodeGraph 11.4.7절 GD-V49). 뿌리·자식은 메뉴의
// 분류 나무 마디(키 = 마디 번호, 뿌리 0)이고 행은 GraphActionMenuRow다. 메뉴가 쥐고, 메뉴보다 오래
// 살지 않는다.
class GraphActionMenuSource final : public ui::TableRowSource {
public:
    explicit GraphActionMenuSource(GraphActionMenu& menu) noexcept;

    uint32 RootCount() const noexcept override;
    uint64 RootKey(uint32 index) const noexcept override;
    uint32 ChildCount(uint64 parent) const noexcept override;
    uint64 ChildKey(uint64 parent, uint32 index) const noexcept override;
    Result<SharedPtr<ui::Element>> CreateRow(Allocator& allocator) noexcept override;
    Result<void> BindRow(ui::Element& row, ui::TableItem item) noexcept override;

private:
    GraphActionMenu& menu_;
};

} // namespace rocks::editor
