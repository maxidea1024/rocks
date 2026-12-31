#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector4.h>
#include <UiCore/Brush.h>
#include <UiCore/Geometry.h>

namespace rocks::editor {

// 노드 로컬 상자를 그릴 자리다.
inline ui::Geometry BoxGeometry(const ui::Geometry& parent, const Box2<float>& box) noexcept {
    return parent.MakeChild(box.Size(), ui::AffineTransform2D{1, 0, 0, 1, box.min.x, box.min.y}, {},
                            {});
}

inline LinearColor WithAlpha(LinearColor color, float scale) noexcept {
    color.a *= scale;
    return color;
}

// (1, 0)을 direction으로 돌리는 변환이다. direction은 길이가 1이다.
inline ui::AffineTransform2D RotationTo(Vec2 direction) noexcept {
    return {direction.x, -direction.y, direction.y, direction.x, 0.0f, 0.0f};
}

inline Vec4 AllCorners(float radius) noexcept {
    return {radius, radius, radius, radius};
}

// 노드 로컬 두께를 장치 픽셀의 정수배(최소 1)로 맞춘다(MEG3). 1픽셀보다 얇은 띠는 노드 위치에 따라
// 사라지고, 1.3픽셀 같은 띠는 노드마다 1픽셀이나 2픽셀로 다르게 보인다. 세로 축 배율로 잰다. 변환이
// 퇴화했으면 두께를 그대로 돌려준다.
inline float GraphNodeWholePixels(const ui::Geometry& geometry, float thickness) noexcept {
    const float pixelsPerUnit = math::Sqrt(geometry.render.m01 * geometry.render.m01 +
                                           geometry.render.m11 * geometry.render.m11);
    if (!(pixelsPerUnit > 0.0f)) {
        return thickness;
    }

    return math::Max(1.0f, math::Round(thickness * pixelsPerUnit)) / pixelsPerUnit;
}

// 모서리가 둥근 단색 바탕이다. 색은 그릴 때 준다.
inline ui::Brush FillBrush(Vec4 radii) noexcept {
    return ui::Brush::RoundedBox(LinearColor{1, 1, 1, 1}, radii, LinearColor{0, 0, 0, 0}, 0.0f);
}

// 안이 빈 외곽선이다. 상자 안쪽으로 그려진다.
inline ui::Brush OutlineBrush(float radius, LinearColor color, float width) noexcept {
    return ui::Brush::RoundedBox(LinearColor{0, 0, 0, 0}, AllCorners(radius), color, width);
}

} // namespace rocks::editor
