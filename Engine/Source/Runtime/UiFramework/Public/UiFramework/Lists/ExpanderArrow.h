#pragma once

#include <UiCore/Element.h>
#include <UiFramework/Lists/TableRowSource.h>

namespace rocks::ui {

// 펼침 화살표 값이다(UE SExpanderArrow — SExpanderArrow.cpp: 들여쓰기 기본 10(테마 키
// "ExpanderArrow.Indent" — Docs/Design/UiToolkit 42.7절), 화살표 TreeArrow 16
// (caret-right/down — StarshipCoreStyle.cpp 2248–2251행), 선 두께 2·x = 깊이 × 들여쓰기 − 3·알파
// 0.15, 자식이 있는 항목의 가로선은 끝을 10 줄인다(140행)).
inline constexpr float ExpanderArrowSize = 16;
inline constexpr float ExpanderWireThickness = 2;
inline constexpr float ExpanderWireOffset = 3;
inline constexpr float ExpanderWireAlpha = 0.15f;
inline constexpr float ExpanderLeafWireInset = 10;

// 트리 행의 펼침 화살표다(Docs/Design/UiToolkit 31.6절 — UE SExpanderArrow): 행 팩토리가 행 안에
// 두고 BindRow에서 Bind(item)로 행 정보를 넘긴다(행이 재사용될 때마다). 들여쓰기 = max(0, 깊이 −
// 기본 깊이) × 들여쓰기 양, 자식이 없으면 화살표를 그리지 않되 자리는 둔다(UE Hidden). 누르면(왼쪽
// 버튼 Down — UE ClickMethod MouseDown) 위로 올라가 찾은 TreeView에서 그 키를 펼치거나 접고,
// Shift면 그 마디와 모든 자손을 토글한다(UE STableRow 960–974행 — SetExpandedRecursive(!expanded)).
// 초점은 받지 않는다. 선(drawWires)은 계층을 보이는 세로·가로선이다.
//
// 사용 예(행 팩토리):
//   auto arrow = SharedPtr<ExpanderArrow>::TryMake(allocator, allocator);
//   // BindRow에서: arrow->Bind(item);
class ROCKS_UIFRAMEWORK_API ExpanderArrow final : public Element {
    ROCKS_UI_ELEMENT(ExpanderArrow, Element)

public:
    explicit ExpanderArrow(Allocator& allocator) noexcept;

    void Bind(const TableItem& item) noexcept;
    const TableItem& Item() const noexcept;
    // 들여쓰기 양은 유한한 0 이상이어야 한다(아니면 InvalidArgument — 앞 값을 둔다). 비우면 테마
    // 키 "ExpanderArrow.Indent"를 따른다.
    Result<void> SetIndentAmount(Optional<float> indent) noexcept;
    float IndentAmount() const noexcept;
    void SetBaseIndentLevel(uint32 level) noexcept;
    void SetDrawWires(bool enabled) noexcept;
    bool DrawsWires() const noexcept;
    // 화살표 왼쪽 x(로컬 — 들여쓰기)다.
    float ArrowOffset() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnMouseEnter(uint32 user) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<void> PaintWires(PaintList& list, int32 layer) const noexcept;

    TableItem item_{};
    float indent_ = DefaultMetricValue(ExpanderArrowIndentMetric);
    bool indentExplicit_ = false;
    uint32 baseLevel_ = 0;
    bool wires_ = false;
    bool hovered_ = false;
    // 화살표에서 시작한 누름이다 — 그 올림도 처리한다(UE 버튼이 누름·올림을 함께 먹는다).
    bool pressed_ = false;
};

} // namespace rocks::ui
