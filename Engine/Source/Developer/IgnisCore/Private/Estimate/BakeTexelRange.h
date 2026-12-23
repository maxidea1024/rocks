#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>

#include "BakeTexelTriangle.h"

namespace rocks::ignis {

// 삼각형 상자가 닿는 texel 범위다(끝은 포함하지 않는다).
struct BakeTexelRange {
    uint32 minX = 0;
    uint32 minY = 0;
    uint32 endX = 0;
    uint32 endY = 0;
};

inline uint32 ClampBakeTexel(double value, uint32 resolution) noexcept {
    if (!(value > 0.0)) {
        return 0;
    }

    return value >= resolution ? resolution : static_cast<uint32>(value);
}

inline BakeTexelRange BakeTexelRangeOf(const BakeTexelTriangle& triangle,
                                       uint32 resolution) noexcept {
    const Vec2d* corners = triangle.corners;
    const double minX = math::Min(math::Min(corners[0].x, corners[1].x), corners[2].x);
    const double minY = math::Min(math::Min(corners[0].y, corners[1].y), corners[2].y);
    const double maxX = math::Max(math::Max(corners[0].x, corners[1].x), corners[2].x);
    const double maxY = math::Max(math::Max(corners[0].y, corners[1].y), corners[2].y);
    BakeTexelRange out;
    out.minX = ClampBakeTexel(minX, resolution);
    out.minY = ClampBakeTexel(minY, resolution);
    out.endX = ClampBakeTexel(maxX + 1.0, resolution);
    out.endY = ClampBakeTexel(maxY + 1.0, resolution);
    return out;
}

} // namespace rocks::ignis
