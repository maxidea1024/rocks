#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Layout/Separator.h>

namespace rocks::ui {

Separator::Separator(Allocator& allocator, Orientation orientation) noexcept
    : Element(allocator), orientation_(orientation),
      color_(ColorRef::FromTheme(ThemeSlot::Recessed)) {
    SetVisibility(Visibility::HitTestInvisible);
}

Orientation Separator::GetOrientation() const noexcept {
    return orientation_;
}

Result<void> Separator::SetThickness(float thickness) noexcept {
    if (!math::IsFinite(thickness) || thickness < 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (thickness != thickness_) {
        thickness_ = thickness;
        InvalidateLayout();
    }

    return Result<void>::Success();
}

float Separator::Thickness() const noexcept {
    return thickness_;
}

void Separator::SetColor(ColorRef color) noexcept {
    color_ = color;
    InvalidatePaint();
}

ColorRef Separator::Color() const noexcept {
    return color_;
}

Vec2 Separator::ComputeDesiredSize(float) const noexcept {
    return orientation_ == Orientation::Horizontal ? Vec2{SeparatorDefaultLength, thickness_}
                                                   : Vec2{thickness_, SeparatorDefaultLength};
}

Result<void> Separator::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    if (geometry.size.x <= 0 || geometry.size.y <= 0) {
        return Result<void>::Success();
    }

    Brush brush;
    brush.mode = BrushMode::Image;
    return list.TryAddBrush(geometry, brush, color_.Resolve(list.Theme(), list.ColorContext()),
                            layer);
}

AccessibleRole Separator::GetAccessibleRole() const noexcept {
    return AccessibleRole::Separator;
}

} // namespace rocks::ui
