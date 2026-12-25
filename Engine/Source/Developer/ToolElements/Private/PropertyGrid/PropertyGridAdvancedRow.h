#pragma once

#include "PropertyGridRow.h"

namespace rocks::ui {

class Frame;
class HorizontalStack;

// 고급 펼침 행이다(Docs/Design/UiToolkit 35.3절 — UE FDetailAdvancedDropdownNode): 화살표(caret —
// subdued) + "Advanced"(범주 글자 스타일), 높이 26, 툴팁 "Show Advanced"/"Hide Advanced". 행 어디든
// 누르면(또는 Enter·Space·←/→) 범주의 고급 항목을 펼치거나 접는다. 검색 중·"Show All Advanced
// Details"·고급만 가진 범주는 늘 펼침이고 눌러도 바뀌지 않는다(흐리게).
class PropertyGridAdvancedRow final : public PropertyGridRow {
    ROCKS_UI_ELEMENT(PropertyGridAdvancedRow, PropertyGridRow)

public:
    explicit PropertyGridAdvancedRow(Allocator& allocator) noexcept;

    Result<void> Bind(PropertyGrid& grid, const PropertyGrid::Node& node,
                      const TableItem& item) noexcept override;
    void Unbind() noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    // 키보드(Rocks 추가 — 35.5절): Enter·Space는 토글, 오른쪽은 펼침, 왼쪽은 접힘(접혀 있으면
    // 트리가 부모로 옮긴다). 강제로 펼친 행은 바꾸지 않는다.
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    NavigationBoundary OnNavigation(uint32 user, FocusDirection direction) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;
    // 강제로 펼친 행은 접지 못한다(동작이 없다).
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;
    // 범주 키다.
    uint64 CategoryKey() const noexcept;

private:
    SharedPtr<HorizontalStack> stack_;
    SharedPtr<Frame> arrow_;
    SharedPtr<TextLabel> label_;
    uint64 category_ = 0;
    bool expanded_ = false;
    bool forced_ = false;
};

} // namespace rocks::ui
