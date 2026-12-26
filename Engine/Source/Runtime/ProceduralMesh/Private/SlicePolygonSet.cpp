// 자른 다각형 다듬기와 포함 관계다(Docs/Design/DynamicMesh 3.5절 3·4단계).
#include "PolygonMath.h"
#include "SlicePolygonSet.h"

#include <Core/Math/MathUtility.h>

namespace rocks::detail {
namespace {

// 이웃한 점의 제곱 거리가 이보다 작으면 하나로 본다(UE FixPolyWinding).
constexpr double MinimumCornerDistanceSquared = 1.0e-4;
// 앞뒤 점을 이은 선에서 이보다 가까운 점은 모서리가 아니다(cm). 이어서 지운 점의 거리를 모두 더한
// 값에 건다. 잘게 나눈 곡선이 조금씩 깎이지 않는다.
constexpr double StraightCornerTolerance = 0.001;
// 넓이의 두 배가 이보다 작은 다각형은 메우지 않는다(cm²).
constexpr double MinimumDoubleArea = 1.0e-4;
constexpr usize MinimumPolygonCorners = 3;

// before와 after를 지나는 선에서 corner까지의 거리다. 두 점이 같은 자리면 0이다(갔다 돌아오는
// 가시).
double DistanceFromLine(const Vec2d& before, const Vec2d& corner, const Vec2d& after) noexcept {
    const double length = (after - before).Length();
    return length > 0.0 ? math::Abs(SignedDoubleArea(before, after, corner)) / length : 0.0;
}

} // namespace

Result<void> SlicePolygonSet::Build(const SliceLoopSet& loops) noexcept {
    Array<uint32> distinct(corners_.GetAllocator());
    for (usize loop = 0; loop < loops.Count(); ++loop) {
        if (auto added = AddLoop(loops.Loop(loop), distinct); !added) {
            return added;
        }
    }

    FindParents();
    return Result<void>::Success();
}

Result<void> SlicePolygonSet::AddLoop(Span<const uint32> loop, Array<uint32>& distinct) noexcept {
    if (auto kept = KeepDistinct(loop, distinct); !kept) {
        return kept;
    }

    const usize first = corners_.Size();
    if (auto kept = KeepCorners(distinct.View()); !kept) {
        return kept;
    }

    const usize count = corners_.Size() - first;
    const double doubleArea = count < MinimumPolygonCorners ? 0.0 : DoubleArea(first, count);
    if (math::Abs(doubleArea) < MinimumDoubleArea) {
        return corners_.TryResize(first);
    }
    if (doubleArea < 0.0) {
        ReverseCorners(first, count);
    }

    Polygon polygon;
    polygon.first = first;
    polygon.count = count;
    polygon.area = math::Abs(doubleArea) * 0.5;
    MeasurePolygon(polygon);
    return polygons_.TryPushBack(polygon);
}

Result<void> SlicePolygonSet::KeepDistinct(Span<const uint32> loop,
                                           Array<uint32>& distinct) const noexcept {
    distinct.Clear();
    for (const uint32 corner : loop) {
        if (!distinct.IsEmpty() && DistanceSquared(points_[distinct.Last()], points_[corner]) <
                                       MinimumCornerDistanceSquared) {
            continue;
        }
        if (auto pushed = distinct.TryPushBack(corner); !pushed) {
            return pushed;
        }
    }

    while (distinct.Size() > 1 && DistanceSquared(points_[distinct.Last()], points_[distinct[0]]) <
                                      MinimumCornerDistanceSquared) {
        (void)distinct.TryPopBack();
    }
    return Result<void>::Success();
}

Result<void> SlicePolygonSet::KeepCorners(Span<const uint32> distinct) noexcept {
    const usize count = distinct.Size();
    if (count < MinimumPolygonCorners) {
        return Result<void>::Success();
    }

    uint32 before = distinct[count - 1];
    double removedDistance = 0.0;
    for (usize index = 0; index < count; ++index) {
        const uint32 corner = distinct[index];
        const uint32 after = distinct[(index + 1) % count];
        removedDistance += DistanceFromLine(points_[before], points_[corner], points_[after]);
        if (removedDistance < StraightCornerTolerance) {
            continue;
        }

        if (auto pushed = corners_.TryPushBack(corner); !pushed) {
            return pushed;
        }
        before = corner;
        removedDistance = 0.0;
    }

    return Result<void>::Success();
}

double SlicePolygonSet::DoubleArea(usize first, usize count) const noexcept {
    const Vec2d& origin = points_[corners_[first]];
    double sum = 0.0;
    for (usize index = 2; index < count; ++index) {
        sum += SignedDoubleArea(origin, points_[corners_[first + index - 1]],
                                points_[corners_[first + index]]);
    }

    return sum;
}

void SlicePolygonSet::ReverseCorners(usize first, usize count) noexcept {
    for (usize front = 0; front < count / 2; ++front) {
        const usize back = count - 1 - front;
        const uint32 corner = corners_[first + front];
        corners_[first + front] = corners_[first + back];
        corners_[first + back] = corner;
    }
}

void SlicePolygonSet::MeasurePolygon(Polygon& polygon) const noexcept {
    polygon.low = points_[corners_[polygon.first]];
    polygon.high = polygon.low;
    for (usize index = 1; index < polygon.count; ++index) {
        const Vec2d& point = points_[corners_[polygon.first + index]];
        polygon.low = Vec2d(math::Min(polygon.low.x, point.x), math::Min(polygon.low.y, point.y));
        polygon.high =
            Vec2d(math::Max(polygon.high.x, point.x), math::Max(polygon.high.y, point.y));
    }

    polygon.inside = FindInsidePoint(polygon);
}

Vec2d SlicePolygonSet::FindInsidePoint(const Polygon& polygon) const noexcept {
    const Span<const uint32> corners = corners_.View().Slice(polygon.first, polygon.count);

    // 가장 왼쪽(같으면 아래) 꼭짓점은 늘 볼록하다.
    usize tip = 0;
    for (usize index = 1; index < corners.Size(); ++index) {
        const Vec2d& point = points_[corners[index]];
        const Vec2d& best = points_[corners[tip]];
        if (point.x < best.x || (point.x == best.x && point.y < best.y)) {
            tip = index;
        }
    }

    const Vec2d& corner = points_[corners[tip]];
    const Vec2d& before = points_[corners[(tip + corners.Size() - 1) % corners.Size()]];
    const Vec2d& after = points_[corners[(tip + 1) % corners.Size()]];

    // 그 꼭짓점의 삼각형에 다른 점이 없으면 무게 중심이 안쪽이다. 있으면 밑변에서 가장 먼 점과
    // 꼭짓점의 가운데가 안쪽이다.
    bool blocked = false;
    double farthest = 0.0;
    Vec2d blocker;
    for (const uint32 index : corners) {
        const Vec2d& point = points_[index];
        if (point == corner || point == before || point == after ||
            !IsInOrOnTriangle(point, before, corner, after)) {
            continue;
        }

        const double distance = math::Abs(SignedDoubleArea(before, after, point));
        if (!blocked || distance > farthest) {
            blocked = true;
            farthest = distance;
            blocker = point;
        }
    }

    return blocked ? (corner + blocker) * 0.5 : (before + corner + after) / 3.0;
}

bool SlicePolygonSet::Contains(const Polygon& polygon, const Vec2d& point) const noexcept {
    if (point.x < polygon.low.x || point.y < polygon.low.y || point.x > polygon.high.x ||
        point.y > polygon.high.y) {
        return false;
    }

    // 점에서 +x로 나간 선이 변과 만나는 횟수가 홀수면 안쪽이다.
    bool inside = false;
    const Span<const uint32> corners = corners_.View().Slice(polygon.first, polygon.count);
    for (usize index = 0; index < corners.Size(); ++index) {
        const Vec2d& from = points_[corners[index]];
        const Vec2d& to = points_[corners[(index + 1) % corners.Size()]];
        if ((from.y > point.y) == (to.y > point.y)) {
            continue;
        }

        const double crossing = from.x + (to.x - from.x) * ((point.y - from.y) / (to.y - from.y));
        if (point.x < crossing) {
            inside = !inside;
        }
    }

    return inside;
}

void SlicePolygonSet::FindParents() noexcept {
    for (Polygon& polygon : polygons_) {
        usize depth = 0;
        usize nearest = NoParent;
        for (usize other = 0; other < polygons_.Size(); ++other) {
            // 줄은 서로 가로지르지 않으므로 더 넓은 다각형만 이 다각형을 담을 수 있다.
            const Polygon& candidate = polygons_[other];
            if (candidate.area <= polygon.area || !Contains(candidate, polygon.inside)) {
                continue;
            }

            ++depth;
            if (nearest == NoParent || candidate.area < polygons_[nearest].area) {
                nearest = other;
            }
        }

        polygon.parent = depth % 2 == 1 ? nearest : NoParent;
    }
}

} // namespace rocks::detail
