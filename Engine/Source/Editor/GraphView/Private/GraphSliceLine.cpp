#include <Core/Math/MathUtility.h>
#include <GraphView/GraphSliceLine.h>

namespace rocks::editor {

namespace {

// a → b에서 본 point의 쪽이다(왼쪽·오른쪽은 부호가 반대, 선 위면 0).
float SideOfSegment(Vec2 a, Vec2 b, Vec2 point) noexcept {
    return (b.x - a.x) * (point.y - a.y) - (b.y - a.y) * (point.x - a.x);
}

bool BoxesTouch(Vec2 a, Vec2 b, Vec2 c, Vec2 d) noexcept {
    return math::Max(a.x, b.x) >= math::Min(c.x, d.x) &&
           math::Max(c.x, d.x) >= math::Min(a.x, b.x) &&
           math::Max(a.y, b.y) >= math::Min(c.y, d.y) && math::Max(c.y, d.y) >= math::Min(a.y, b.y);
}

// 선분 a–b와 c–d가 만나는지다. 한 직선 위의 두 선분은 상자가 닿으면 만난 것이다.
bool SegmentsTouch(Vec2 a, Vec2 b, Vec2 c, Vec2 d) noexcept {
    if (!BoxesTouch(a, b, c, d)) {
        return false;
    }

    const float first = SideOfSegment(a, b, c);
    const float second = SideOfSegment(a, b, d);
    const float third = SideOfSegment(c, d, a);
    const float fourth = SideOfSegment(c, d, b);
    const bool apart = (first > 0.0f && second > 0.0f) || (first < 0.0f && second < 0.0f) ||
                       (third > 0.0f && fourth > 0.0f) || (third < 0.0f && fourth < 0.0f);
    return !apart;
}

} // namespace

Result<bool> SliceCrossesWire(const GraphSliceLine& line, const GraphWireCurve& curve,
                              Array<Vec2>& points) noexcept {
    if (line.start == line.end) {
        return Result<bool>::Success(false);
    }

    // 상자가 떨어져 있으면 나누지 않는다.
    const Box2<float> bounds = ComputeWireBounds(curve);
    if (!BoxesTouch(line.start, line.end, bounds.min, bounds.max)) {
        return Result<bool>::Success(false);
    }

    if (auto flattened = FlattenWireCurve(curve, points); !flattened) {
        return Result<bool>::Failure(flattened.Error());
    }

    for (usize index = 1; index < points.Size(); ++index) {
        if (SegmentsTouch(line.start, line.end, points[index - 1], points[index])) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks::editor
