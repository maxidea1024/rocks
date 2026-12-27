#pragma once

#include <Base/Types.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks::detail {

// 한 끝점이 다른 선에서 이보다 가까우면 닿은 것이다(cm). 구멍의 꼭짓점과 벽은 따로 계산하므로 float
// 자리의 반올림만큼 어긋난다.
inline constexpr double ContactTolerance = 0.001;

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

// point가 반시계 방향 삼각형의 세 변에서 모두 depth보다 깊이 들어가 있으면 true다.
inline bool IsDeepInTriangle(const Vec2d& point, const Vec2d& a, const Vec2d& b, const Vec2d& c,
                             double depth) noexcept {
    return SignedDoubleArea(a, b, point) > depth * (b - a).Length() &&
           SignedDoubleArea(b, c, point) > depth * (c - b).Length() &&
           SignedDoubleArea(c, a, point) > depth * (a - c).Length();
}

// before와 after를 지나는 선에서 corner까지의 거리다. 두 점이 같은 자리면 0이다(갔다 돌아오는
// 가시).
inline double DistanceFromLine(const Vec2d& before, const Vec2d& corner,
                               const Vec2d& after) noexcept {
    const double length = (after - before).Length();
    return length > 0.0 ? math::Abs(SignedDoubleArea(before, after, corner)) / length : 0.0;
}

// point에서 선분 (from, to)까지의 제곱 거리다.
inline double SegmentDistanceSquared(const Vec2d& point, const Vec2d& from,
                                     const Vec2d& to) noexcept {
    const Vec2d along = to - from;
    const double lengthSquared = Dot(along, along);
    const double at =
        lengthSquared > 0.0 ? math::Clamp(Dot(point - from, along) / lengthSquared, 0.0, 1.0) : 0.0;
    const Vec2d apart = point - (from + along * at);
    return Dot(apart, apart);
}

// 두 선분이 가로지르면 true다. 네 끝점이 모두 상대의 선에서 depth보다 멀어야 한다. 끝이 닿거나
// 나란히 겹친 것은 아니다.
inline bool CrossDeeply(const Vec2d& a, const Vec2d& b, const Vec2d& c, const Vec2d& d,
                        double depth) noexcept {
    const double depthOnAb = depth * (b - a).Length();
    const double depthOnCd = depth * (d - c).Length();
    const double toC = SignedDoubleArea(a, b, c);
    const double toD = SignedDoubleArea(a, b, d);
    const double toA = SignedDoubleArea(c, d, a);
    const double toB = SignedDoubleArea(c, d, b);
    return ((toC > depthOnAb && toD < -depthOnAb) || (toC < -depthOnAb && toD > depthOnAb)) &&
           ((toA > depthOnCd && toB < -depthOnCd) || (toA < -depthOnCd && toB > depthOnCd));
}

// 앞뒤 점을 이은 선에서 이보다 가까운 점은 모서리가 아니다(cm).
inline constexpr double StraightCornerTolerance = 0.001;

// 닫힌 줄에서 꺾이는 점의 차례를 keep에 넘긴다. 지운 점의 거리는 다음 점이 남을 때까지 모두 더해
// 견준다. 그래서 잘게 나눈 곡선이 조금씩 깎이지 않는다. pointAt(i)는 i번째 점, keep(i)는
// Result<void>다.
template <typename PointAt, typename Keep>
Result<void> VisitBentCorners(usize count, PointAt&& pointAt, Keep&& keep) noexcept {
    if (count == 0) {
        return Result<void>::Success();
    }

    Vec2d before = pointAt(count - 1);
    double removedDistance = 0.0;
    for (usize index = 0; index < count; ++index) {
        const Vec2d corner = pointAt(index);
        removedDistance += DistanceFromLine(before, corner, pointAt((index + 1) % count));
        if (removedDistance < StraightCornerTolerance) {
            continue;
        }

        if (auto kept = keep(index); !kept) {
            return kept;
        }
        before = corner;
        removedDistance = 0.0;
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
