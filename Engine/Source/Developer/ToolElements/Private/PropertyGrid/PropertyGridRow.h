#pragma once

#include <ToolElements/PropertyGrid/PropertyGrid.h>

namespace rocks::ui {

// 격자 행 종류다(TableRowSource::RowKind — 종류마다 반납 행을 따로 모은다).
enum class PropertyGridRowKind : uint32 {
    Category,
    Property,
    Advanced
};

// 격자 행의 공통 바탕이다(Docs/Design/UiToolkit 35.3절): 깊이별 바탕(범주는 Header), 행 아래
// 구분선(GridLine — Recessed), 범주 색 띠, 강조 테두리(HighlightItem), 복사·붙여넣기 맥박, 행 초점
// 외곽선(Rocks 추가 — 방향키로 행 사이 이동). 오른쪽 누름은 행 메뉴, Shift+오른쪽 누름 Copy,
// Shift+왼쪽 누름 Paste(UE SDetailSingleItemRow 917–944행)다. 내용 배치는 파생 행이 한다.
class ROCKS_TOOLELEMENTS_API PropertyGridRow : public Element {
    ROCKS_UI_ELEMENT(PropertyGridRow, Element)

public:
    explicit PropertyGridRow(Allocator& allocator) noexcept;

    // 항목을 묶는다(가상화로 다시 쓰일 때마다). 내용 부품을 다시 만든다.
    virtual Result<void> Bind(PropertyGrid& grid, const PropertyGrid::Node& node,
                              const TableItem& item) noexcept = 0;
    // 반납된다(초점이 안에 있으면 격자가 지운다 — 원본 콜백을 잡은 부품을 놓는다).
    virtual void Unbind() noexcept;
    uint64 Key() const noexcept;

    bool SupportsKeyboardFocus() const noexcept override;
    Optional<bool> OnQueryShowFocus(FocusCause cause) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    // 마우스가 행 위에 있는지다(바탕 Header — UE GetRowBackgroundColor IsHovered).
    bool IsRowHovered() const noexcept;

protected:
    // 행 바탕 칸이다(기본 Panel — 범주는 Header).
    // 바탕 색이다(기본은 Panel, 올리면 Header — 35.3절).
    virtual ThemeSlot BackgroundSlot() const noexcept;
    void BindCommon(PropertyGrid& grid, const PropertyGrid::Node& node,
                    const TableItem& item) noexcept;

    PropertyGrid* grid_ = nullptr;
    uint64 key_ = 0;
    // 바탕을 밝히는 깊이다(범주와 그 바로 아래가 0).
    uint32 depth_ = 0;
    // 행 위 마우스 수다(여러 사용자).
    uint32 hoverCount_ = 0;
    Optional<ThemeSlot> stripe_{};
};

} // namespace rocks::ui
