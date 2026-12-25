#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class ExpanderArrow;
class TextLabel;

} // namespace rocks::ui

namespace rocks::editor {

class GraphFindTree;

// 찾은 결과의 줄이다(Docs/Design/NodeGraph 11.4.14절 GD-V115 — UE SFindInMaterial 행): 들여쓰기,
// 펼침 화살표, 아이콘(핀은 핀 색), 이름, 오른쪽 끝의 핀 값이나 노드 말풍선 글이다. 검색어와 맞는
// 부분을 강조한다. 폭이 모자라면 두 글을 줄이고, 툴팁은 늘 온 글이다. 고른 행 바탕은 목록이
// 그린다.
class GraphFindRow final : public ui::Element {
    ROCKS_UI_ELEMENT(GraphFindRow, ui::Element)

public:
    // tree는 행보다 오래 산다.
    GraphFindRow(Allocator& allocator, GraphFindTree& tree) noexcept;
    ~GraphFindRow() noexcept override;

    // 부품을 만든다. 오류: 할당 실패, 셰이핑 오류, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // item의 결과를 보인다. 오류: Initialize 전 NotReady, 모르는 키 NotFound, 셰이핑·툴팁
    // 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;

    // 이름과 오른쪽 글의 레이블이다(시험·진단, Initialize 전이면 null).
    const ui::TextLabel* NameLabel() const noexcept {
        return name_.Get();
    }

    const ui::TextLabel* DetailLabel() const noexcept {
        return detail_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;

private:
    Result<void> BindEntry(uint64 key) noexcept;
    // label을 묶고 검색어와 맞는 부분을 강조한다.
    Result<void> BindHighlighted(ui::TextLabel& label, const Text& text) noexcept;

    Allocator& allocator_;
    GraphFindTree& tree_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::TextLabel> name_;
    // 핀 값이나 노드 말풍선 글이다(없으면 접는다).
    SharedPtr<ui::TextLabel> detail_;
    ui::StyleBrush icon_;
    Vec2 iconSize_{};
    // 그림의 왼쪽 위다(이 요소 좌표).
    Vec2 iconAt_{};
    bool initialized_ = false;
};

} // namespace rocks::editor
