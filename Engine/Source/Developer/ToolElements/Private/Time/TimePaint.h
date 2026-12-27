#pragma once

#include "TimePixels.h"

#include <ToolElements/Editing/EditPaint.h>

namespace rocks::ui {

// 재생 범위 밖을 덮는 검정의 불투명도다(UE).
inline constexpr float OutsidePlayRangeAlpha = 0.3f;

// left와 right(로컬 픽셀) 밖을 어둡게 덮는다. 화면 밖의 값은 가장자리로 본다.
inline Result<void> PaintOutside(PaintList& list, const Geometry& geometry, float left, float right,
                                 int32 layer) noexcept {
    const Vec2 size = geometry.size;
    const LinearColor shade{0, 0, 0, OutsidePlayRangeAlpha};
    left = math::Clamp(left, 0.0f, size.x);
    right = math::Clamp(right, 0.0f, size.x);
    auto painted = left > 0 ? PaintSolid(list, geometry, {{0, 0}, {left, size.y}}, shade, layer)
                            : Result<void>::Success();
    return painted && right < size.x ? PaintSolid(list, geometry, {{right, 0}, size}, shade, layer)
                                     : Move(painted);
}

// 재생 범위 밖을 어둡게 덮는다. 재생 범위가 없으면 그리지 않는다.
inline Result<void> PaintOutsidePlayRange(PaintList& list, const Geometry& geometry,
                                          const TimeScale& scale, int32 layer) noexcept {
    const TimePixels pixels(scale, geometry.size.x);
    if (!scale.PlayRange() || !pixels.IsValid()) {
        return Result<void>::Success();
    }

    return PaintOutside(list, geometry, pixels.X(scale.PlayRange()->min),
                        pixels.X(scale.PlayRange()->max), layer);
}

} // namespace rocks::ui
