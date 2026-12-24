#pragma once

#include <Core/Math/Rect.h>
#include <UiCore/PaintList.h>

namespace rocks::ui {

// geometry 안 box(로컬 픽셀)를 한 색으로 칠한다.
inline Result<void> PaintSolid(PaintList& list, const Geometry& geometry, const Box2<float>& box,
                               LinearColor color, int32 layer) noexcept {
    Brush solid;
    solid.mode = BrushMode::Image;
    return list.TryAddBrush(
        geometry.MakeChild(box.max - box.min, {1, 0, 0, 1, box.min.x, box.min.y}, {}, {}), solid,
        color, layer);
}

inline LinearColor WithAlpha(LinearColor color, float alpha) noexcept {
    color.a *= alpha;
    return color;
}

} // namespace rocks::ui
