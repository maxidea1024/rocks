#pragma once

#include "ElementTreeEntry.h"

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {
class ExpanderArrow;
class TextLabel;
} // namespace rocks::ui

namespace rocks::editor {

class ElementTreeView;

// 행 높이다(트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다 — Outliner와 같다).
inline constexpr float ElementTreeRowHeight = 22.0f;

// 열 번호다(28.5절 7 — Element, Visibility, Desired Size, Position, Size).
enum class ElementTreeColumn : uint8 {
    Element,
    Visibility,
    DesiredSize,
    Position,
    Size,
    Count
};

// Element Tree 트리 행이다(28.5절 7 — UE SReflectorTreeWidgetItem). 칸은 본체 열 머리의 열 배치를
// 따른다: [들여쓰기 + 펼침 화살표 + 형식 이름] [보이기] [원하는 크기] [위치] [크기]. 화살표는 계층
// 선을 그린다. 목록이 행을 다시 쓰므로 Bind가 행마다 칸 글을 바꾼다. UI 스레드에서만 쓴다.
class ElementTreeRow final : public ui::Element {
    ROCKS_UI_ELEMENT(ElementTreeRow, ui::Element)

public:
    ElementTreeRow(Allocator& allocator, ElementTreeView& view) noexcept;
    ~ElementTreeRow() noexcept override;

    // 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // 항목 item(뜬 행 entry)의 칸으로 바꾼다. 오류: Initialize 전 NotReady, 셰이핑 오류(Warning).
    Result<void> Bind(ui::TableItem item, const ElementTreeEntry& entry) noexcept;
    void SetSelected(bool selected) noexcept;

    // 열의 글이다(self-test — 범위 밖이면 nullptr).
    ui::TextLabel* Cell(ElementTreeColumn column) const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    static constexpr usize CellCount = static_cast<usize>(ElementTreeColumn::Count);

    Allocator& allocator_;
    ElementTreeView& view_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::TextLabel> cells_[CellCount];
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
