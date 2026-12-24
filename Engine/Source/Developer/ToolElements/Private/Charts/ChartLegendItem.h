#pragma once

#include <Core/Delegate.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/ChartStyle.h>

namespace rocks::ui {

class TextLabel;

// 차트 범례 항목이다(Docs/Design/UiToolkit 30.4절 — XYChart만 쓴다): 색 견본(점선 시리즈는 틈 있는
// 견본) + 이름. 초점을 받고 누름·Space·Enter로 숨김·보임을 바꾼다(콜백). 숨긴 시리즈는 흐리게
// 그린다.
class ROCKS_TOOLELEMENTS_API ChartLegendItem final : public Element {
    ROCKS_UI_ELEMENT(ChartLegendItem, Element)

public:
    explicit ChartLegendItem(Allocator& allocator) noexcept;

    Result<void> Initialize(SharedPtr<TextLabel> label, LinearColor color, bool dashed,
                            Delegate<void()>&& toggle) noexcept;
    // 견본 색·점선 여부를 시리즈 모양에 맞춘다(바뀌면 다시 그린다).
    void SetAppearance(LinearColor color, bool dashed) noexcept;
    void SetShown(bool shown) noexcept;
    bool IsShown() const noexcept;
    // 견본 모양(시험)이다.
    bool IsDashed() const noexcept;
    LinearColor SwatchColor() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    AccessibleState GetAccessibleState() const noexcept override;
    AccessibleActions GetAccessibleActions() const noexcept override;
    bool PerformAccessibleAction(AccessibleAction action,
                                 const AccessibleArgument& argument) noexcept override;

private:
    // 견본·글자 사이는 활성 "Chart" 항목이다(42.7절 UWS4c).
    void ApplyStyles(const UiHostServices& host) noexcept override;

    float swatchGap_ = ChartStyle{}.legendSwatchGap;
    SharedPtr<TextLabel> label_;
    LinearColor color_{1, 1, 1, 1};
    bool dashed_ = false;
    bool shown_ = true;
    Delegate<void()> toggle_;
};

} // namespace rocks::ui
