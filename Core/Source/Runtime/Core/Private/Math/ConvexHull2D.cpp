#include <Core/Math/ConvexHull2D.h>

// 2D 볼록 껍질이다(Docs/Design/Plume 10.13.2절 — UE ConvexHull2D::ComputeConvexHullLegacy2).
namespace rocks {

namespace {

// 세 점 행렬식이다(UE ComputeDeterminant2D — (B − A) × (C − A)).
double ConvexHull2DDeterminant(const Vec2d& a, const Vec2d& b, const Vec2d& c) noexcept {
    const double u1 = b.x - a.x;
    const double v1 = b.y - a.y;
    const double u2 = c.x - a.x;
    const double v2 = c.y - a.y;
    return u1 * v2 - v1 * u2;
}

} // namespace

Result<void> ComputeConvexHull2D(Span<const Vec2d> points, Array<int32>& out) noexcept {
    out.Clear();
    const usize count = points.Size();
    if (count == 0) {
        return Result<void>::Success();
    }

    // 가장 왼쪽(같으면 아래) 점이다 — 엄격 비교라 처음 만난 점이다.
    usize leftmost = 0;
    for (usize index = 1; index < count; ++index) {
        const Vec2d& point = points[index];
        const Vec2d& best = points[leftmost];
        if (point.x < best.x || (point.x == best.x && point.y < best.y)) {
            leftmost = index;
        }
    }

    usize onHull = leftmost;
    usize end = 0;
    do {
        if (out.Size() >= count) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto pushed = out.TryPushBack(static_cast<int32>(onHull)); !pushed) {
            out.Clear();
            return pushed;
        }

        // 지난 껍질 꼭짓점에서 후보로 가는 선의 '왼쪽' 점을 고른다(UE 판정 그대로).
        end = 0;
        const Vec2d& last = points[static_cast<usize>(out.Last())];
        for (usize candidate = 1; candidate < count; ++candidate) {
            if (end == onHull ||
                ConvexHull2DDeterminant(points[end], last, points[candidate]) < 0.0) {
                end = candidate;
            }
        }

        onHull = end;
    } while (end != leftmost);

    return Result<void>::Success();
}

} // namespace rocks
