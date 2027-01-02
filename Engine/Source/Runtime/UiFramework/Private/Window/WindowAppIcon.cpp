#include <UiCore/Styles/CoreStyles.h>
#include <UiFramework/Window/WindowAppIcon.h>

namespace rocks::ui {

WindowAppIcon::WindowAppIcon(Allocator& allocator, const WindowStyle& style, bool large) noexcept
    : Element(allocator), style_(style), size_(large ? style.largeAppIconSize : style.appIconSize),
      padding_(large ? style.largeAppIconPadding : style.appIconPadding) {
}

input::WindowRegion WindowAppIcon::GetWindowRegion() const noexcept {
    return input::WindowRegion::SystemMenu;
}

Vec2 WindowAppIcon::ComputeDesiredSize(float) const noexcept {
    return {size_.x + padding_.x + padding_.z, size_.y + padding_.y + padding_.w};
}

Result<void> WindowAppIcon::OnPaint(PaintList& list, int32 layer) const noexcept {
    const auto icon = GetGeometry().MakeChild(size_, {1, 0, 0, 1, padding_.x, padding_.y}, {}, {});
    const LinearColor base = list.ForegroundColor();
    const LinearColor ink{base.r * iconTint_.r, base.g * iconTint_.g, base.b * iconTint_.b,
                          base.a * iconTint_.a};
    return list.TryAddBrush(icon, Brush::Vector(style_.appIcon, size_), ink, layer);
}

void WindowAppIcon::SetIconTint(LinearColor tint) noexcept {
    if (!(iconTint_ == tint)) {
        iconTint_ = tint;
        InvalidatePaint();
    }
}

LinearColor WindowAppIcon::IconTint() const noexcept {
    return iconTint_;
}

} // namespace rocks::ui
