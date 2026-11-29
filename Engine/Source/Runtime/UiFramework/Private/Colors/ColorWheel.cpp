#include <Core/Math/MathUtility.h>
#include <UiCore/ColorWheelImage.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Colors/ColorPickerMath.h>
#include <UiFramework/Colors/ColorWheel.h>

namespace rocks::ui {

ColorWheel::ColorWheel(Allocator& allocator) noexcept : ColorArea(allocator) {
}

Vec2 ColorWheel::ComputeDesiredSize(float) const noexcept {
    return ColorWheelSize;
}

Vec2 ColorWheel::Center() const noexcept {
    return GetGeometry().size * 0.5f;
}

float ColorWheel::Radius() const noexcept {
    const Vec2 size = GetGeometry().size;
    return math::Min(size.x, size.y) * 0.5f;
}

Optional<uint32> ColorWheel::RegionAt(Vec2 local) const noexcept {
    const Vec2 offset = local - Center();
    const float radius = Radius();
    if (!(radius > 0) || offset.x * offset.x + offset.y * offset.y > radius * radius) {
        return {};
    }

    return 0u;
}

LinearColor ColorWheel::ColorAt(uint32, Vec2 point) const noexcept {
    const float radius = Radius();
    const Vec2 offset = point - Center();
    const LinearColor selected = SelectedColor();
    if (!(radius > 0)) {
        return selected;
    }

    // UE 229–249행: H = atan2를 [0, 360)으로, S = min(|r|, 1), V·A는 그대로.
    const float hue = WrapHue(math::RadiansToDegrees(math::Atan2(offset.y, offset.x)));
    const float saturation =
        math::Min(math::Sqrt(offset.x * offset.x + offset.y * offset.y) / radius, 1.0f);
    return {hue, saturation, selected.b, selected.a};
}

Vec2 ColorWheel::ClampToRegion(uint32, Vec2 point) const noexcept {
    const Vec2 offset = point - Center();
    const float radius = Radius();
    const float length = math::Sqrt(offset.x * offset.x + offset.y * offset.y);
    if (length <= radius || !(length > 0)) {
        return point;
    }

    return Center() + offset * (radius / length);
}

Optional<Vec2> ColorWheel::SelectorPoint(uint32) const noexcept {
    const LinearColor selected = SelectedColor();
    const float angle = math::DegreesToRadians(selected.r);
    const float distance = math::Clamp(selected.g, 0.0f, 1.0f) * Radius();
    return Center() + Vec2{math::Cos(angle), math::Sin(angle)} * distance;
}

float ColorWheel::DragScale(uint32) const noexcept {
    return WheelDragScale;
}

Optional<LinearColor> ColorWheel::StepByKey(input::Key key, float scale) const noexcept {
    LinearColor next = SelectedColor();
    switch (key) {
    case input::Key::Left:
        next.r = WrapHue(next.r - ColorAreaHueStep * scale);
        break;
    case input::Key::Right:
        next.r = WrapHue(next.r + ColorAreaHueStep * scale);
        break;
    case input::Key::Up:
        next.g = math::Clamp(next.g + ColorAreaUnitStep * scale, 0.0f, 1.0f);
        break;
    case input::Key::Down:
        next.g = math::Clamp(next.g - ColorAreaUnitStep * scale, 0.0f, 1.0f);
        break;
    default:
        return {};
    }

    return next;
}

Result<void> ColorWheel::PaintArea(PaintList& list, int32 layer) const noexcept {
    // 생성 이미지를 위젯 전체에 그린다(25.2절 — 원 반지름 = 반폭).
    Brush brush;
    brush.mode = BrushMode::Image;
    brush.vectorImage = ColorWheelImage;
    brush.imageSize = GetGeometry().size;
    return list.TryAddBrush(GetGeometry(), brush, {1, 1, 1, 1}, layer);
}

} // namespace rocks::ui
