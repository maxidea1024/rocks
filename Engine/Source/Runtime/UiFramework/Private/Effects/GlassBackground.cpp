#include "GlassBackground.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/GlassPaint.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

namespace {

Vec4 CornerRadii(const Brush& brush, float height) noexcept {
    if (brush.mode != BrushMode::RoundedBox) {
        return {};
    }

    const float half = height * 0.5f;
    return brush.outline.rounding == BrushRounding::HalfHeight ? Vec4{half, half, half, half}
                                                               : brush.outline.cornerRadii;
}

} // namespace

Result<void> AddGlassBackground(PaintList& list, const Geometry& geometry, const Brush& brush,
                                const GlassStyle& style, LinearColor color, int32 layer) noexcept {
    color.a = math::Clamp(color.a, 0.0f, 1.0f);
    if (list.InheritedOpacity() <= 0 || color.a <= 0) {
        return Result<void>::Success();
    }

    const Vec4 radii = CornerRadii(brush, geometry.size.y);
    if (brush.mode != BrushMode::None && brush.shadow.IsVisible()) {
        PaintBoxShadow shadow = brush.shadow;
        shadow.color.a *= color.a;
        if (auto shadowed = list.TryAddBoxShadow(geometry, radii, shadow, layer); !shadowed) {
            return shadowed;
        }
    }

    GlassPaint glass;
    glass.shape.cornerRadius = radii;
    glass.style = style;
    glass.opacity = color.a;
    if (brush.mode != BrushMode::None) {
        const LinearColor fill = brush.tint;
        glass.style.tint = {fill.r * color.r, fill.g * color.g, fill.b * color.b,
                            style.tint.a * fill.a};
    }

    auto painted = list.TryAddGlass(geometry, glass, layer);
    if (!painted || brush.mode != BrushMode::RoundedBox || brush.outline.width <= 0) {
        return painted;
    }

    Brush outline = brush;
    outline.tint.a = 0;
    outline.shadow = {};
    return list.TryAddBrush(geometry, outline, color, layer);
}

} // namespace rocks::ui
