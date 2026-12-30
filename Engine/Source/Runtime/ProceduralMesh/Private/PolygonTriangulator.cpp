// 구멍이 있는 다각형 나누기다(Docs/Design/DynamicMesh 3.5절 4·5단계).
#include "PolygonMath.h"
#include "PolygonTriangulator.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks::detail {
namespace {

// 넓이의 두 배가 이보다 작은 꼭짓점은 한 직선 위에 있다(cm²). 삼각형 없이 지운다.
constexpr double FlatDoubleArea = 1.0e-9;

} // namespace

Result<void> PolygonTriangulator::Begin(Span<const uint32> outer) noexcept {
    ring_.Clear();
    return ring_.TryAppend(outer);
}

Result<bool> PolygonTriangulator::AddHole(Span<const uint32> hole) noexcept {
    usize start = 0;
    for (usize corner = 1; corner < hole.Size(); ++corner) {
        if (points_[hole[corner]].x > points_[hole[start]].x) {
            start = corner;
        }
    }

    const usize bridge = FindBridge(points_[hole[start]]);
    if (bridge == NoCorner) {
        return Result<bool>::Success(false);
    }

    // 바깥 줄의 bridge 뒤에 구멍을 거꾸로(시계 방향) 한 바퀴 넣고 두 다리 끝을 되풀이한다.
    joined_.Clear();
    if (auto reserved = joined_.TryReserve(ring_.Size() + hole.Size() + 2); !reserved) {
        return Result<bool>::Failure(reserved.Error());
    }
    if (auto appended = joined_.TryAppend(ring_.View().Slice(0, bridge + 1)); !appended) {
        return Result<bool>::Failure(appended.Error());
    }
    for (usize step = 0; step <= hole.Size(); ++step) {
        const usize corner = (start + hole.Size() - step % hole.Size()) % hole.Size();
        if (auto pushed = joined_.TryPushBack(hole[corner]); !pushed) {
            return Result<bool>::Failure(pushed.Error());
        }
    }
    if (auto appended = joined_.TryAppend(ring_.View().Slice(bridge, ring_.Size() - bridge));
        !appended) {
        return Result<bool>::Failure(appended.Error());
    }

    Array<uint32> previous(Move(ring_));
    ring_ = Move(joined_);
    joined_ = Move(previous);
    return Result<bool>::Success(true);
}

// target에서 +x로 나간 선이 처음 닿는 변을 찾고, 그 변의 끝점과 사이에 낀 점 가운데 target이 곧바로
// 보는 꼭짓점을 고른다(Eberly의 구멍 다리).
usize PolygonTriangulator::FindBridge(const Vec2d& target) const noexcept {
    usize candidate = NoCorner;
    Vec2d hit;
    for (usize corner = 0; corner < ring_.Size(); ++corner) {
        const usize next = (corner + 1) % ring_.Size();
        const Vec2d& from = PointAt(corner);
        const Vec2d& to = PointAt(next);
        // 바깥 줄은 반시계 방향이라 안쪽에서 오른쪽으로 만나는 변은 위로 간다.
        if (from.y > target.y || to.y < target.y || from.y == to.y) {
            continue;
        }

        double x = from.x + (to.x - from.x) * ((target.y - from.y) / (to.y - from.y));
        if (x < target.x - ContactTolerance || (candidate != NoCorner && x >= hit.x)) {
            continue;
        }

        x = math::Max(x, target.x);

        hit = Vec2d(x, target.y);
        candidate = from.x > to.x ? corner : next;
    }

    if (candidate == NoCorner) {
        return NoCorner;
    }

    // target, 만난 점, 변의 끝점이 만드는 삼각형 안의 점이 그 끝점을 가릴 수 있다. 가장 완만한
    // 방향의 점은 가려지지 않는다.
    const Vec2d end = PointAt(candidate);
    double bestSlope = NumericLimits<double>::Max();
    double bestReach = NumericLimits<double>::Max();
    usize visible = NoCorner;
    for (usize corner = 0; corner < ring_.Size(); ++corner) {
        const Vec2d& point = PointAt(corner);
        // target이 변 위에 있으면 삼각형이 선분으로 줄어, 그 연장선의 점도 변 위로 셈한다.
        if (point.x < target.x || point.x > end.x || point.y < math::Min(target.y, end.y) ||
            point.y > math::Max(target.y, end.y) || !IsInOrOnTriangle(point, target, hit, end) ||
            !OpensToward(corner, target)) {
            continue;
        }

        const double reach = point.x - target.x;
        const double rise = math::Abs(point.y - target.y);
        // 바로 위아래 점은 가장 가파르다. 같은 자리는 가장 좋은 다리다.
        const double slope =
            reach > 0.0 ? rise / reach : (rise > 0.0 ? NumericLimits<double>::Max() : 0.0);
        if (visible == NoCorner || slope < bestSlope || (slope == bestSlope && reach < bestReach)) {
            visible = corner;
            bestSlope = slope;
            bestReach = reach;
        }
    }

    return visible != NoCorner ? visible : candidate;
}

// 꼭짓점 corner의 안쪽 각이 target을 향해 열려 있으면 true다. 다리 때문에 같은 자리에 꼭짓점이
// 여럿일 때 맞는 것을 고른다.
bool PolygonTriangulator::OpensToward(usize corner, const Vec2d& target) const noexcept {
    const Vec2d& before = PointAt((corner + ring_.Size() - 1) % ring_.Size());
    const Vec2d& point = PointAt(corner);
    const Vec2d& after = PointAt((corner + 1) % ring_.Size());
    const bool leftOfEntry = SignedDoubleArea(before, point, target) >= 0.0;
    const bool leftOfExit = SignedDoubleArea(point, after, target) >= 0.0;
    return SignedDoubleArea(before, point, after) > 0.0 ? leftOfEntry && leftOfExit
                                                        : leftOfEntry || leftOfExit;
}

bool PolygonTriangulator::IsEar(usize corner, bool allowTouching) const noexcept {
    const Vec2d& a = PointAt(before_[corner]);
    const Vec2d& b = PointAt(corner);
    const Vec2d& c = PointAt(after_[corner]);
    if (SignedDoubleArea(a, b, c) <= 0.0) {
        return false;
    }

    for (usize other = after_[after_[corner]]; other != before_[corner]; other = after_[other]) {
        // 다리의 같은 자리 꼭짓점은 막지 않는다.
        const Vec2d& point = PointAt(other);
        if (point == a || point == b || point == c) {
            continue;
        }
        if (allowTouching ? IsDeepInTriangle(point, a, b, c, ContactTolerance)
                          : IsInOrOnTriangle(point, a, b, c)) {
            return false;
        }
    }

    return true;
}

Result<bool> PolygonTriangulator::Clip(Array<uint32>& triangles) noexcept {
    triangles.Clear();
    const usize count = ring_.Size();
    if (auto resized = before_.TryResize(count); !resized) {
        return Result<bool>::Failure(resized.Error());
    }
    if (auto resized = after_.TryResize(count); !resized) {
        return Result<bool>::Failure(resized.Error());
    }
    for (usize corner = 0; corner < count; ++corner) {
        before_[corner] = (corner + count - 1) % count;
        after_[corner] = (corner + 1) % count;
    }

    usize remaining = count;
    usize corner = 0;
    usize misses = 0;
    // 귀가 하나도 없을 때만 변에 닿은 점을 허용한다(맞닿은 다각형).
    bool allowTouching = false;
    while (remaining >= 3) {
        const usize before = before_[corner];
        const usize after = after_[corner];
        const bool flat = math::Abs(SignedDoubleArea(PointAt(before), PointAt(corner),
                                                     PointAt(after))) <= FlatDoubleArea;
        if (!flat && !IsEar(corner, allowTouching)) {
            corner = after;
            ++misses;
            if (misses < remaining) {
                continue;
            }
            if (allowTouching) {
                return Result<bool>::Success(false);
            }

            allowTouching = true;
            misses = 0;
            continue;
        }

        if (!flat) {
            const uint32 triangle[] = {ring_[before], ring_[corner], ring_[after]};
            if (auto appended = triangles.TryAppend(Span<const uint32>(triangle)); !appended) {
                return Result<bool>::Failure(appended.Error());
            }
        }

        after_[before] = after;
        before_[after] = before;
        --remaining;
        misses = 0;
        allowTouching = false;
        // 한 점에서 부채꼴로만 자르면 가는 삼각형이 생기므로 하나 건너뛴다.
        corner = flat ? after : after_[after];
    }

    return Result<bool>::Success(true);
}

} // namespace rocks::detail
