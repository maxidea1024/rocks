#include <UiWidget/Layout/ScaleLayerWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Layout/ScaleLayerWidget.h>
#include <UiFramework/Layout/FitBox.h>

namespace rocks::ui {

TypeId ScaleLayerWidget::SlotType() const noexcept {
    return GeneratedType<ScaleLayerWidgetSlot>::Id();
}

ScaleLayerWidget::ScaleLayerWidget(Allocator& allocator) noexcept : ContentWidget(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<SharedPtr<Element>> ScaleLayerWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<FitBox>(allocator);
}

Result<void> ScaleLayerWidget::SetAlignment(Vec2 value) noexcept {
    if (!value.IsFinite() || value.x < 0 || value.y < 0 || value.x > 1 || value.y > 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    alignment_ = value;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<void> ScaleLayerWidget::SetFit(FitMode mode, FitDirection direction) noexcept {
    if (mode > FitMode::User || direction > FitDirection::GrowOnly) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fitMode_ = ToWidgetFitMode(mode);
    fitDirection_ = ToWidgetFitDirection(direction);
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<void> ScaleLayerWidget::SetUserScale(float value) noexcept {
    if (!math::IsFinite(value) || value < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    userScale_ = value;
    if (auto live = CachedElement()) {
        return StaticElementCast<FitBox>(*live).SetUserScale(value);
    }

    return Result<void>::Success();
}

Vec2 ScaleLayerWidget::Alignment() const noexcept {
    return alignment_;
}

void ScaleLayerWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    auto& native = StaticElementCast<FitBox>(element);
    native.SetFit(ToElement(fitMode_), ToElement(fitDirection_));
    report.Check("userScale", native.SetUserScale(userScale_));
    report.Check("alignment", native.SetAlignment(alignment_));
}

} // namespace rocks::ui
