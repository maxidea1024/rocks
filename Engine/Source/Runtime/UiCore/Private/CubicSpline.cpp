#include <Core/Math/MathUtility.h>
#include <UiCore/CubicSpline.h>

namespace rocks::ui {

namespace {

constexpr usize SplineMaxPoints = (usize(1) << MaxSplineSubdivisionDepth) + 1;

// 점 point와 선분 from–to 사이 거리²다.
float SplineChordDistanceSquared(Vec2 point, Vec2 from, Vec2 to) noexcept {
    const Vec2 along = to - from;
    const float length = Dot(along, along);
    const float t = length > 0 ? math::Clamp(Dot(point - from, along) / length, 0.0f, 1.0f) : 0.0f;
    const Vec2 offset = point - (from + along * t);
    return Dot(offset, offset);
}

Result<void> FlattenSplineInto(const CubicSpline& spline, float toleranceSquared, int32 depth,
                               Array<Vec2>& out) noexcept {
    const Vec2* p = spline.points;
    const bool flat = SplineChordDistanceSquared(p[1], p[0], p[3]) <= toleranceSquared &&
                      SplineChordDistanceSquared(p[2], p[0], p[3]) <= toleranceSquared;
    if (flat || depth >= MaxSplineSubdivisionDepth) {
        return out.TryPushBack(p[3]);
    }

    // de Casteljau로 반으로 나눈다.
    const Vec2 p01 = (p[0] + p[1]) * 0.5f;
    const Vec2 p12 = (p[1] + p[2]) * 0.5f;
    const Vec2 p23 = (p[2] + p[3]) * 0.5f;
    const Vec2 p012 = (p01 + p12) * 0.5f;
    const Vec2 p123 = (p12 + p23) * 0.5f;
    const Vec2 middle = (p012 + p123) * 0.5f;
    if (auto left =
            FlattenSplineInto({{p[0], p01, p012, middle}}, toleranceSquared, depth + 1, out);
        !left) {
        return left;
    }

    return FlattenSplineInto({{middle, p123, p23, p[3]}}, toleranceSquared, depth + 1, out);
}

} // namespace

CubicSpline CubicSpline::FromTangents(Vec2 start, Vec2 startTangent, Vec2 end,
                                      Vec2 endTangent) noexcept {
    return {{start, start + startTangent / 3.0f, end - endTangent / 3.0f, end}};
}

bool CubicSpline::IsFinite() const noexcept {
    return points[0].IsFinite() && points[1].IsFinite() && points[2].IsFinite() &&
           points[3].IsFinite();
}

Vec2 CubicSpline::Evaluate(float t) const noexcept {
    const float u = 1.0f - t;
    return points[0] * (u * u * u) + points[1] * (3.0f * u * u * t) +
           points[2] * (3.0f * u * t * t) + points[3] * (t * t * t);
}

Result<void> FlattenCubicSpline(const CubicSpline& spline, float tolerance,
                                Array<Vec2>& out) noexcept {
    out.Clear();
    if (!spline.IsFinite() || !math::IsFinite(tolerance) || tolerance <= 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = out.TryReserve(SplineMaxPoints); !reserved) {
        return reserved;
    }

    if (auto first = out.TryPushBack(spline.points[0]); !first) {
        return first;
    }

    return FlattenSplineInto(spline, tolerance * tolerance, 0, out);
}

} // namespace rocks::ui
