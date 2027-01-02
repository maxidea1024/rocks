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
// 초점은 받지 않는다. 펼침 상태와 동작은 TreeView가 행의 것으로 알리므로 화살표는 접근성 트리에
// 나오지 않는다(53.14.3절). 선(drawWires)은 계층을 보이는 세로·가로선이다.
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
    bool IsArrowHovered() const noexcept;
    // 화살표 왼쪽 x(로컬 — 들여쓰기)다.
    float ArrowOffset() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;

protected:
    void ApplyStyles(const UiHostServices& host) noexcept override;

private:
    Result<void> PaintWires(PaintList& list, int32 layer) const noexcept;
    // 창 좌표 position이 화살표 칸 안인지다(들여쓰기 자리와 자식 없는 항목은 거짓).
    bool IsOverArrow(Vec2 position) const noexcept;
    void SetArrowHovered(bool hovered) noexcept;

    TableItem item_{};
    float indent_ = DefaultMetricValue(ExpanderArrowIndentMetric);
    bool indentExplicit_ = false;
    uint32 baseLevel_ = 0;
    bool wires_ = false;
    // 포인터가 화살표 칸 위인지다(들여쓰기 자리에서는 밝아지지 않는다 — UE 화살표 단추의 hover).
    bool arrowHovered_ = false;
    // 화살표에서 시작한 누름이다 — 그 올림도 처리한다(UE 버튼이 누름·올림을 함께 먹는다).
    bool pressed_ = false;
};

} // namespace rocks::ui
