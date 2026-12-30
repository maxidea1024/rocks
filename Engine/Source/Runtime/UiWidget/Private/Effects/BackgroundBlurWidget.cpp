#include <UiWidget/Effects/BackgroundBlurWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Effects/BackgroundBlurWidget.h>
#include <UiFramework/Effects/BackgroundBlur.h>

namespace rocks::ui {

TypeId BackgroundBlurWidget::SlotType() const noexcept {
    return GeneratedType<BackgroundBlurWidgetSlot>::Id();
}

BackgroundBlurWidget::BackgroundBlurWidget(Allocator& allocator) noexcept
    : ContentWidget(allocator) {
    InitDefaultVisibility(WidgetVisibility::SelfHitTestInvisible);
}

Result<SharedPtr<Element>> BackgroundBlurWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<BackgroundBlur>(allocator);
}

Result<void> BackgroundBlurWidget::SetStrength(float pixels) noexcept {
    if (!math::IsFinite(pixels) || pixels < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    strength_ = pixels;
    if (auto live = CachedElement()) {
        ReapplyProperties(*live);
    }

    return Result<void>::Success();
}

Result<void> BackgroundBlurWidget::SetCornerRadius(Vec4 corners) noexcept {
    if (!corners.IsFinite() || corners.x < 0 || corners.y < 0 || corners.z < 0 || corners.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    cornerRadius_ = corners;
    if (auto live = CachedElement()) {
        return StaticElementCast<BackgroundBlur>(*live).SetCornerRadius(corners);
    }

    return Result<void>::Success();
}

Result<void> BackgroundBlurWidget::SetBlurRadius(int32 kernel) noexcept {
    if (kernel < 0 || kernel > MaxBlurKernelSize) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    overrideBlurRadius_ = true;
    blurRadius_ = kernel;
    if (auto live = CachedElement()) {
        return StaticElementCast<BackgroundBlur>(*live).SetBlurRadius(kernel);
    }

    return Result<void>::Success();
}

void BackgroundBlurWidget::UseAutoBlurRadius() noexcept {
    overrideBlurRadius_ = false;
    if (auto live = CachedElement()) {
        // 자동 표지는 Element가 늘 받는다(실패하지 않는다).
        (void)StaticElementCast<BackgroundBlur>(*live).SetBlurRadius(AutoBlurKernelSize);
    }
}

int32 BackgroundBlurWidget::EffectiveBlurKernel() const noexcept {
    return overrideBlurRadius_ ? blurRadius_ : AutoBlurKernelSize;
}

void BackgroundBlurWidget::SetApplyAlphaToBlur(bool apply) noexcept {
    applyAlphaToBlur_ = apply;
    if (auto live = CachedElement()) {
        StaticElementCast<BackgroundBlur>(*live).SetApplyAlphaToBlur(apply);
    }
}

void BackgroundBlurWidget::SetLowQuality(bool enabled) noexcept {
    lowQuality_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<BackgroundBlur>(*live).SetLowQuality(enabled);
    }
}

Result<void> BackgroundBlurWidget::SetLowQualityFallbackBrush(const Brush& brush) noexcept {
    if (!brush.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fallback_ = brush;
    fallbackTint_ = brush.tint;
    if (auto live = CachedElement()) {
        return StaticElementCast<BackgroundBlur>(*live).SetLowQualityFallbackBrush(brush);
    }

    return Result<void>::Success();
}

void BackgroundBlurWidget::ApplyProperties(Element& element, PropertyApplyReport& report) noexcept {
    auto& native = StaticElementCast<BackgroundBlur>(element);
    report.Check("strength", native.SetStrength(strength_));
    report.Check("cornerRadius", native.SetCornerRadius(cornerRadius_));
    // Element는 -1을 자동으로 받으므로 고정 반경의 범위는 여기서 본다.
    const bool radiusInRange = blurRadius_ >= 0 && blurRadius_ <= MaxBlurKernelSize;
    if (overrideBlurRadius_ && !radiusInRange) {
        report.Check("blurRadius", Result<void>::Failure(ErrorCode::InvalidArgument));
    } else {
        report.Check("blurRadius", native.SetBlurRadius(EffectiveBlurKernel()));
    }

    native.SetLowQuality(lowQuality_);
    native.SetApplyAlphaToBlur(applyAlphaToBlur_);
    auto fallback = fallback_;
    fallback.tint = fallbackTint_;
    report.Check("fallbackTint", native.SetLowQualityFallbackBrush(fallback));
}

} // namespace rocks::ui
