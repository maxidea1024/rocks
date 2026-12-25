#include "NumericColorBar.h"

#include <Core/Math/MathUtility.h>
#include <UiCore/PaintList.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {

namespace {

// 막대 폭(UE NarrowDecorator 2×16의 폭)과 반경이다.
constexpr float ColorBarWidth = NumericNarrowColorLabelWidth;
constexpr float ColorBarRadius = 1.0f;

} // namespace

NumericColorBar::NumericColorBar(Allocator& allocator, LinearColor color) noexcept
    : Element(allocator), color_(color) {
    SetVisibility(Visibility::HitTestInvisible);
}

Vec2 NumericColorBar::ComputeDesiredSize(float) const noexcept {
    return {ColorBarWidth, 0.0f};
}

Result<void> NumericColorBar::OnPaint(PaintList& list, int32 layer) const noexcept {
    const Geometry& geometry = GetGeometry();
    // 축소한 화면(그래프 노드)에서도 1 장치 픽셀보다 얇아지지 않게 한다 — 픽셀 맞춤이 폭 0으로
    // 만들어 막대가 자리마다 사라진다.
    const float pixelsPerUnit = math::Sqrt(geometry.render.m00 * geometry.render.m00 +
                                           geometry.render.m10 * geometry.render.m10);
    const float width =
        pixelsPerUnit > 0.0f ? math::Max(ColorBarWidth, 1.0f / pixelsPerUnit) : ColorBarWidth;
    const auto bar = geometry.MakeChild({width, geometry.size.y}, {}, {}, {});
    const StyleBrush brush =
        StyleBrush::RoundedBox(color_, ColorBarRadius, LinearColor{0, 0, 0, 0}, 0);
    return list.TryAddBrush(bar, brush.Resolve(list.Theme(), list.ColorContext()), {1, 1, 1, 1},
                            layer);
}

LinearColor NumericColorBar::GetBarColor() const noexcept {
    return color_;
}

} // namespace rocks::ui
