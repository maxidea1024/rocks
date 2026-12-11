#include <UiWidget/Effects/BackgroundBlurWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Effects/BackgroundBlurWidget.h>
#include <UiFramework/Effects/BackgroundBlur.h>
#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogBackgroundBlurWidget{"UiWidget.BackgroundBlur"};

} // namespace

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
        ApplyProperties(*live);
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

void BackgroundBlurWidget::ApplyProperties(Element& element) noexcept {
    auto& native = StaticElementCast<BackgroundBlur>(element);
    const Result<void> strength = native.SetStrength(strength_);
    const Result<void> corners = native.SetCornerRadius(cornerRadius_);
    // Element는 -1을 자동으로 받으므로 고정 반경의 범위는 여기서 본다.
    const bool radiusInRange = blurRadius_ >= 0 && blurRadius_ <= MaxBlurKernelSize;
    Result<void> radius = Result<void>::Failure(ErrorCode::InvalidArgument);
    if (!overrideBlurRadius_ || radiusInRange) {
        radius = native.SetBlurRadius(EffectiveBlurKernel());
    }

    native.SetLowQuality(lowQuality_);
    native.SetApplyAlphaToBlur(applyAlphaToBlur_);
    auto fallback = fallback_;
    fallback.tint = fallbackTint_;
    (void)native.SetLowQualityFallbackBrush(fallback);
    if (strength && corners && radius) {
        // 값이 바로잡히면 다음 잘못된 값을 다시 알린다.
        invalidWarned_ = false;
        return;
    }

    if (invalidWarned_) {
        return;
    }

    invalidWarned_ = true;
    Log::Warning(LogBackgroundBlurWidget,
                 "Background blur widget has invalid values that keep the element's previous "
                 "value: strength {Strength} ({StrengthError}), corner radius {CornerError}, "
                 "blur radius {Radius} ({RadiusError})",
                 strength_, ErrorCodeName(strength ? ErrorCode::None : strength.Error()),
                 ErrorCodeName(corners ? ErrorCode::None : corners.Error()), blurRadius_,
                 ErrorCodeName(radius ? ErrorCode::None : radius.Error()));
}

} // namespace rocks::ui
