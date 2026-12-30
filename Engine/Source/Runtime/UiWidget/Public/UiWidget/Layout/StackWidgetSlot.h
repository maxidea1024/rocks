#pragma once
#include <UiWidget/Core/WidgetSlot.h>
#include <UiWidget/Core/WidgetAlignment.h>
#include <UiWidget/Core/WidgetSizeRule.h>
#include <UiCore/StackLayout.h>
#include <Core/Math/Vector4.h>

namespace rocks::ui {

// 스택의 주축 가중치와 크기 제한, 교차축 정렬을 저장한다. 주축의 기준 크기는 자식을 측정해 얻는다.
// 여백은 주축 시작·끝, 교차축 시작·끝 순서여서 패널의 방향을 바꾸어도 같은 배치 규칙을 쓴다.
ROCKS_CLASS(Abstract)
class ROCKS_UIWIDGET_API StackWidgetSlot : public WidgetSlot {
    ROCKS_GENERATED_BODY()
public:
    // 반환받은 슬롯에 새 배치 규칙을 적용한다. 이미 표시 중이면 다음 배치부터 반영한다.
    Result<void> SetLayout(ObjectRegistry& objects, const StackSlot& layout) noexcept;
    StackSlot Layout() const noexcept;

private:
    friend class StackPanelWidget;
    Result<void> Configure(const StackSlot& layout) noexcept;
    ROCKS_PROPERTY(ReadOnly, Name = "rule", Edit, Category = "Layout", DisplayName = "Size Rule")
    WidgetSizeRule rule_ = WidgetSizeRule::Auto;
    ROCKS_PROPERTY(ReadOnly, Name = "weight", Edit, Category = "Layout",
                   DisplayName = "Fill Weight", Min = 0, EnableIf = "rule != WidgetSizeRule::Auto")
    float weight_ = 1;
    ROCKS_PROPERTY(
        ReadOnly, Name = "shrinkWeight", Edit, Category = "Layout", Advanced, Min = 0,
        EnableIf = "rule == WidgetSizeRule::FillContent",
        Help = "Share of the shortfall this slot gives up when Fill Content slots must shrink, "
               "scaled by the slot's content size.")
    float shrinkWeight_ = 1;
    ROCKS_PROPERTY(ReadOnly, Name = "minSize", Edit, Category = "Layout", Advanced, Min = 0,
                   Help = "Smallest size along the stack direction.")
    float minSize_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "maxSize", Edit, Category = "Layout", Advanced, Min = 0,
                   Help = "Largest size along the stack direction.")
    float maxSize_ = NumericLimits<float>::Max();
    ROCKS_PROPERTY(ReadOnly, Name = "padding", Edit, Category = "Layout", Min = 0,
                   Help =
                       "X and Y are space before and after along the stack direction; Z and W are "
                       "space before and after across it.")
    Vec4 padding_{};
    ROCKS_PROPERTY(ReadOnly, Name = "alignment", Edit, Category = "Layout",
                   DisplayName = "Cross Alignment", Help = "Alignment across the stack direction.")
    WidgetAlignment alignment_ = WidgetAlignment::Fill;
    ROCKS_PROPERTY(
        ReadOnly, Name = "mainAlignment", Edit, Category = "Layout", Advanced,
        Help = "Alignment along the stack direction when the slot is larger than its content.")
    WidgetAlignment mainAlignment_ = WidgetAlignment::Fill;
};
} // namespace rocks::ui
