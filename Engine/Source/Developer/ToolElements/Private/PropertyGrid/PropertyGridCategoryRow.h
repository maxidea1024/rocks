#pragma once

#include "PropertyGridRow.h"

namespace rocks::ui {

class ExpanderArrow;
class HorizontalStack;

// 범주 행이다(Docs/Design/UiToolkit 35.3절 — UE SDetailCategoryTableRow): Header 바탕, 펼침 화살표
// (왼쪽 2), 범주 이름(왼쪽 4, Bold, ForegroundHeader), 원본이 준 머리 내용(이름과 폭 반씩), 아래
// 여백 1. 행 어디든 왼쪽 누름·두 번 누름이면 펼침을 바꾼다(Shift는 그 범주와 모든 자손).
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
    // 머리 내용은 폭의 반이라 끌기는 머리 내용에 넘긴다. 줄 어디에 놓아도 머리 내용이 받는다.
    DragOverReply OnDragOver(const DragEvent& event) noexcept override;
    void OnDragLeave(const DragEvent& event) noexcept override;
    bool OnDrop(const DragEvent& event) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

protected:
    ThemeSlot BackgroundSlot() const noexcept override;
    // 언어가 바뀌면(또는 처음 측정되면) 범주 이름을 먼저 다시 풀고 검색 강조를 다시 건다 — 강조
    // 구간은 보이는 글자의 byte 위치라 다시 셰이핑되면 사라진다(Docs/Design/Localization 6.2절
    // "LZ5a3 구현 규칙").
    void ApplyTextContext(const UiHostServices& host) noexcept override;

private:
    // 검색 강조를 범주 이름에 건다(강조할 행일 때만 — host가 없으면 붙은 뒤 ApplyTextContext가
    // 다시 건다).
    Result<void> ApplyNameHighlight(const UiHostServices* host) noexcept;

    SharedPtr<HorizontalStack> stack_;
    SharedPtr<ExpanderArrow> arrow_;
    SharedPtr<TextLabel> name_;
    // 원본이 준 머리 내용이다(없으면 null).
    SharedPtr<Element> header_;
    bool expanded_ = false;
    // 검색에 맞아 이름을 강조할 행이다.
    bool highlightName_ = false;
    // 행 아래 여백이다(묶을 때 격자 여백 묶음에서 — 측정·배치가 읽는다).
    float bottomPadding_ = 0;
};

} // namespace rocks::ui
