// 자른 다각형 다듬기와 포함 관계다(Docs/Design/DynamicMesh 3.5절 3·4단계).
#include "PolygonMath.h"
#include "SlicePolygonSet.h"

#include <Core/Algorithms.h>
#include <Core/Math/MathUtility.h>

namespace rocks::detail {
namespace {

// 이웃한 점의 제곱 거리가 이보다 작으면 하나로 본다(UE FixPolyWinding).
constexpr double MinimumCornerDistanceSquared = 1.0e-4;
// 넓이의 두 배가 이보다 작은 다각형은 메우지 않는다(cm²).
constexpr double MinimumDoubleArea = 1.0e-4;
constexpr usize MinimumPolygonCorners = 3;
// 넓이 차이가 이 비율보다 작고 안쪽 점이 겹치는 두 다각형은 같은 자리에 포개진 것이다.
constexpr double CoincidentAreaRatio = 1.0e-6;
// 이만큼 밖으로 나간 꼭짓점은 테두리에 있는 것이다(cm). 매듭으로 묶인 두 끝점은 0.01까지 떨어진다.
constexpr double BorderTolerance = 0.02;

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
    polygon.clockwise = doubleArea < 0.0;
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

    return VisitBentCorners(
        count, [&](usize index) noexcept { return points_[distinct[index]]; },
        [&](usize index) noexcept { return corners_.TryPushBack(distinct[index]); });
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

bool SlicePolygonSet::IsNearBorder(const Polygon& polygon, const Vec2d& point) const noexcept {
    const Span<const uint32> corners = corners_.View().Slice(polygon.first, polygon.count);
    for (usize index = 0; index < corners.Size(); ++index) {
        if (SegmentDistanceSquared(point, points_[corners[index]],
                                   points_[corners[(index + 1) % corners.Size()]]) <=
            BorderTolerance * BorderTolerance) {
            return true;
        }
    }

    return false;
}

bool SlicePolygonSet::BordersCross(const Polygon& a, const Polygon& b) const noexcept {
    const Span<const uint32> cornersA = corners_.View().Slice(a.first, a.count);
    const Span<const uint32> cornersB = corners_.View().Slice(b.first, b.count);
    for (usize indexA = 0; indexA < cornersA.Size(); ++indexA) {
        const Vec2d& from = points_[cornersA[indexA]];
        const Vec2d& to = points_[cornersA[(indexA + 1) % cornersA.Size()]];
        if (math::Max(from.x, to.x) < b.low.x || math::Min(from.x, to.x) > b.high.x ||
            math::Max(from.y, to.y) < b.low.y || math::Min(from.y, to.y) > b.high.y) {
            continue;
        }

        for (usize indexB = 0; indexB < cornersB.Size(); ++indexB) {
            if (CrossDeeply(from, to, points_[cornersB[indexB]],
                            points_[cornersB[(indexB + 1) % cornersB.Size()]], BorderTolerance)) {
                return true;
            }
        }
    }

    return false;
}

bool SlicePolygonSet::Encloses(const Polygon& larger, const Polygon& polygon) const noexcept {
    if (!Contains(larger, polygon.inside)) {
        return false;
    }

    for (const uint32 corner : corners_.View().Slice(polygon.first, polygon.count)) {
        const Vec2d& point = points_[corner];
        if (!Contains(larger, point) && !IsNearBorder(larger, point)) {
            return false;
        }
    }

    return !BordersCross(larger, polygon);
}

bool SlicePolygonSet::Coincides(const Polygon& larger, const Polygon& polygon) const noexcept {
    return larger.area - polygon.area <= larger.area * CoincidentAreaRatio &&
           Encloses(larger, polygon);
}

// 앞의 다각형과 포개지면 버리고 true를 돌려준다. 같은 메시가 두 번 든 것이면 하나만 남는다. 도는
// 방향이 반대인 둘은 구멍과 그 구멍을 꼭 채운 덩어리이므로 다른 다각형 안에서는 함께 사라진다. 밖에
// 있으면 양면으로 만든 메시이므로 하나를 메운다.
bool SlicePolygonSet::DropCoincident(usize polygon) noexcept {
    for (usize other = polygon; other-- > 0;) {
        Polygon& larger = polygons_[other];
        if (larger.area - polygons_[polygon].area > larger.area * CoincidentAreaRatio) {
            break;
        }
        if (!Coincides(larger, polygons_[polygon])) {
            continue;
        }

        polygons_[polygon].dropped = true;
        if (larger.clockwise != polygons_[polygon].clockwise && larger.depth > 0) {
            larger.dropped = true;
            larger.parent = NoParent;
        }
        return true;
    }

    return false;
}

void SlicePolygonSet::FindParents() noexcept {
    // 더 넓은 다각형만 이 다각형을 담을 수 있다. 넓은 것부터 보면 앞의 것만 보면 된다. 서로 파고든
    // 두 덩어리의 윤곽은 가로지른다. 그런 둘은 따로 메워 겹친다(UE와 같다).
    algo::Sort(polygons_.View(), [](const Polygon& a, const Polygon& b) noexcept {
        return a.area != b.area ? a.area > b.area : a.first < b.first;
    });

    for (usize index = 0; index < polygons_.Size(); ++index) {
        if (DropCoincident(index)) {
            continue;
        }

        Polygon& polygon = polygons_[index];
        usize nearest = NoParent;
        for (usize other = 0; other < index; ++other) {
            if (!polygons_[other].dropped && Encloses(polygons_[other], polygon)) {
                ++polygon.depth;
                nearest = other;
            }
        }

        polygon.parent = polygon.depth % 2 == 1 ? nearest : NoParent;
    }
}

} // namespace rocks::detail
