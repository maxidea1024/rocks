#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class GraphActionMenu;

// 노드 생성 메뉴 분류 나무의 행이다(Docs/Design/NodeGraph 11.4.7절 GD-V49 — UE SGraphActionMenu
// 행): 들여쓰기 + 펼침 화살표 + 분류 조각 또는 항목 이름(검색어 일치 강조). 잎은 항목 tooltip을
// 단다. 고른 행 바탕은 목록이 그린다.
class GraphActionMenuRow final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphActionMenuRow, ui::Element)

public:
    // menu는 행보다 오래 산다(나무를 쥔 메뉴).
    GraphActionMenuRow(Allocator& allocator, GraphActionMenu& menu) noexcept;
    ~GraphActionMenuRow() noexcept override;

    // 부품을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // item(마디 키)을 보인다. 오류: Initialize 전 NotReady, 셰이핑·tooltip 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Allocator& allocator_;
    GraphActionMenu& menu_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::TextLabel> name_;
    bool initialized_ = false;
};

} // namespace rocks::editor
