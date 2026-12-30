#pragma once

#include <Base/Types.h>

#include "BakeTexelTriangle.h"

namespace rocks::ignis {

// 정규화하지 않은 무게중심 좌표다. 안쪽이면 모두 0 이상이다.
struct BakeTexelWeights {
    double values[3] = {};

    double Sum() const noexcept {
        return values[0] + values[1] + values[2];
    }

    bool IsInside() const noexcept {
        return values[0] >= 0.0 && values[1] >= 0.0 && values[2] >= 0.0 && Sum() > 0.0;
    }
};

// 변의 두 끝을 늘 같은 순서로 놓고 계산한다. 변을 함께 쓰는 두 삼각형이 정확히 부호만 다른 값을
// 얻어 그 사이로 빠지는 점이 없다.
inline double BakeSharedTexelEdge(const Vec2d& from, const Vec2d& to, const Vec2d& point) noexcept {
    const bool isReversed = to.x != from.x ? to.x < from.x : to.y < from.y;
    return isReversed ? -BakeTexelEdge(to, from, point) : BakeTexelEdge(from, to, point);
}

inline BakeTexelWeights BakeTexelWeightsAt(const BakeTexelTriangle& triangle,
                                           const Vec2d& point) noexcept {
    BakeTexelWeights out;
    for (uint32 corner = 0; corner < 3; ++corner) {
        out.values[corner] =
            triangle.orientation * BakeSharedTexelEdge(triangle.corners[(corner + 1) % 3],
                                                       triangle.corners[(corner + 2) % 3], point);
    }

    return out;
}

} // namespace rocks::ignis
