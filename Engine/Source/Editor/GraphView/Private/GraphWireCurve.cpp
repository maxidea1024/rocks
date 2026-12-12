#include <Core/Math/MathUtility.h>
#include <GraphView/GraphWireCurve.h>

namespace rocks::editor {

namespace {

// 반으로 나누는 점 수 상한이다(깊이 8이면 선분 256개 + 시작점).
constexpr usize WireMaxFlattenPoints = (usize(1) << MaxWireSubdivisionDepth) + 1;
// 판정하지 않은 거리다(bbox 밖).
constexpr float WireFarDistanceSquared = 3.402823466e+38f;

float LengthSquared(Vec2 value) noexcept {
    return value.x * value.x + value.y * value.y;
}

bool FiniteCurve(const GraphWireCurve& curve) noexcept {
    for (const Vec2& point : curve.points) {
        if (!math::IsFinite(point.x) || !math::IsFinite(point.y)) {
            return false;
        }
    }

    return true;
}

// 점 point와 선분 from–to 사이 거리²다.
float SegmentDistanceSquared(Vec2 point, Vec2 from, Vec2 to) noexcept {
    const Vec2 along = to - from;
    const float length = LengthSquared(along);
    if (length <= 0.0f) {
        return LengthSquared(point - from);
    }

    const Vec2 offset = point - from;
    const float t = math::Clamp((offset.x * along.x + offset.y * along.y) / length, 0.0f, 1.0f);
    return LengthSquared(point - (from + along * t));
}

// 점 point와 선분 from–to 사이 가장 가까운 점이다.
Vec2 ClosestOnSegment(Vec2 point, Vec2 from, Vec2 to) noexcept {
    const Vec2 along = to - from;
    const float length = LengthSquared(along);
    if (length <= 0.0f) {
        return from;
    }

    const Vec2 offset = point - from;
    const float t = math::Clamp((offset.x * along.x + offset.y * along.y) / length, 0.0f, 1.0f);
    return from + along * t;
}

// 제어점 둘이 현에서 허용 거리 안이면 평평하다.
bool Flat(const GraphWireCurve& curve) noexcept {
    const float tolerance = WireFlatnessTolerance * WireFlatnessTolerance;
    return SegmentDistanceSquared(curve.points[1], curve.points[0], curve.points[3]) <= tolerance &&
           SegmentDistanceSquared(curve.points[2], curve.points[0], curve.points[3]) <= tolerance;
}

// de Casteljau로 반으로 나눈다.
void Split(const GraphWireCurve& curve, GraphWireCurve& left, GraphWireCurve& right) noexcept {
    const Vec2 p01 = (curve.points[0] + curve.points[1]) * 0.5f;
    const Vec2 p12 = (curve.points[1] + curve.points[2]) * 0.5f;
    const Vec2 p23 = (curve.points[2] + curve.points[3]) * 0.5f;
    const Vec2 p012 = (p01 + p12) * 0.5f;
    const Vec2 p123 = (p12 + p23) * 0.5f;
    const Vec2 middle = (p012 + p123) * 0.5f;
    left.points[0] = curve.points[0];
    left.points[1] = p01;
    left.points[2] = p012;
    left.points[3] = middle;
    right.points[0] = middle;
    right.points[1] = p123;
    right.points[2] = p23;
    right.points[3] = curve.points[3];
}

Result<void> FlattenInto(const GraphWireCurve& curve, int32 depth, Array<Vec2>& out) noexcept {
    if (depth >= MaxWireSubdivisionDepth || Flat(curve)) {
        return out.TryPushBack(curve.points[3]);
    }

    GraphWireCurve left;
    GraphWireCurve right;
    Split(curve, left, right);
    if (auto flattened = FlattenInto(left, depth + 1, out); !flattened) {
        return flattened;
    }

    return FlattenInto(right, depth + 1, out);
}

} // namespace

Vec2 ComputeWireTangent(Vec2 start, Vec2 end) noexcept {
    const Vec2 delta = end - start;
    const bool forward = delta.x >= 0.0f;
    const float range = forward ? GraphWireForwardDeltaRange : GraphWireBackwardDeltaRange;
    const float tensionX = math::Min(math::Abs(delta.x), range);
    const float tensionY = math::Min(math::Abs(delta.y), range);
    if (forward) {
        return GraphWireForwardTangentFromHorizontal * tensionX +
               GraphWireForwardTangentFromVertical * tensionY;
    }

    return GraphWireBackwardTangentFromHorizontal * tensionX +
           GraphWireBackwardTangentFromVertical * tensionY;
}

GraphWireCurve ComputeWireCurve(Vec2 start, Vec2 end, nodegraph::PinDirection startDirection,
                                nodegraph::PinDirection endDirection) noexcept {
    const Vec2 tangent = ComputeWireTangent(start, end);
    const Vec2 startTangent =
        startDirection == nodegraph::PinDirection::Output ? tangent : tangent * -1.0f;
    const Vec2 endTangent =
        endDirection == nodegraph::PinDirection::Input ? tangent : tangent * -1.0f;
    GraphWireCurve curve;
    curve.points[0] = start;
    curve.points[1] = start + startTangent * (1.0f / 3.0f);
    curve.points[2] = end - endTangent * (1.0f / 3.0f);
    curve.points[3] = end;
    return curve;
}

Vec2 EvaluateWireCurve(const GraphWireCurve& curve, float t) noexcept {
    const float u = 1.0f - t;
    const float b0 = u * u * u;
    const float b1 = 3.0f * u * u * t;
    const float b2 = 3.0f * u * t * t;
    const float b3 = t * t * t;
    return curve.points[0] * b0 + curve.points[1] * b1 + curve.points[2] * b2 +
           curve.points[3] * b3;
}

Box2<float> ComputeWireBounds(const GraphWireCurve& curve) noexcept {
    // Hermite 접선은 T0 = 3(B1 − B0), T1 = 3(B3 − B2)다.
    const Vec2 startTangent = (curve.points[1] - curve.points[0]) * 3.0f;
    const Vec2 endTangent = (curve.points[3] - curve.points[2]) * 3.0f;
    const Vec2 candidates[] = {
        curve.points[0], curve.points[0] + startTangent * GraphWireTangentBoundsFactor,
        curve.points[3], curve.points[3] - endTangent * GraphWireTangentBoundsFactor};
    Vec2 low = candidates[0];
    Vec2 high = candidates[0];
    for (const Vec2& point : candidates) {
        low = {math::Min(low.x, point.x), math::Min(low.y, point.y)};
        high = {math::Max(high.x, point.x), math::Max(high.y, point.y)};
    }

    return Box2<float>(low, high);
}

Result<void> FlattenWireCurve(const GraphWireCurve& curve, Array<Vec2>& out) noexcept {
    out.Clear();
    if (!FiniteCurve(curve)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = out.TryReserve(WireMaxFlattenPoints); !reserved) {
        return reserved;
    }

    (void)out.TryPushBack(curve.points[0]);
    return FlattenInto(curve, 0, out);
}

GraphWireHover TestWireHover(const GraphWireCurve& curve, Vec2 point, float thickness) noexcept {
    GraphWireHover result;
    result.distanceSquared = WireFarDistanceSquared;
    result.startDistanceSquared = WireFarDistanceSquared;
    result.endDistanceSquared = WireFarDistanceSquared;
    const float trigger = GraphWireHoverTolerance + thickness * 0.5f;
    const float close = trigger + GraphWireCloseTolerance;

    // bbox를 close 거리만큼 넓힌 상자 밖이면 판정하지 않는다.
    const Box2<float> bounds = ComputeWireBounds(curve);
    const float dx = math::Max(math::Max(bounds.min.x - point.x, point.x - bounds.max.x), 0.0f);
    const float dy = math::Max(math::Max(bounds.min.y - point.y, point.y - bounds.max.y), 0.0f);
    if (dx * dx + dy * dy >= close * close) {
        return result;
    }

    Vec2 closest = curve.points[0];
    float best = WireFarDistanceSquared;
    Vec2 previous = EvaluateWireCurve(curve, 0.0f);
    for (int32 step = 1; step <= GraphWireHoverSegments; ++step) {
        const Vec2 next =
            EvaluateWireCurve(curve, static_cast<float>(step) / GraphWireHoverSegments);
        const Vec2 candidate = ClosestOnSegment(point, previous, next);
        const float distance = LengthSquared(point - candidate);
        if (distance < best) {
            best = distance;
            closest = candidate;
        }

        previous = next;
    }

    result.distanceSquared = best;
    result.startDistanceSquared = LengthSquared(curve.points[0] - closest);
    result.endDistanceSquared = LengthSquared(curve.points[3] - closest);
    result.hover = best < trigger * trigger;
    result.closeToSpline = best < close * close;
    return result;
}

} // namespace rocks::editor
