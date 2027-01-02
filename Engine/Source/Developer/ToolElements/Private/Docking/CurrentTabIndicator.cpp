#include "CurrentTabIndicator.h"

namespace rocks::ui {

namespace {

constexpr float IndicatorThickness = 1.0f;

} // namespace

Result<void> PaintCurrentTabIndicator(PaintList& list, const Geometry& geometry, LinearColor color,
                                      CurrentIndicatorEdge edge, int32 layer) noexcept {
    LinearColor clear = color;
    clear.a = 0.0f;
    const GradientStop stops[] = {{0.0f, clear}, {0.5f, color}, {1.0f, clear}};
    const bool top = edge == CurrentIndicatorEdge::Top;
    const Vec2 size =
        top ? Vec2{geometry.size.x, IndicatorThickness} : Vec2{IndicatorThickness, geometry.size.y};
    const float left = edge == CurrentIndicatorEdge::Right ? geometry.size.x - size.x : 0.0f;
    return list.TryAddGradient(geometry.MakeChild(size, {1, 0, 0, 1, left, 0}, {}, {}), stops,
                               top ? GradientAxis::Horizontal : GradientAxis::Vertical, {}, layer);
}

} // namespace rocks::ui
