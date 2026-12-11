#include <UiWidget/Effects/GlassSurfaceWidgetSlot.generated.h>
#include "../Core/MakeWidgetElement.h"
#include <UiWidget/Effects/GlassSurfaceWidget.h>
#include <Core/Diagnostics/Log.h>
#include <UiCore/UiAssetKey.h>
#include <UiFramework/Effects/GlassSurface.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogGlassWidget{"UiWidget.Glass"};

} // namespace

TypeId GlassSurfaceWidget::SlotType() const noexcept {
    return GeneratedType<GlassSurfaceWidgetSlot>::Id();
}

GlassSurfaceWidget::GlassSurfaceWidget(Allocator& allocator) noexcept
    : ContentWidget(allocator), shapeImage_(allocator), shapeAsset_(allocator) {
}

Result<void> GlassSurfaceWidget::SetShapeImage(StringView path) noexcept {
    if (path.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 경로를 먼저 저장한다 — 실패하면 아무것도 바뀌지 않는다(43.10절 12).
    auto stored = shapeImage_.TryAssign(path);
    if (!stored) {
        return stored;
    }

    if (!shapeAsset_.asset.IsNull()) {
        if (auto cleared = shapeAsset_.TryAssign(AssetId{}, ""); !cleared) {
            return cleared;
        }
    }

    if (auto live = CachedElement()) {
        return StaticElementCast<GlassSurface>(*live).SetShapeImage(VectorImageKey::FromPath(path));
    }

    return Result<void>::Success();
}

Result<void> GlassSurfaceWidget::SetShapeAsset(AssetId asset) noexcept {
    if (shapeAsset_.asset == asset && shapeAsset_.objectPath.ByteCount() == 0) {
        return Result<void>::Success();
    }

    if (auto set = shapeAsset_.TryAssign(asset, ""); !set) {
        return set;
    }

    if (!asset.IsNull()) {
        shapeImage_.Clear();
    }

    if (auto live = CachedElement()) {
        ApplyProperties(*live);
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
    const bool hasAsset = !shapeAsset_.asset.IsNull();
    if (hasAsset) {
        // 모양 출처는 하나다(43.8절 16). 둘 다 찬 애셋은 원인을 알리고 에셋을 쓴다.
        if (!shapeImage_.View().IsEmpty() && !shapeConflictWarned_) {
            shapeConflictWarned_ = true;
            Log::Warning(LogGlassWidget,
                         "Glass surface widget has both shapeImage {Path} and shapeAsset {Asset}; "
                         "the shape asset is used",
                         shapeImage_.View(), shapeAsset_.asset);
        }

        (void)native.SetShapeAsset(UiAssetKey{shapeAsset_.asset.value});
    } else if (shapeImage_.View().IsEmpty()) {
        native.ClearShapeImage();
        native.ClearShapeAsset();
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
