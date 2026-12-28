#include <Terrain/Splines/TerrainSplineGeometry.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>

// 지형 spline의 곡선과 폭의 계산이다(Docs/Design/Terrain 8.12.2절). 식과 자료형은 UE를 따른다:
// 자리는 double, 폭과 key는 float다.
namespace rocks {

namespace {

// 이보다 짧은 벡터는 방향이 없다(UE GetSafeNormal — 제곱 길이 1e-8).
constexpr double SplineMinDirectionLength = 1.0e-4;

// 두 직선이 나란한지 보는 허용 오차다(UE IsNearlyZero의 기본값).
constexpr float SplineNearlyZero = 1.0e-8f;

// 길이를 어림하는 토막 수다(UE UpdateSplinePoints).
constexpr int32 SplineLengthSections = 4;

// 곡선 위 한 자리의 폭들이다.
struct SplineWidths {
    float width = 0.0f;
    float layerWidth = 0.0f;
    float leftFalloff = 0.0f;
    float rightFalloff = 0.0f;
    float leftLayerFalloff = 0.0f;
    float rightLayerFalloff = 0.0f;
};

Vec3d SplineDirection(const Vec3d& vector) noexcept {
    return vector.NormalizedOr(Vec3d(), SplineMinDirectionLength);
}

// 가운데 자리, 앞쪽(단위 벡터이거나 0), roll(라디안)에서 좌우를 편다. 앞쪽이 곧게 위나 아래면 옆
// 방향이 없어 모든 자리가 가운데다(UE).
TerrainSplineCurvePoint SplineCrossSection(const Vec3d& center, const Vec3d& tangent, double roll,
                                           const SplineWidths& widths) noexcept {
    const Vec3d side = SplineDirection(Cross(tangent, Vec3d(0.0, 0.0, -1.0)));
    const Vec3d biNormal =
        side == Vec3d() ? side : Quatd::FromUnitAxisAngle(tangent, -roll).RotateVector(side);
    const auto at = [&](double distance) noexcept { return center + biNormal * distance; };
    TerrainSplineCurvePoint point;
    point.center = center;
    point.left = at(-static_cast<double>(widths.width));
    point.right = at(widths.width);
    point.falloffLeft = at(-static_cast<double>(widths.width + widths.leftFalloff));
    point.falloffRight = at(widths.width + widths.rightFalloff);
    point.layerLeft = at(-static_cast<double>(widths.layerWidth));
    point.layerRight = at(widths.layerWidth);
    point.layerFalloffLeft = at(-static_cast<double>(widths.layerWidth + widths.leftLayerFalloff));
    point.layerFalloffRight = at(widths.layerWidth + widths.rightLayerFalloff);
    return point;
}

// key 0–1의 값을 두 끝 사이의 코사인 비율로 바꾼다.
float SplineCosineRatio(float key) noexcept {
    return 0.5f - 0.5f * math::Cos(key * math::Pi<float>);
}

// 두 직선이 만나는 자리다(UE LineIntersect). 한 직선이거나 나란하면 둘째 직선의 가운데다.
Vec2d SplineLineMeeting(const Vec2d& firstStart, const Vec2d& firstEnd, const Vec2d& secondStart,
                        const Vec2d& secondEnd) noexcept {
    const Vec2d first = firstEnd - firstStart;
    const Vec2d second = secondEnd - secondStart;
    const Vec2d between = secondStart - firstStart;
    const float alongFirst = static_cast<float>(Cross(second, between));
    const float alongSecond = static_cast<float>(Cross(first, between));
    const float denominator = static_cast<float>(Cross(second, first));
    const bool isSameLine =
        math::Abs(alongFirst) <= SplineNearlyZero && math::Abs(alongSecond) <= SplineNearlyZero;
    if (isSameLine || math::Abs(denominator) <= SplineNearlyZero) {
        return (secondStart + secondEnd) * 0.5;
    }

    return firstStart + first * static_cast<double>(alongFirst / denominator);
}

} // namespace

TerrainSplinePlace TerrainSplineConnectionPlace(const TerrainSplinePointValues& point,
                                                const TerrainSplineSocket& socket) noexcept {
    TerrainSplinePlace place{point.location, point.rotation};
    if (socket.name.IsNone() || !point.HasMesh()) {
        return place;
    }

    const Transform3d placed = Transform3d::MultiplyDiscardShear(
        Transform3d(socket.rotation.ToQuaternion(), socket.location, Vec3d::One()),
        Transform3d(point.rotation.ToQuaternion(), point.location, point.meshScale));
    place.location = placed.translation;
    if (auto rotation = Rotator<double>::TryFromQuaternion(placed.rotation)) {
        place.rotation = rotation.Value().GetNormalized();
    }

    return place;
}

TerrainSplineCurvePoint TerrainSplinePointShape(const TerrainSplinePointValues& point) noexcept {
    return TerrainSplineConnectionShape(point, TerrainSplinePlace{point.location, point.rotation});
}

TerrainSplineCurvePoint TerrainSplineConnectionShape(const TerrainSplinePointValues& point,
                                                     const TerrainSplinePlace& place) noexcept {
    SplineWidths widths;
    widths.width = point.width;
    widths.layerWidth = point.width * point.layerWidthRatio;
    widths.leftFalloff = point.leftSideFalloffFactor * point.sideFalloff;
    widths.rightFalloff = point.rightSideFalloffFactor * point.sideFalloff;
    widths.leftLayerFalloff = point.leftSideLayerFalloffFactor * point.sideFalloff;
    widths.rightLayerFalloff = point.rightSideLayerFalloffFactor * point.sideFalloff;
    return SplineCrossSection(place.location, place.rotation.Vector(),
                              math::DegreesToRadians(place.rotation.roll), widths);
}

Result<void> BuildTerrainSplineCurve(const TerrainSplinePlace& start, const TerrainSplinePlace& end,
                                     float startTangentLength, float endTangentLength,
                                     InterpCurve<Vec3d>& curve) noexcept {
    if (!start.location.IsFinite() || !start.rotation.IsFinite() || !end.location.IsFinite() ||
        !end.rotation.IsFinite() || !math::IsFinite(startTangentLength) ||
        !math::IsFinite(endTangentLength)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    curve.Reset();
    curve.ClearLoopKey();
    const Vec3d leave = start.rotation.Vector() * static_cast<double>(startTangentLength);
    const Vec3d arrive = end.rotation.Vector() * -static_cast<double>(endTangentLength);
    if (auto added = curve.TryAddPoint(InterpCurvePoint<Vec3d>(0.0f, start.location, leave, leave,
                                                               InterpCurveMode::CurveUser));
        !added) {
        return Result<void>::Failure(added.Error());
    }

    if (auto added = curve.TryAddPoint(InterpCurvePoint<Vec3d>(1.0f, end.location, arrive, arrive,
                                                               InterpCurveMode::CurveUser));
        !added) {
        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

float ApproximateTerrainSplineLength(const InterpCurve<Vec3d>& curve, float start,
                                     float end) noexcept {
    double length = 0.0;
    Vec3d previous = curve.Eval(start);
    for (int32 section = 1; section <= SplineLengthSections; ++section) {
        const float fraction =
            static_cast<float>(section) / static_cast<float>(SplineLengthSections);
        const Vec3d next = curve.Eval(start + (end - start) * fraction);
        length += (next - previous).Length();
        previous = next;
    }

    return static_cast<float>(length);
}

float TerrainSplineCurveRollDegrees(const TerrainSplinePlace& place, float tangentLength,
                                    bool isEnd) noexcept {
    const bool isForward = (tangentLength > 0.0f) != isEnd;
    return static_cast<float>(isForward ? place.rotation.roll : -place.rotation.roll);
}

bool FixTerrainSplineSelfIntersection(Span<TerrainSplineCurvePoint> points,
                                      Vec3d TerrainSplineCurvePoint::* side) noexcept {
    const usize count = points.Size();
    usize reversedStart = IndexNone;
    for (usize index = 0; index < count; ++index) {
        bool isReversed = false;
        if (index + 1 < count) {
            const Vec3d direction =
                SplineDirection(points[index + 1].center - points[index].center);
            const Vec3d sideDirection =
                SplineDirection(points[index + 1].*side - points[index].*side);
            isReversed = Dot(sideDirection, direction) < 0.0;
        }

        if (isReversed) {
            reversedStart = reversedStart == IndexNone ? index : reversedStart;
            continue;
        }

        if (reversedStart == IndexNone) {
            continue;
        }

        // 거꾸로 간 구간의 앞은 끝 자리보다 앞이 될 때까지, 끝은 앞 자리를 지날 때까지 넓힌다.
        usize first = reversedStart;
        usize last = index;
        while (first > 0 && Dot(points[first].*side - points[first - 1].*side,
                                points[last].*side - points[first - 1].*side) < 0.0) {
            --first;
        }

        while (last + 1 < count && Dot(points[last].*side - points[last + 1].*side,
                                       points[first].*side - points[last + 1].*side) < 0.0) {
            ++last;
        }

        // 처음과 마지막 자리는 옮길 수 없다.
        if (first == 0 && last + 1 == count) {
            return false;
        }

        const auto flat = [&](usize point) noexcept {
            const Vec3d& position = points[point].*side;
            return Vec2d(position.x, position.y);
        };
        Vec2d meeting;
        if (first == 0) {
            meeting = flat(first);
            ++first;
        } else if (last + 1 == count) {
            meeting = flat(last);
            --last;
        } else {
            meeting = SplineLineMeeting(flat(first - 1), flat(first), flat(last + 1), flat(last));
        }

        for (usize point = first; point <= last; ++point) {
            (points[point].*side).x = meeting.x;
            (points[point].*side).y = meeting.y;
        }

        reversedStart = IndexNone;
        index = last;
    }

    return true;
}

Result<void> SampleTerrainSplineCurve(const InterpCurve<Vec3d>& curve, int32 subdivisions,
                                      const TerrainSplineProfile& profile,
                                      Array<TerrainSplineCurvePoint>& points) noexcept {
    points.Clear();
    if (subdivisions < 1) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    float startFraction = profile.startFalloffFraction;
    float endFraction = profile.endFalloffFraction;
    if (const float total = startFraction + endFraction; total > 1.0f) {
        startFraction /= total;
        endFraction /= total;
    }

    const float startRoll = math::DegreesToRadians(profile.startRollDegrees);
    const float endRoll = math::DegreesToRadians(profile.endRollDegrees);
    const auto sample = [&](float key) noexcept {
        const float ratio = SplineCosineRatio(key);
        const auto between = [ratio](float start, float end) noexcept {
            return start + ratio * (end - start);
        };
        SplineWidths widths;
        widths.width = between(profile.startWidth, profile.endWidth);
        widths.layerWidth = between(profile.startLayerWidth, profile.endLayerWidth);
        widths.leftFalloff = between(profile.startLeftFalloff, profile.endLeftFalloff);
        widths.rightFalloff = between(profile.startRightFalloff, profile.endRightFalloff);
        widths.leftLayerFalloff =
            between(profile.startLeftLayerFalloff, profile.endLeftLayerFalloff);
        widths.rightLayerFalloff =
            between(profile.startRightLayerFalloff, profile.endRightLayerFalloff);
        TerrainSplineCurvePoint point =
            SplineCrossSection(curve.Eval(key), SplineDirection(curve.EvalDerivative(key)),
                               between(startRoll, endRoll), widths);
        const float fromStart = startFraction > 0.0f ? key / startFraction : 1.0f;
        const float fromEnd = endFraction > 0.0f ? (1.0f - key) / endFraction : 1.0f;
        point.startEndFalloff = math::Min(fromStart, fromEnd);
        return point;
    };

    float previousKey = 0.0f;
    for (usize index = 0; index < curve.PointCount(); ++index) {
        const float key = curve.GetPoint(index).inValue;
        if (index > 0) {
            const float interval = key - previousKey;
            const int32 steps = math::CeilToInt32(interval * static_cast<float>(subdivisions));
            const float step = interval / static_cast<float>(steps);
            for (int32 substep = 1; substep < steps; ++substep) {
                const float at = previousKey + static_cast<float>(substep) * step;
                if (auto added = points.TryPushBack(sample(at)); !added) {
                    points.Clear();
                    return added;
                }
            }
        }

        if (auto added = points.TryPushBack(sample(key)); !added) {
            points.Clear();
            return added;
        }

        previousKey = key;
    }

    Vec3d TerrainSplineCurvePoint::* const sides[] = {&TerrainSplineCurvePoint::left,
                                                      &TerrainSplineCurvePoint::right,
                                                      &TerrainSplineCurvePoint::falloffLeft,
                                                      &TerrainSplineCurvePoint::falloffRight,
                                                      &TerrainSplineCurvePoint::layerLeft,
                                                      &TerrainSplineCurvePoint::layerRight,
                                                      &TerrainSplineCurvePoint::layerFalloffLeft,
                                                      &TerrainSplineCurvePoint::layerFalloffRight};
    for (Vec3d TerrainSplineCurvePoint::* const side : sides) {
        // 고칠 수 없는 겹침은 그대로 둔다(UE).
        (void)FixTerrainSplineSelfIntersection(
            Span<TerrainSplineCurvePoint>(points.Data(), points.Size()), side);
    }

    return Result<void>::Success();
}

Result<void> BuildTerrainSplineSegmentPoints(const TerrainSplineNetwork& network, usize segment,
                                             Array<TerrainSplineCurvePoint>& points) noexcept {
    points.Clear();
    if (segment >= network.segments.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainSplineSegmentValues& values = network.segments[segment];
    if (values.startPoint >= network.points.Size() || values.endPoint >= network.points.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainSplinePointValues& start = network.points[values.startPoint];
    const TerrainSplinePointValues& end = network.points[values.endPoint];
    if (!start.IsUsable() || !end.IsUsable()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainSplinePlace startPlace = TerrainSplineConnectionPlace(start, values.startSocket);
    const TerrainSplinePlace endPlace = TerrainSplineConnectionPlace(end, values.endSocket);
    InterpCurve<Vec3d> curve(TerrainAllocator());
    if (auto built = BuildTerrainSplineCurve(startPlace, endPlace, values.startTangentLength,
                                             values.endTangentLength, curve);
        !built) {
        return built;
    }

    const float length = ApproximateTerrainSplineLength(curve);
    if (!math::IsFinite(length)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto endFraction = [&](uint32 point, float endFalloff) noexcept {
        return network.ConnectionCount(point) > 1 || !(length > 0.0f) ? 0.0f : endFalloff / length;
    };
    TerrainSplineProfile profile;
    profile.startWidth = start.width;
    profile.endWidth = end.width;
    profile.startLayerWidth = start.width * start.layerWidthRatio;
    profile.endLayerWidth = end.width * end.layerWidthRatio;
    profile.startLeftFalloff = start.leftSideFalloffFactor * start.sideFalloff;
    profile.endLeftFalloff = end.leftSideFalloffFactor * end.sideFalloff;
    profile.startRightFalloff = start.rightSideFalloffFactor * start.sideFalloff;
    profile.endRightFalloff = end.rightSideFalloffFactor * end.sideFalloff;
    profile.startLeftLayerFalloff = start.leftSideLayerFalloffFactor * start.sideFalloff;
    profile.endLeftLayerFalloff = end.leftSideLayerFalloffFactor * end.sideFalloff;
    profile.startRightLayerFalloff = start.rightSideLayerFalloffFactor * start.sideFalloff;
    profile.endRightLayerFalloff = end.rightSideLayerFalloffFactor * end.sideFalloff;
    profile.startRollDegrees =
        TerrainSplineCurveRollDegrees(startPlace, values.startTangentLength, false);
    profile.endRollDegrees = TerrainSplineCurveRollDegrees(endPlace, values.endTangentLength, true);
    profile.startFalloffFraction = endFraction(values.startPoint, start.endFalloff);
    profile.endFalloffFraction = endFraction(values.endPoint, end.endFalloff);

    const float divisions = math::Ceil(length / TerrainSplineResolution);
    const int32 subdivisions = static_cast<int32>(
        math::Clamp(divisions, 1.0f, static_cast<float>(MaxTerrainSplineSubdivisions)));
    if (auto sampled = SampleTerrainSplineCurve(curve, subdivisions, profile, points); !sampled) {
        return sampled;
    }

    // 유한한 값의 합과 곱도 넘칠 수 있다.
    for (const TerrainSplineCurvePoint& point : points) {
        if (!point.HasFiniteEdges()) {
            points.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
