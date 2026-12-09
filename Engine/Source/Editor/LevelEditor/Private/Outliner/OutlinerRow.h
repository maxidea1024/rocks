#pragma once

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {
class ExpanderArrow;
class TextLabel;
} // namespace rocks::ui

namespace rocks::editor {

class OutlinerView;

// 행 높이다(UE SSceneOutliner 행 — 트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다).
inline constexpr float OutlinerRowHeight = 22.0f;

// Outliner 트리 행이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD63 — 견본 OutlinerRow
// 이전, UE SSceneOutlinerTreeRow). 칸은 열 머리의 열 배치(HeaderRow::ColumnLayout)를 따른다:
// [들여쓰기 + 펼침 화살표 + 이름] [형식]. 화살표는 단추라 누름이 선택으로 가지 않는다. 목록이 행을
// 다시 쓰므로 Bind가 항목마다 칸을 바꾼다. 이름 편집은 ST9a4다.
class OutlinerRow final : public ui::Element {
    ROCKS_UI_ELEMENT(OutlinerRow, ui::Element)

public:
    OutlinerRow(Allocator& allocator, OutlinerView& view) noexcept;
    ~OutlinerRow() noexcept override;

    // 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // 항목 item의 칸으로 바꾼다(모델은 본체에서 읽는다). 오류: Initialize 전·모르는 키 NotReady,
    // 셰이핑 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;
    uint64 Key() const noexcept;
    // 지금 보이는 이름·형식 글이다(self-test).
    ui::TextLabel* Label() const noexcept;
    ui::TextLabel* Type() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Allocator& allocator_;
    OutlinerView& view_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::TextLabel> label_;
    SharedPtr<ui::TextLabel> type_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
