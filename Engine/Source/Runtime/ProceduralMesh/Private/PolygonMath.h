#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector2.h>

namespace rocks::detail {

// 삼각형 (a, b, c) 넓이의 두 배다. a → b → c가 반시계 방향(x에서 y 쪽)이면 양수다.
inline double SignedDoubleArea(const Vec2d& a, const Vec2d& b, const Vec2d& c) noexcept {
    return Cross(b - a, c - a);
}

// point가 삼각형의 안이나 변 위면 true다. 삼각형의 도는 방향은 가리지 않는다.
inline bool IsInOrOnTriangle(const Vec2d& point, const Vec2d& a, const Vec2d& b,
                             const Vec2d& c) noexcept {
    const double ab = SignedDoubleArea(a, b, point);
    const double bc = SignedDoubleArea(b, c, point);
    const double ca = SignedDoubleArea(c, a, point);
    return (ab >= 0.0 && bc >= 0.0 && ca >= 0.0) || (ab <= 0.0 && bc <= 0.0 && ca <= 0.0);
}

// point가 삼각형의 변을 뺀 안쪽이면 true다.
inline bool IsStrictlyInTriangle(const Vec2d& point, const Vec2d& a, const Vec2d& b,
                                 const Vec2d& c) noexcept {
    const double ab = SignedDoubleArea(a, b, point);
    const double bc = SignedDoubleArea(b, c, point);
    const double ca = SignedDoubleArea(c, a, point);
    return (ab > 0.0 && bc > 0.0 && ca > 0.0) || (ab < 0.0 && bc < 0.0 && ca < 0.0);
}

} // namespace rocks::detail
