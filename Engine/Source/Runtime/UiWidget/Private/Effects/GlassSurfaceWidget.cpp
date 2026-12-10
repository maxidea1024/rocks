#include <UiWidget/Effects/GlassSurfaceWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Effects/GlassSurfaceWidget.h>
#include <UiFramework/Effects/GlassSurface.h>

namespace rocks::ui {

TypeId GlassSurfaceWidget::SlotType() const noexcept {
    return GeneratedType<GlassSurfaceWidgetSlot>::Id();
}

GlassSurfaceWidget::GlassSurfaceWidget(Allocator& allocator) noexcept
    : ContentWidget(allocator), shapeImage_(allocator) {
}

Result<void> GlassSurfaceWidget::SetShapeImage(StringView path) noexcept {
    if (path.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto stored = shapeImage_.TryAssign(path);
    if (!stored) {
        return stored;
    }

    if (auto live = CachedElement()) {
        return StaticElementCast<GlassSurface>(*live).SetShapeImage(VectorImageKey::FromPath(path));
    }

    return Result<void>::Success();
}

void GlassSurfaceWidget::ClearShapeImage() noexcept {
    shapeImage_.Clear();
    if (auto live = CachedElement()) {
        StaticElementCast<GlassSurface>(*live).ClearShapeImage();
    }
}

StringView GlassSurfaceWidget::GetShapeImage() const noexcept {
    return shapeImage_.View();
}

Result<SharedPtr<Element>> GlassSurfaceWidget::CreatePanel(Allocator& allocator) noexcept {
    return MakeWidgetElement<GlassSurface>(allocator);
}

Result<void> GlassSurfaceWidget::SetCornerRadius(Vec4 corners) noexcept {
    if (!corners.IsFinite() || corners.x < 0 || corners.y < 0 || corners.z < 0 || corners.w < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    cornerRadius_ = corners;
    if (auto live = CachedElement()) {
        return StaticElementCast<GlassSurface>(*live).SetCornerRadius(corners);
    }

    return Result<void>::Success();
}

Result<void> GlassSurfaceWidget::SetStyle(const GlassStyle& style) noexcept {
    if (!IsValidGlassStyle(style)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    style_ = style;
    styleExplicit_ = true;
    if (auto live = CachedElement()) {
        return StaticElementCast<GlassSurface>(*live).SetStyle(style);
    }

    return Result<void>::Success();
}

void GlassSurfaceWidget::UseThemeStyle() noexcept {
    styleExplicit_ = false;
    if (auto live = CachedElement()) {
        StaticElementCast<GlassSurface>(*live).UseThemeStyle();
    }
}

void GlassSurfaceWidget::SetLowQuality(bool enabled) noexcept {
    lowQuality_ = enabled;
    if (auto live = CachedElement()) {
        StaticElementCast<GlassSurface>(*live).SetLowQuality(enabled);
    }
}

Result<void> GlassSurfaceWidget::SetLowQualityFallbackBrush(const Brush& brush) noexcept {
    if (!brush.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    fallback_ = brush;
    fallbackTint_ = brush.tint;
    if (auto live = CachedElement()) {
        return StaticElementCast<GlassSurface>(*live).SetLowQualityFallbackBrush(brush);
    }

    return Result<void>::Success();
}

void GlassSurfaceWidget::ApplyProperties(Element& element) noexcept {
    auto& native = StaticElementCast<GlassSurface>(element);
    (void)native.SetCornerRadius(cornerRadius_);
    if (shapeImage_.View().IsEmpty()) {
        native.ClearShapeImage();
    } else {
        (void)native.SetShapeImage(VectorImageKey::FromPath(shapeImage_.View()));
    }

    if (styleExplicit_) {
        (void)native.SetStyle(style_);
    } else {
        native.UseThemeStyle();
    }

    native.SetLowQuality(lowQuality_);
    auto fallback = fallback_;
    fallback.tint = fallbackTint_;
    (void)native.SetLowQualityFallbackBrush(fallback);
}

} // namespace rocks::ui
