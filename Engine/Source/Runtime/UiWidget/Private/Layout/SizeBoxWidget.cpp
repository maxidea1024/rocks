#include <UiWidget/Layout/SizeBoxWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Layout/SizeBoxWidget.h>
#include <UiFramework/Layout/SizeBox.h>

namespace rocks::ui {

TypeId SizeBoxWidget::SlotType() const noexcept {
    return GeneratedType<SizeBoxWidgetSlot>::Id();
}

SizeBoxWidget::SizeBoxWidget(Allocator& allocator) noexcept : ContentWidget(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<SharedPtr<Element>> SizeBoxWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<SizeBox>(allocator);
}

Result<void> SizeBoxWidget::SetMinimumSize(Vec2 value) noexcept {
    if (!value.IsFinite() || value.x < 0 || value.y < 0 || value.x > maximumSize_.x ||
        value.y > maximumSize_.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    minimumSize_ = value;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<void> SizeBoxWidget::SetMaximumSize(Vec2 value) noexcept {
    if (!value.IsFinite() || value.x < minimumSize_.x || value.y < minimumSize_.y) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    maximumSize_ = value;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<void> SizeBoxWidget::SetWidthOverride(float value) noexcept {
    if (!math::IsFinite(value) || value < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    overrideWidth_ = true;
    widthOverride_ = value;
    if (auto live = CachedElement()) {
        return StaticElementCast<SizeBox>(*live).SetWidthOverride(value);
    }

    return Result<void>::Success();
}

void SizeBoxWidget::ClearWidthOverride() noexcept {
    overrideWidth_ = false;
    if (auto live = CachedElement()) {
        StaticElementCast<SizeBox>(*live).ClearWidthOverride();
    }
}

Result<void> SizeBoxWidget::SetHeightOverride(float value) noexcept {
    if (!math::IsFinite(value) || value < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    overrideHeight_ = true;
    heightOverride_ = value;
    if (auto live = CachedElement()) {
        return StaticElementCast<SizeBox>(*live).SetHeightOverride(value);
    }

    return Result<void>::Success();
}

void SizeBoxWidget::ClearHeightOverride() noexcept {
    overrideHeight_ = false;
    if (auto live = CachedElement()) {
        StaticElementCast<SizeBox>(*live).ClearHeightOverride();
    }
}

Result<void> SizeBoxWidget::SetAspectRatioRange(float minimum, float maximum) noexcept {
    if (!SizeBox::IsValidAspectRange(minimum, maximum)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    aspectRange_ = {minimum, maximum};
    if (auto live = CachedElement()) {
        return StaticElementCast<SizeBox>(*live).SetAspectRatioRange(minimum, maximum);
    }

    return Result<void>::Success();
}

Vec2 SizeBoxWidget::MinimumSize() const noexcept {
    return minimumSize_;
}

void SizeBoxWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    auto& native = StaticElementCast<SizeBox>(element);
    report.Check("minimumSize", native.SetSizeRange(minimumSize_, maximumSize_));
    report.Check("aspectRange", native.SetAspectRatioRange(aspectRange_.x, aspectRange_.y));
    if (overrideWidth_) {
        report.Check("widthOverride", native.SetWidthOverride(widthOverride_));
    } else {
        native.ClearWidthOverride();
    }

    if (overrideHeight_) {
        report.Check("heightOverride", native.SetHeightOverride(heightOverride_));
    } else {
        native.ClearHeightOverride();
    }
}

} // namespace rocks::ui
