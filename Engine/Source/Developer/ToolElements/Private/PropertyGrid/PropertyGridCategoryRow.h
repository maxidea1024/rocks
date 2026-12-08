#pragma once

#include "PropertyGridRow.h"

namespace rocks::ui {

class ExpanderArrow;
class HorizontalStack;

// 범주 행이다(Docs/Design/UiToolkit 35.3절 — UE SDetailCategoryTableRow): Header 바탕, 펼침 화살표
// (왼쪽 2), 범주 이름(왼쪽 4, Bold, ForegroundHeader), 아래 여백 1. 행 어디든 왼쪽 누름·두 번
// 누름이면 펼침을 바꾼다(Shift는 그 범주와 모든 자손).
class PropertyGridCategoryRow final : public PropertyGridRow {
    ROCKS_UI_ELEMENT(PropertyGridCategoryRow, PropertyGridRow)

public:
    explicit PropertyGridCategoryRow(Allocator& allocator) noexcept;

    Result<void> Bind(PropertyGrid& grid, const PropertyGrid::Node& node,
                      const TableItem& item) noexcept override;
    void Unbind() noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

protected:
    ThemeSlot BackgroundSlot() const noexcept override;

private:
    SharedPtr<HorizontalStack> stack_;
    SharedPtr<ExpanderArrow> arrow_;
    SharedPtr<TextLabel> name_;
    bool expanded_ = false;
    // 행 아래 여백이다(묶을 때 격자 여백 묶음에서 — 측정·배치가 읽는다).
    float bottomPadding_ = 0;
};

} // namespace rocks::ui
