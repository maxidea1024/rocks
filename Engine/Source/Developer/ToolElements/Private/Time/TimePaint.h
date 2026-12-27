#pragma once

#include "TimePixels.h"

#include <ToolElements/Editing/EditPaint.h>

namespace rocks::ui {

// 재생 범위 밖을 덮는 검정의 불투명도다(UE).
inline constexpr float OutsidePlayRangeAlpha = 0.3f;

// 재생 범위 밖을 어둡게 덮는다. 재생 범위가 없으면 그리지 않는다.
inline Result<void> PaintOutsidePlayRange(PaintList& list, const Geometry& geometry,
                                          const TimeScale& scale, int32 layer) noexcept {
    const Vec2 size = geometry.size;
    const TimePixels pixels(scale, size.x);
    if (!scale.PlayRange() || !pixels.IsValid()) {
        return Result<void>::Success();
    }

    const LinearColor shade{0, 0, 0, OutsidePlayRangeAlpha};
    const float left = math::Clamp(pixels.X(scale.PlayRange()->min), 0.0f, size.x);
    const float right = math::Clamp(pixels.X(scale.PlayRange()->max), 0.0f, size.x);
    auto painted = left > 0 ? PaintSolid(list, geometry, {{0, 0}, {left, size.y}}, shade, layer)
                            : Result<void>::Success();
    return painted && right < size.x ? PaintSolid(list, geometry, {{right, 0}, size}, shade, layer)
                                     : Move(painted);
}

} // namespace rocks::ui
