#include <Core/Math/MathUtility.h>
#include <GraphView/GraphWireCurve.h>

namespace rocks::editor {

namespace {

// 반으로 나누는 점 수 상한이다(깊이 8이면 선분 256개 + 시작점).
constexpr usize WireMaxFlattenPoints = (usize(1) << MaxWireSubdivisionDepth) + 1;
// 판정하지 않은 거리다(bbox 밖).
constexpr float WireFarDistanceSquared = 3.402823466e+38f;
// hover 표본 점 수 상한이다(곡선 표본 선분 + 1과 꺾은선 점 수 중 큰 쪽).
constexpr usize WireHoverCurveSamples = static_cast<usize>(GraphWireHoverSegments) + 1;
constexpr usize WireHoverMaxSamples =
    GraphWireLineMaxPoints > WireHoverCurveSamples ? GraphWireLineMaxPoints : WireHoverCurveSamples;

float LengthSquared(Vec2 value) noexcept {
    return value.x * value.x + value.y * value.y;
}

bool FiniteCurve(const GraphWireCurve& curve) noexcept {
    for (const Vec2& point : curve.points) {
        if (!math::IsFinite(point.x) || !math::IsFinite(point.y)) {
            return false;
        }
    }

    return math::IsFinite(curve.cornerRadius);
}

float WireSegmentLength(Vec2 from, Vec2 to) noexcept {
    return math::Sqrt(LengthSquared(to - from));
}

// 꺾은선을 둥근 꺾임까지 나눈 점을 out에 채우고 수를 낸다(out은 GraphWireLineMaxPoints 칸
// 이상). 꺾임 반경은 이웃 두 선분 길이의 절반 이하로 줄이고(가운데 선분을 두 꺾임이 나눠 쓴다),
// 둥근 꺾임은 꺾임 점을 제어점으로 둔 2차 Bezier다(꺾은선 네 점 상자 안에 머문다). 같은 점이
// 이어지면 하나만 넣는다.
usize BuildWireLinePoints(const GraphWireCurve& line, Vec2* out, usize capacity) noexcept {
    usize count = 0;
    const auto push = [&](Vec2 point) noexcept {
        if (count < capacity && (count == 0 || !(out[count - 1] == point))) {
            out[count++] = point;
        }
    };

    push(line.points[0]);
    for (usize corner = 1; corner <= 2; ++corner) {
        const Vec2 before = line.points[corner - 1];
        const Vec2 at = line.points[corner];
        const Vec2 after = line.points[corner + 1];
        const float inLength = WireSegmentLength(before, at);
        const float outLength = WireSegmentLength(at, after);
        const float radius =
            math::Max(0.0f, math::Min(line.cornerRadius, math::Min(inLength, outLength) * 0.5f));
        if (radius <= 0.0f) {
            push(at);
            continue;
        }

        const Vec2 from = at - (at - before) * (radius / inLength);
        const Vec2 to = at + (after - at) * (radius / outLength);
        for (int32 step = 0; step <= GraphWireLineCornerSegments; ++step) {
            const float s = static_cast<float>(step) / GraphWireLineCornerSegments;
            const float u = 1.0f - s;
            push(from * (u * u) + at * (2.0f * u * s) + to * (s * s));
        }
    }

    push(line.points[3]);
    return count;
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

GraphWireCurve ComputeWireLine(Vec2 start, Vec2 end, float stub, float cornerRadius,
                               nodegraph::PinDirection startDirection,
                               nodegraph::PinDirection endDirection) noexcept {
    const float length = math::Max(stub, 0.0f);
    const float startSign = startDirection == nodegraph::PinDirection::Output ? 1.0f : -1.0f;
    const float endSign = endDirection == nodegraph::PinDirection::Input ? -1.0f : 1.0f;
    GraphWireCurve line;
    line.shape = GraphWireShape::Line;
    line.cornerRadius = math::Max(cornerRadius, 0.0f);
    line.points[0] = start;
    line.points[1] = Vec2{start.x + startSign * length, start.y};
    line.points[2] = Vec2{end.x + endSign * length, end.y};
    line.points[3] = end;
    return line;
}

GraphWireCurve ComputeWirePath(Vec2 start, Vec2 end, const GraphWireForm& form,
                               nodegraph::PinDirection startDirection,
                               nodegraph::PinDirection endDirection) noexcept {
    if (form.shape == GraphWireShape::Line) {
        return ComputeWireLine(start, end, GraphWireLineStub * form.zoom,
                               GraphWireLineCornerRadius * form.zoom, startDirection, endDirection);
    }

    return ComputeWireCurve(start, end, startDirection, endDirection);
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
    if (curve.shape == GraphWireShape::Line) {
        float total = 0.0f;
        for (usize index = 0; index < 3; ++index) {
            total += WireSegmentLength(curve.points[index], curve.points[index + 1]);
        }

        float remaining = math::Clamp(t, 0.0f, 1.0f) * total;
        for (usize index = 0; index < 3; ++index) {
            const float length = WireSegmentLength(curve.points[index], curve.points[index + 1]);
            if (remaining <= length && length > 0.0f) {
                return curve.points[index] +
                       (curve.points[index + 1] - curve.points[index]) * (remaining / length);
            }

            remaining -= length;
        }

        return curve.points[3];
    }

    const float u = 1.0f - t;
    const float b0 = u * u * u;
    const float b1 = 3.0f * u * u * t;
    const float b2 = 3.0f * u * t * t;
    const float b3 = t * t * t;
    return curve.points[0] * b0 + curve.points[1] * b1 + curve.points[2] * b2 +
           curve.points[3] * b3;
}

Box2<float> ComputeWireBounds(const GraphWireCurve& curve) noexcept {
    if (curve.shape == GraphWireShape::Line) {
        Vec2 low = curve.points[0];
        Vec2 high = curve.points[0];
        for (const Vec2& point : curve.points) {
            low = {math::Min(low.x, point.x), math::Min(low.y, point.y)};
            high = {math::Max(high.x, point.x), math::Max(high.y, point.y)};
        }

        return Box2<float>(low, high);
    }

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

    // 한쪽 끝만 뒤집히면 두 접선이 같은 쪽으로 밀어 가운데가 더 나온다.
    if ((startTangent.x > 0.0f) != (endTangent.x > 0.0f)) {
        const float push = math::Max(math::Abs(startTangent.x), math::Abs(endTangent.x)) *
                           GraphWireFoldedBoundsFactor;
        if (startTangent.x > 0.0f) {
            high.x = math::Max(high.x, math::Max(curve.points[0].x, curve.points[3].x) + push);
        } else {
            low.x = math::Min(low.x, math::Min(curve.points[0].x, curve.points[3].x) - push);
        }
    }

    return Box2<float>(low, high);
}

Box2<float> ComputeWireGraphBounds(Vec2 start, Vec2 end, nodegraph::PinDirection startDirection,
                                   nodegraph::PinDirection endDirection) noexcept {
    // 접선은 패널 거리를 상한까지 자른 값이라 그래프 단위로는 자르지 않은 값을 넘지 않는다.
    const bool forward = end.x >= start.x;
    const Vec2 delta{math::Abs(end.x - start.x), math::Abs(end.y - start.y)};
    const float horizontal = forward ? GraphWireForwardTangentFromHorizontal.x
                                     : GraphWireBackwardTangentFromHorizontal.x;
    const float vertical =
        forward ? GraphWireForwardTangentFromVertical.x : GraphWireBackwardTangentFromVertical.x;
    // 출력에서 나가 입력으로 드는 선과 두 끝이 다 뒤집힌 선은 접선이 서로 반대쪽으로 민다.
    const float factor =
        startDirection != endDirection ? GraphWireTangentBoundsFactor : GraphWireFoldedBoundsFactor;
    const float push =
        math::Max((delta.x * horizontal + delta.y * vertical) * factor, GraphWireLineStub);
    return Box2<float>({math::Min(start.x, end.x) - push, math::Min(start.y, end.y)},
                       {math::Max(start.x, end.x) + push, math::Max(start.y, end.y)});
}

Result<void> FlattenWireCurve(const GraphWireCurve& curve, Array<Vec2>& out) noexcept {
    out.Clear();
    if (!FiniteCurve(curve)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (curve.shape == GraphWireShape::Line) {
        Vec2 points[GraphWireLineMaxPoints];
        const usize count = BuildWireLinePoints(curve, points, GraphWireLineMaxPoints);
        return out.TryAppend(Span<const Vec2>(points, count));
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

    // 곡선은 17점, 꺾은선은 둥근 꺾임까지 나눈 점이다.
    Vec2 samples[WireHoverMaxSamples];
    usize sampleCount = 0;
    if (curve.shape == GraphWireShape::Line) {
        sampleCount = BuildWireLinePoints(curve, samples, WireHoverMaxSamples);
    } else {
        for (int32 step = 0; step <= GraphWireHoverSegments; ++step) {
            samples[sampleCount++] =
                EvaluateWireCurve(curve, static_cast<float>(step) / GraphWireHoverSegments);
        }
    }

    Vec2 closest = curve.points[0];
    float best = WireFarDistanceSquared;
    for (usize index = 1; index < sampleCount; ++index) {
        const Vec2 candidate = ClosestOnSegment(point, samples[index - 1], samples[index]);
        const float distance = LengthSquared(point - candidate);
        if (distance < best) {
            best = distance;
            closest = candidate;
        }
    }

    if (sampleCount == 1) {
        best = LengthSquared(point - samples[0]);
    }

    result.distanceSquared = best;
    result.startDistanceSquared = LengthSquared(curve.points[0] - closest);
    result.endDistanceSquared = LengthSquared(curve.points[3] - closest);
    result.hover = best < trigger * trigger;
    result.closeToSpline = best < close * close;
    return result;
}

} // namespace rocks::editor
