#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ColorBlock;
class ExpanderArrow;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class GraphActionTree;

// 노드 메뉴와 팔레트가 함께 쓰는 행이다(Docs/Design/NodeGraph 11.4.13절 GD-V104 — UE
// SGraphActionMenu 행). 들여쓰기, 펼침 화살표, 색 칸(호스트가 색을 준 항목만), 분류나 항목
// 이름(검색어 일치 강조), 오른쪽 끝의 키 글자(팔레트만)다. 분류는 굵은 글자다. 폭이 모자라면 이름을
// 줄이고, 줄인 이름은 툴팁 첫 줄에 다 보인다. 고른 행 바탕은 목록이 그린다.
class GraphActionTreeRow final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphActionTreeRow, ui::Element)

public:
    // actions는 행보다 오래 산다.
    GraphActionTreeRow(Allocator& allocator, GraphActionTree& actions) noexcept;
    ~GraphActionTreeRow() noexcept override;

    // 부품을 만든다. 오류: 할당 실패, 셰이핑 오류, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // item(마디 키)을 보인다. 오류: Initialize 전 NotReady, 셰이핑·툴팁 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;

    // 보이는 마디의 키다.
    uint64 Key() const noexcept {
        return key_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 이름이 줄었는지에 맞춰 툴팁을 단다(줄지 않았고 설명도 없으면 뗀다).
    Result<void> UpdateToolTip(bool shortened) noexcept;

    Allocator& allocator_;
    GraphActionTree& actions_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::ColorBlock> swatch_;
    SharedPtr<ui::TextLabel> name_;
    // 오른쪽 끝의 키 글자다(없으면 접는다).
    SharedPtr<ui::TextLabel> shortcut_;
    uint64 key_ = 0;
    bool shortened_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
