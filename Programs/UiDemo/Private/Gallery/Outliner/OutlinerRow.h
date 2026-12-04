#pragma once

#include "../GalleryParts.h"

#include <UiFramework/Layout/Frame.h>
#include <UiFramework/Lists/ExpanderArrow.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

class Button;
class InlineEditableText;
class TextShaper;

} // namespace rocks::ui

namespace rocks::ui::gallery {

class OutlinerView;

// 행 높이다(UE SSceneOutliner 행 — 트리 SetRowHeight와 행 ComputeDesiredSize가 같이 쓴다).
inline constexpr float OutlinerRowHeight = 22.0f;

// 견본 Outliner의 행이다(Docs/Design/UiToolkit 26.11절 — UE SSceneOutlinerTreeRow). 칸은 열 머리의
// 열 배치(HeaderRow::ColumnLayout)를 따라 놓는다: [보이기 눈] [들여쓰기 + 펼침 화살표 + 아이콘 +
// 제자리 이름 편집] [형식]. 눈·화살표는 단추라 누름이 선택으로 가지 않는다(26.10절). 이름 편집은
// 선택된 행을 다시 누르면 시작한다(InlineEditableText 선택 질의 — 행의 선택 표시). 목록이 행을
// 다시 쓰므로 Bind가 항목마다 칸을 바꾼다.
class OutlinerRow final : public Element {
    ROCKS_UI_ELEMENT(OutlinerRow, Element)

public:
    OutlinerRow(Allocator& allocator, OutlinerView& view) noexcept;
    ~OutlinerRow() noexcept override;

    // 칸을 만든다. 한 번만 부른다(AlreadyExists).
    Result<void> Initialize(GalleryContext& context, const SharedPtr<TextShaper>& shaper) noexcept;
    // 항목 item의 칸으로 바꾼다(모델·트리 상태는 본체에서 읽는다).
    Result<void> Bind(TableItem item) noexcept;
    void SetSelected(bool selected) noexcept;
    // 이 행만 선택돼 있는지다(UE IsSelectedExclusively — 여러 개를 고른 채 다시 누르면 이름 편집을
    // 예약하지 않는다, 26.8절).
    bool IsRowSelected() const noexcept;
    uint64 Key() const noexcept;

    // self-test 접근자다(26.14절).
    Button* EyeButton() const noexcept;
    // 펼침 화살표다(UiFramework ExpanderArrow — 31.6절).
    ExpanderArrow* Expander() const noexcept;
    // 화살표 가운데의 창 좌표다(배치 전이거나 자식이 없으면 비어 있다 — self-test).
    Optional<Vec2> ExpanderPoint() const noexcept;
    InlineEditableText* Label() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

private:
    Result<SharedPtr<Button>> MakeIconButton(const SharedPtr<Frame>& icon) noexcept;

    Allocator& allocator_;
    OutlinerView& view_;
    GalleryContext* context_ = nullptr;
    SharedPtr<Frame> eyeIcon_;
    SharedPtr<Button> eye_;
    SharedPtr<ExpanderArrow> expander_;
    SharedPtr<Frame> classIcon_;
    SharedPtr<InlineEditableText> label_;
    SharedPtr<TextLabel> type_;
    TableItem item_{};
    uint32 hoverCount_ = 0;
    bool selected_ = false;
    bool initialized_ = false;
};

} // namespace rocks::ui::gallery
