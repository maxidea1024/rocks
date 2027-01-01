#pragma once

#include <Core/Memory/SharedPtr.h>
#include <EditorFramework/DragDrop/EditorDropHint.h>
#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {
class ExpanderArrow;
class Frame;
class InlineEditableText;
class TextLabel;
} // namespace rocks::ui

namespace rocks::editor {

class OutlinerView;
class OutlinerVisibilityCell;

// 행 높이다(UE SSceneOutliner 행 — 트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다).
inline constexpr float OutlinerRowHeight = 22.0f;

// Outliner 트리 행이다(Docs/Design/RocksStrata/24-LevelOutliner.ko.md STD63·세부 11 — 견본
// OutlinerRow 이전, UE SSceneOutlinerTreeRow). 칸은 열 머리의 열 배치(HeaderRow::ColumnLayout)를
// 따른다: [보이기 눈] [들여쓰기 + 펼침 화살표 + 아이콘 + 이름] [형식]. 눈(44.4.2절 4)과 화살표는
// 단추라 누름이 선택으로 가지 않는다. 아이콘은 Actor 클래스 아이콘이다(UE SActorTreeLabel —
// 41장 41.4절 2). 이름은 InlineEditableText다(고른 행 하나를 다시 누르거나 본체가 F2·메뉴로 연다 —
// 검사·확정은 본체). World 줄(키 OutlinerWorldItemKey)은 World 아이콘과 편집 없는 글자 "{Level}
// (Editor)"·툴팁이다 (UE SWorldTreeLabel). 폴더 줄은 열린·닫힌 폴더 아이콘과 편집할 수 있는
// 이름이다(46.5절). 끄는 것을 놓을 곳이다(판정은 본체, 표시는 hint_). 목록이 행을 다시 쓰므로
// Bind가 항목마다 칸을 바꾸고, 다른 항목에 다시 묶이면 편집·다시 누름 예약·놓기 표시를 버린다.
class OutlinerRow final : public ui::Element {
    ROCKS_UI_ELEMENT(OutlinerRow, ui::Element)

public:
    OutlinerRow(Allocator& allocator, OutlinerView& view) noexcept;
    ~OutlinerRow() noexcept override;

    // 칸을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;
    // 항목 item의 칸으로 바꾼다(모델은 본체에서 읽는다). 편집 중인 이름은 덮지 않는다. 오류:
    // Initialize 전·모르는 키 NotReady, 셰이핑 오류(Warning을 남긴다).
    Result<void> Bind(ui::TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;
    // 묶인 폴더가 현재 폴더인지 다시 읽어 표시를 맞춘다(현재 폴더만 바뀌면 목록이 행을 다시 묶지
    // 않는다 — 본체).
    void UpdateCurrentMark() noexcept;
    uint64 Key() const noexcept;
    // 이름 칸(편집 — 본체 F2·self-test), World 줄 이름 글, 현재 폴더 표시 글, 형식 글, 아이콘
    // 칸이다.
    ui::InlineEditableText* Label() const noexcept;
    ui::TextLabel* WorldLabel() const noexcept;
    ui::TextLabel* CurrentMark() const noexcept;
    ui::TextLabel* Type() const noexcept;
    ui::Frame* Icon() const noexcept;
    // 보이기 눈 칸이다(숨김이 바뀌면 본체가 다시 그리게 한다).
    OutlinerVisibilityCell* VisibilityCell() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    Result<void> OnPaintOverlay(ui::PaintList& list, int32 layer) const noexcept override;
    void ApplyStyles(const ui::UiHostServices& host) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;

private:
    // 다시 누름으로 이름 편집을 열 수 있는지다(이 행만 골랐고 이름을 바꿀 수 있다 — UE
    // SInlineEditableTextBlock IsSelected·IsReadOnly).
    bool CanStartRename() const noexcept;
    // World 줄 이름·툴팁을 묶는다(Bind의 World 갈래).
    Result<void> BindWorld() noexcept;
    // 레벨 스크립트 줄 이름·툴팁을 묶는다(World 줄과 같은 레이블).
    Result<void> BindLevelScript() noexcept;
    // 현재 폴더면 이름 뒤 표시와 툴팁, 이름 색을 묶고 아니면 되돌린다(Bind의 폴더·Actor 갈래).
    Result<void> BindCurrentMark(bool current) noexcept;
    // 이름 칸의 툴팁이다: 현재 폴더면 이름과 설명, 아니면 잘렸을 때만 전체 이름(편집 중이면
    // NotFound).
    Result<SharedPtr<ui::Element>> MakeLabelToolTip() noexcept;
    // 이름 칸(과 현재 폴더 표시)을 x에서 width 안에 놓는다.
    Result<void> ArrangeLabel(const ui::Geometry& geometry, float x, float width) noexcept;
    // 눈 칸에 고름·올림을 알린다.
    void UpdateVisibilityCell() noexcept;

    Allocator& allocator_;
    OutlinerView& view_;
    SharedPtr<OutlinerVisibilityCell> visibility_;
    SharedPtr<ui::ExpanderArrow> expander_;
    SharedPtr<ui::Frame> icon_;
    SharedPtr<ui::InlineEditableText> label_;
    SharedPtr<ui::TextLabel> worldLabel_;
    SharedPtr<ui::TextLabel> current_;
    SharedPtr<ui::TextLabel> type_;
    EditorDropHint hint_;
    ui::TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    // 묶인 항목이 현재 폴더다(편집하는 동안은 표시를 감추므로 따로 갖는다).
    bool isCurrent_ = false;
    bool bound_ = false;
    bool initialized_ = false;
};

} // namespace rocks::editor
