#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/VectorUtility.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>
#include <math.h>
#include <stdio.h>

// 휘는 메시의 변형 계산 시험이다(Docs/Design/EngineRuntime 46.10절 시험 1·2): 곧은 곡선, 단면,
// roll·offset·배율, 범위 밖 잇기, 경계 값, 퇴화, UE 식 참조 구현과의 대조, 휜 상자.
using namespace rocks;
namespace spline_mesh_curve_tests_file {

namespace {

constexpr double Tolerance = 1.0e-9;
constexpr double HalfPi = math::Pi<double> * 0.5;
// 시험 메시 상자다: 진행 축 0–100, 단면 반폭 20과 5(cm).
constexpr double MeshLength = 100.0;
constexpr double MeshHalfWidth = 20.0;
constexpr double MeshHalfHeight = 5.0;
constexpr uint64 RandomSeed = 46;
constexpr int32 RandomCurves = 200;
constexpr int32 PointsPerCurve = 20;

double AxisOf(const Vec3d& value, SplineMeshAxis axis) noexcept {
    return axis == SplineMeshAxis::X ? value.x : (axis == SplineMeshAxis::Y ? value.y : value.z);
}

ComponentBounds SlabBounds() noexcept {
    ComponentBounds bounds;
    bounds.origin = Vec3d(MeshLength * 0.5, 0.0, 0.0);
    bounds.boxExtent = Vec3d(MeshLength * 0.5, MeshHalfWidth, MeshHalfHeight);
    bounds.sphereRadius = bounds.boxExtent.Length();
    return bounds;
}

// 진행 축마다 0–100인 상자다.
ComponentBounds BoundsAlong(SplineMeshAxis axis) noexcept {
    ComponentBounds bounds;
    bounds.origin = Vec3d(axis == SplineMeshAxis::X ? MeshLength * 0.5 : 0.0,
                          axis == SplineMeshAxis::Y ? MeshLength * 0.5 : 0.0,
                          axis == SplineMeshAxis::Z ? MeshLength * 0.5 : 0.0);
    bounds.boxExtent = Vec3d::Splat(MeshLength * 0.5);
    bounds.sphereRadius = bounds.boxExtent.Length();
    return bounds;
}

SplineMeshCurve CurveOf(const SplineMeshParams& params, bool smooth = false,
                        double boundaryMin = 0.0, double boundaryMax = 0.0) noexcept {
    return SplineMeshCurve(params, Vec3d::UnitZ(), SplineMeshAxis::X, smooth, boundaryMin,
                           boundaryMax, SlabBounds(), SlabBounds());
}

bool Near(double value, double expected, double tolerance = Tolerance) noexcept {
    const bool same = fabs(value - expected) <= tolerance;
    if (!same) {
        printf("  %.12g, expected %.12g\n", value, expected);
    }

    return same;
}

bool NearVector(const Vec3d& value, const Vec3d& expected, double tolerance = Tolerance) noexcept {
    const bool same = (value - expected).GetAbs().MaxAbsComponent() <= tolerance;
    if (!same) {
        printf("  (%.9g, %.9g, %.9g), expected (%.9g, %.9g, %.9g)\n", value.x, value.y, value.z,
               expected.x, expected.y, expected.z);
    }

    return same;
}

bool IsFiniteVector(const Vec3d& value) noexcept {
    return isfinite(value.x) && isfinite(value.y) && isfinite(value.z);
}

bool Contains(const ComponentBounds& bounds, const Vec3d& point, double slack) noexcept {
    const Vec3d outside = (point - bounds.origin).GetAbs() - bounds.boxExtent;
    const bool inside = outside.x <= slack && outside.y <= slack && outside.z <= slack;
    if (!inside) {
        printf("  (%.6f, %.6f, %.6f) lies outside by (%.6f, %.6f, %.6f)\n", point.x, point.y,
               point.z, outside.x, outside.y, outside.z);
    }

    return inside;
}

// --- UE 식을 그대로 옮긴 참조 구현(SplineMeshSceneProxyDesc.cpp:55–159) ---

Vec3d UePosition(const SplineMeshParams& params, double a) noexcept {
    const double a2 = a * a;
    const double a3 = a2 * a;
    return params.startPos * ((2.0 * a3) - (3.0 * a2) + 1.0) +
           params.startTangent * (a3 - (2.0 * a2) + a) + params.endTangent * (a3 - a2) +
           params.endPos * ((-2.0 * a3) + (3.0 * a2));
}

Vec3d UeTangent(const SplineMeshParams& params, double a) noexcept {
    const Vec3d c = (params.startPos * 6.0) + (params.startTangent * 3.0) +
                    (params.endTangent * 3.0) - (params.endPos * 6.0);
    const Vec3d d = (params.startPos * -6.0) - (params.startTangent * 4.0) -
                    (params.endTangent * 2.0) + (params.endPos * 6.0);
    const Vec3d e = params.startTangent;
    return (c * (a * a)) + (d * a) + e;
}

Vec3d UeSafeNormal(const Vec3d& value) noexcept {
    const double squared = Dot(value, value);
    return squared < 1.0e-8 ? Vec3d::Zero() : value * (1.0 / sqrt(squared));
}

// 자리 alpha의 단면에 단면 좌표 (first, second)를 놓은 점이다. first와 second는 배치 전의 두 단면
// 축(UE XVec·YVec) 값이다.
Vec3d UePoint(const SplineMeshParams& params, const Vec3d& up, bool smooth, double alpha,
              double minT, double maxT, double first, double second) noexcept {
    Vec3d position;
    Vec3d direction;
    if (alpha < minT) {
        const Vec3d tangent = UeTangent(params, minT);
        position = UePosition(params, minT) + tangent * (alpha - minT);
        direction = UeSafeNormal(tangent);
    } else if (alpha > maxT) {
        const Vec3d tangent = UeTangent(params, maxT);
        position = UePosition(params, maxT) + tangent * (alpha - maxT);
        direction = UeSafeNormal(tangent);
    } else {
        position = UePosition(params, alpha);
        direction = UeSafeNormal(UeTangent(params, alpha));
    }

    double blend = alpha;
    if (smooth) {
        blend = alpha <= 0.0 ? 0.0 : (alpha >= 1.0 ? 1.0 : alpha * alpha * (3.0 - 2.0 * alpha));
    }

    const Vec3d baseX = UeSafeNormal(Cross(up, direction));
    const Vec3d baseY = UeSafeNormal(Cross(direction, baseX));
    const double offsetX = params.startOffset.x * (1.0 - blend) + params.endOffset.x * blend;
    const double offsetY = params.startOffset.y * (1.0 - blend) + params.endOffset.y * blend;
    const double roll = params.startRoll * (1.0 - blend) + params.endRoll * blend;
    const double scaleX = params.startScale.x * (1.0 - blend) + params.endScale.x * blend;
    const double scaleY = params.startScale.y * (1.0 - blend) + params.endScale.y * blend;
    const Vec3d x = baseX * cos(roll) - baseY * sin(roll);
    const Vec3d y = baseY * cos(roll) + baseX * sin(roll);
    return position + baseX * offsetX + baseY * offsetY + x * (first * scaleX) +
           y * (second * scaleY);
}

double Between(RandomStream& random, double low, double high) noexcept {
    constexpr double Steps = 4294967295.0;
    return low + (high - low) * (static_cast<double>(random.NextUInt32()) / Steps);
}

Vec3d RandomVector(RandomStream& random, double reach) noexcept {
    const double x = Between(random, -reach, reach);
    const double y = Between(random, -reach, reach);
    return Vec3d(x, y, Between(random, -reach, reach));
}

Vec2d RandomPair(RandomStream& random, double low, double high) noexcept {
    const double x = Between(random, low, high);
    return Vec2d(x, Between(random, low, high));
}

SplineMeshParams RandomParams(RandomStream& random) noexcept {
    constexpr double Reach = 500.0;
    SplineMeshParams params;
    params.startPos = RandomVector(random, Reach);
    params.startTangent = RandomVector(random, Reach);
    params.endPos = RandomVector(random, Reach);
    params.endTangent = RandomVector(random, Reach);
    params.startScale = RandomPair(random, -2.0, 2.0);
    params.endScale = RandomPair(random, -2.0, 2.0);
    params.startOffset = RandomPair(random, -50.0, 50.0);
    params.endOffset = RandomPair(random, -50.0, 50.0);
    params.startRoll = Between(random, -math::Pi<double>, math::Pi<double>);
    params.endRoll = Between(random, -math::Pi<double>, math::Pi<double>);
    return params;
}

} // namespace

// 기본값의 곡선은 0–100 메시를 그대로 둔다. 세 진행 축 모두 up이 단면의 둘째 축이면 항등이다.
TEST(SplineMesh_StraightCurveKeepsPoints) {
    const Vec3d points[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 20.0, -5.0),
                            Vec3d(37.0, -20.0, 5.0)};
    const Vec3d directions[] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
    // (앞, 오른쪽, 위)가 (X, Y, Z)·(Y, Z, X)·(Z, X, Y)로 순환한다.
    const Vec3d ups[] = {Vec3d::UnitZ(), Vec3d::UnitX(), Vec3d::UnitY()};
    const SplineMeshAxis axes[] = {SplineMeshAxis::X, SplineMeshAxis::Y, SplineMeshAxis::Z};
    for (usize index = 0; index < 3; ++index) {
        SplineMeshParams params;
        params.endPos = directions[index] * MeshLength;
        params.startTangent = params.endTangent = params.endPos;
        const SplineMeshCurve curve(params, ups[index], axes[index], false, 0.0, 0.0,
                                    BoundsAlong(axes[index]), BoundsAlong(axes[index]));
        CHECK(curve.ForwardAxis() == axes[index]);
        CHECK(curve.MinRatio() == 0.0 && curve.MaxRatio() == 1.0);
        CHECK(!curve.IsMirroredAt(MeshLength * 0.5));
        for (const Vec3d& point : points) {
            CHECK(NearVector(curve.DeformPoint(point), point));
        }
    }
}

// 양 끝의 단면은 접선을 보고 양 끝 위치에 놓인다. roll, offset, 배율이 단면의 두 축에 듣는다.
TEST(SplineMesh_SectionValues) {
    SplineMeshParams params;
    params.startPos = Vec3d(10.0, 20.0, 30.0);
    params.startTangent = Vec3d(0.0, 200.0, 0.0);
    params.endPos = Vec3d(210.0, 220.0, 30.0);
    params.endTangent = Vec3d(200.0, 0.0, 0.0);
    const SplineMeshCurve turning = CurveOf(params);
    // 시작은 +Y를 보므로 오른쪽이 −X다.
    CHECK(NearVector(turning.DeformPoint(Vec3d(0.0, 20.0, 5.0)), Vec3d(-10.0, 20.0, 35.0)));
    CHECK(NearVector(turning.DeformPoint(Vec3d(100.0, 20.0, 5.0)), Vec3d(210.0, 240.0, 35.0)));

    SplineMeshParams rolled;
    rolled.startRoll = rolled.endRoll = HalfPi;
    CHECK(NearVector(CurveOf(rolled).DeformPoint(Vec3d(50.0, 10.0, 0.0)), Vec3d(50.0, 0.0, -10.0)));
    CHECK(NearVector(CurveOf(rolled).DeformPoint(Vec3d(50.0, 0.0, 10.0)), Vec3d(50.0, 10.0, 0.0)));

    // offset은 돌리기 전 축을 따른다.
    rolled.startOffset = Vec2d(5.0, 7.0);
    rolled.endOffset = Vec2d(15.0, 27.0);
    CHECK(NearVector(CurveOf(rolled).DeformPoint(Vec3d(0.0, 0.0, 0.0)), Vec3d(0.0, 5.0, 7.0)));
    CHECK(NearVector(CurveOf(rolled).DeformPoint(Vec3d(50.0, 0.0, 0.0)), Vec3d(50.0, 10.0, 17.0)));

    SplineMeshParams scaled;
    scaled.endScale = Vec2d(3.0, 2.0);
    CHECK(NearVector(CurveOf(scaled).DeformPoint(Vec3d(25.0, 10.0, 4.0)), Vec3d(25.0, 15.0, 5.0)));
    // smoothstep(0.25) = 0.15625.
    CHECK(NearVector(CurveOf(scaled, true).DeformPoint(Vec3d(25.0, 10.0, 4.0)),
                     Vec3d(25.0, 13.125, 4.625)));
    CHECK(Near(CurveOf(scaled).SliceAt(100.0).MaxAbsScale(), 3.0));
}

// 경계 값이 메시 상자보다 좁으면 곡선이 양 끝 밖으로 이어지고, 상자 밖의 점은 끝의 접선을 따라
// 곧게 간다. 범위는 [−4, 4]로 자르고 뒤집힌 경계도 같은 범위를 준다.
TEST(SplineMesh_BoundariesAndExtrapolation) {
    SplineMeshParams params;
    params.endTangent = Vec3d(100.0, 0.0, 80.0);
    params.endPos = Vec3d(100.0, 0.0, 40.0);
    const SplineMeshCurve inside = CurveOf(params, false, 25.0, 75.0);
    CHECK(Near(inside.MinRatio(), -0.5) && Near(inside.MaxRatio(), 1.5));
    CHECK(Near(inside.RatioAlong(50.0), 0.5));
    CHECK(NearVector(inside.DeformPoint(Vec3d(75.0, 0.0, 0.0)), params.endPos));
    CHECK(NearVector(inside.SliceAtRatio(1.5).origin, UePosition(params, 1.5)));
    CHECK(NearVector(inside.SliceAtRatio(2.0).origin,
                     UePosition(params, 1.5) + UeTangent(params, 1.5) * 0.5));
    CHECK(NearVector(inside.SliceAtRatio(-1.0).origin,
                     UePosition(params, -0.5) - UeTangent(params, -0.5) * 0.5));

    const SplineMeshCurve narrow = CurveOf(params, false, 49.0, 51.0);
    CHECK(narrow.MinRatio() == -SplineMeshCurve::MaxExtrapolation);
    CHECK(narrow.MaxRatio() == SplineMeshCurve::MaxExtrapolation);

    const SplineMeshCurve reversed = CurveOf(params, false, 75.0, 25.0);
    CHECK(Near(reversed.MinRatio(), -0.5) && Near(reversed.MaxRatio(), 1.5));
    CHECK(Near(reversed.RatioAlong(75.0), 0.0) && Near(reversed.RatioAlong(25.0), 1.0));
}

// 퇴화한 입력도 유한한 값을 준다: 두께 0 상자, up과 나란한 진행 방향, 길이 0 접선.
TEST(SplineMesh_DegenerateInputsStayFinite) {
    const SplineMeshParams defaults;
    const SplineMeshCurve empty(defaults, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0,
                                ComponentBounds{}, ComponentBounds{});
    CHECK(empty.RatioAlong(30.0) == 0.0);
    CHECK(NearVector(empty.DeformPoint(Vec3d(30.0, 4.0, 5.0)), Vec3d(0.0, 4.0, 5.0)));

    // 나란하면 단면이 곡선 위의 점으로 준다(ERD237).
    SplineMeshParams vertical;
    vertical.endPos = vertical.startTangent = vertical.endTangent = Vec3d(0.0, 0.0, 100.0);
    const SplineMeshCurve upright = CurveOf(vertical);
    CHECK(NearVector(upright.DeformPoint(Vec3d(50.0, 20.0, 5.0)), Vec3d(0.0, 0.0, 50.0)));
    const Transform placed = upright.SliceAt(50.0).ToTransform();
    CHECK(NearVector(placed.rotation.RotateVector(Vec3d::UnitX()), Vec3d::UnitZ()));

    // 계산 잔차만큼 기운 방향도 나란한 것으로 본다(안쪽 단면만 펼쳐지지 않는다).
    vertical.endPos.x = 1.0e-13;
    const SplineMeshCurve leaning = CurveOf(vertical);
    CHECK(NearVector(leaning.DeformPoint(Vec3d(50.0, 20.0, 5.0)), Vec3d(0.0, 0.0, 50.0)));
    // 눈에 보이게 기울면 단면이 선다.
    vertical.endPos.x = 1.0;
    const Vec3d side = CurveOf(vertical).DeformPoint(Vec3d(50.0, 20.0, 0.0));
    CHECK(Near((side - CurveOf(vertical).DeformPoint(Vec3d(50.0, 0.0, 0.0))).Length(), 20.0));

    SplineMeshParams still;
    still.endPos = still.startTangent = still.endTangent = Vec3d::Zero();
    const SplineMeshCurve point = CurveOf(still);
    CHECK(NearVector(point.DeformPoint(Vec3d(50.0, 20.0, 5.0)), Vec3d::Zero()));
    CHECK(IsFiniteVector(point.DeformBounds().boxExtent));
    CHECK(NearVector(point.SliceAt(50.0).ToTransform().rotation.RotateVector(Vec3d::UnitX()),
                     Vec3d::UnitX()));
}

// 단면을 Transform으로 바꾼 값이 같은 점을 준다.
TEST(SplineMesh_SliceTransformMatchesPoints) {
    RandomStream random(RandomSeed);
    const SplineMeshAxis axes[] = {SplineMeshAxis::X, SplineMeshAxis::Y, SplineMeshAxis::Z};
    for (int32 index = 0; index < RandomCurves; ++index) {
        const SplineMeshAxis axis = axes[index % 3];
        const SplineMeshCurve curve(RandomParams(random), Vec3d::UnitZ(), axis, index % 2 == 0, 0.0,
                                    0.0, BoundsAlong(axis), BoundsAlong(axis));
        const SplineMeshSlice slice = curve.SliceAtRatio(Between(random, 0.0, 1.0));
        const Vec3d local = RandomVector(random, 50.0);
        REQUIRE(NearVector(slice.ToTransform().TransformPoint(local), slice.TransformPoint(local),
                           1.0e-6));
    }
}

// 무작위 곡선에서 UE 식의 참조 구현과 같은 점을 준다: 진행 축 셋, smoothstep, 경계 값, 범위 밖.
TEST(SplineMesh_MatchesUeFormula) {
    RandomStream random(RandomSeed + 1);
    const SplineMeshAxis axes[] = {SplineMeshAxis::X, SplineMeshAxis::Y, SplineMeshAxis::Z};
    for (int32 index = 0; index < RandomCurves; ++index) {
        const SplineMeshParams params = RandomParams(random);
        const Vec3d up = UeSafeNormal(RandomVector(random, 1.0));
        const SplineMeshAxis axis = axes[index % 3];
        const bool smooth = index % 2 == 0;
        const bool hasBoundaries = index % 4 >= 2;
        const double low = hasBoundaries ? Between(random, -20.0, 40.0) : 0.0;
        const double high = hasBoundaries ? Between(random, 60.0, 120.0) : 0.0;
        const SplineMeshCurve curve(params, up, axis, smooth, low, high, BoundsAlong(axis),
                                    BoundsAlong(axis));
        const double first = hasBoundaries ? low : 0.0;
        const double range = hasBoundaries ? high - low : MeshLength;
        const double minT = hasBoundaries ? (0.0 - first) / range : 0.0;
        const double maxT = hasBoundaries ? (MeshLength - first) / range : 1.0;
        for (int32 sample = 0; sample < PointsPerCurve; ++sample) {
            // 상자 밖 50 cm까지 본다.
            const Vec3d point(Between(random, -50.0, 150.0), Between(random, -50.0, 150.0),
                              Between(random, -50.0, 150.0));
            const double alpha = (AxisOf(point, axis) - first) / range;
            const Vec3d expected =
                axis == SplineMeshAxis::X
                    ? UePoint(params, up, smooth, alpha, minT, maxT, point.y, point.z)
                    : (axis == SplineMeshAxis::Y
                           ? UePoint(params, up, smooth, alpha, minT, maxT, point.z, point.x)
                           : UePoint(params, up, smooth, alpha, minT, maxT, point.x, point.y));
            REQUIRE(NearVector(curve.DeformPoint(point), expected, 1.0e-6));
        }
    }
}

// 그 자리의 단면 배율 하나만 음수면 거울상이다. 뒤집힌 경계 값은 진행 축을 뒤집으므로 반대가 된다.
TEST(SplineMesh_MirroredWhereOneScaleIsNegative) {
    struct Case {
        Vec2d start;
        Vec2d end;
        // 메시의 앞(10 cm)과 뒤(90 cm)다.
        bool front;
        bool back;
    };

    const Case cases[] = {
        {Vec2d(1.0, 1.0), Vec2d(2.0, 3.0), false, false},
        {Vec2d(-1.0, 1.0), Vec2d(-2.0, 1.0), true, true},
        {Vec2d(1.0, -1.0), Vec2d(1.0, -0.5), true, true},
        {Vec2d(-1.0, -1.0), Vec2d(-1.0, -1.0), false, false},
        // 가운데서 뒤집히는 메시다.
        {Vec2d(-1.0, 1.0), Vec2d(1.0, 1.0), true, false},
        {Vec2d(-1.0, 1.0), Vec2d(1.0, -1.0), true, true},
        // 끝이 뾰족한 메시다.
        {Vec2d(-1.0, 1.0), Vec2d(-1.0, 0.0), true, true},
    };
    for (const Case& entry : cases) {
        SplineMeshParams params;
        params.startScale = entry.start;
        params.endScale = entry.end;
        const SplineMeshCurve curve = CurveOf(params);
        CHECK(curve.IsMirroredAt(10.0) == entry.front && curve.IsMirroredAt(90.0) == entry.back);
        // 거꾸로 따라가므로 메시의 앞이 곡선의 뒤에 놓인다.
        const SplineMeshCurve reversed = CurveOf(params, false, MeshLength, 0.0);
        CHECK(reversed.IsMirroredAt(10.0) != entry.back);
        CHECK(reversed.IsMirroredAt(90.0) != entry.front);
    }
}

// 방향 옮기기는 휜 자리의 접선과 같은 쪽이다(배율은 부호만). 뒤집힌 경계와 음수 배율, 축 셋에서
// 유한 차분과 견준다. roll과 offset이 바뀌면 진행 방향이 단면에 수직이 아니므로 고정한다.
TEST(SplineMesh_DeformsDirections) {
    constexpr double Step = 1.0e-4;
    constexpr double DirectionTolerance = 1.0e-4;
    const Vec2d scales[] = {Vec2d(1.0, 1.0), Vec2d(-2.0, 0.5), Vec2d(1.5, -1.0), Vec2d(-1.0, -3.0)};
    RandomStream random(RandomSeed);
    for (int32 index = 0; index < RandomCurves; ++index) {
        SplineMeshParams params = RandomParams(random);
        params.startOffset = params.endOffset = Vec2d();
        params.endRoll = params.startRoll;
        params.startScale = params.endScale = scales[index % 4];
        const auto axis = static_cast<SplineMeshAxis>(index % 3);
        const bool isReversed = index % 8 >= 4;
        const SplineMeshCurve curve(params, Vec3d::UnitZ(), axis, false,
                                    isReversed ? MeshLength : 0.0, isReversed ? 0.0 : MeshLength,
                                    BoundsAlong(axis), BoundsAlong(axis));
        const double distance = Between(random, MeshLength * 0.1, MeshLength * 0.9);
        const Vec3d units[3] = {Vec3d::UnitX(), Vec3d::UnitY(), Vec3d::UnitZ()};
        const auto forwardIndex = static_cast<usize>(axis);
        const Vec3d center = units[forwardIndex] * distance;
        Vec3d bent[3];
        for (usize unit = 0; unit < 3; ++unit) {
            const Vec3d ahead = curve.DeformPoint(center + units[unit] * Step);
            const Vec3d behind = curve.DeformPoint(center - units[unit] * Step);
            const Vec3d expected = UeSafeNormal((ahead - behind) * (1.0 / (2.0 * Step)));
            bent[unit] = curve.DeformDirection(distance, units[unit]);
            CHECK(NearVector(bent[unit], expected, DirectionTolerance));
        }

        // 거울상이면 세 축의 손방향이 바뀐다(쌍법선 부호를 바꾸는 근거다).
        const double handedness = Dot(Cross(bent[0], bent[1]), bent[2]);
        CHECK(Near(handedness, curve.IsMirroredAt(distance) ? -1.0 : 1.0, DirectionTolerance));
    }

    // 배율 0은 뒤집지 않는다. 진행 방향과 up이 나란하면 단면 방향은 0이다.
    SplineMeshParams flat;
    flat.startScale = flat.endScale = Vec2d(0.0, 1.0);
    CHECK(NearVector(CurveOf(flat).DeformDirection(10.0, Vec3d::UnitY()), Vec3d::UnitY()));
    const Vec2d flatScales[] = {Vec2d(0.0, 1.0), Vec2d(0.0, -1.0), Vec2d(1.0, 0.0),
                                Vec2d(-1.0, 0.0), Vec2d(0.0, 0.0)};
    for (const Vec2d& scale : flatScales) {
        flat.startScale = flat.endScale = scale;
        for (int32 round = 0; round < 2; ++round) {
            const bool isReversed = round == 1;
            const SplineMeshCurve curve(flat, Vec3d::UnitZ(), SplineMeshAxis::X, false,
                                        isReversed ? MeshLength : 0.0,
                                        isReversed ? 0.0 : MeshLength, SlabBounds(), SlabBounds());
            const Vec3d forward = curve.DeformDirection(10.0, Vec3d::UnitX());
            const Vec3d side = curve.DeformDirection(10.0, Vec3d::UnitY());
            const Vec3d up = curve.DeformDirection(10.0, Vec3d::UnitZ());
            CHECK(Near(Dot(Cross(forward, side), up), curve.IsMirroredAt(10.0) ? -1.0 : 1.0));
        }
    }

    SplineMeshParams upright;
    upright.startTangent = upright.endTangent = upright.endPos = Vec3d(0.0, 0.0, MeshLength);
    CHECK(NearVector(CurveOf(upright).DeformDirection(10.0, Vec3d::UnitX()), Vec3d::UnitZ()));
    CHECK(NearVector(CurveOf(upright).DeformDirection(10.0, Vec3d::UnitY()), Vec3d::Zero()));
}

// bounds 확장이 있는 메시는 확장하지 않은 상자로 곡선에 맞고, 휜 상자의 단면만 커진다.
TEST(SplineMesh_FitsSourceBounds) {
    ComponentBounds extended = SlabBounds();
    extended.origin.x = MeshLength;
    extended.boxExtent = Vec3d(MeshLength, MeshHalfWidth + 7.0, MeshHalfHeight);
    const SplineMeshCurve curve(SplineMeshParams(), Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0,
                                0.0, extended, SlabBounds());
    CHECK(Near(curve.RatioAlong(MeshLength), 1.0));
    const ComponentBounds bounds = curve.DeformBounds();
    CHECK(NearVector(bounds.origin, Vec3d(MeshLength * 0.5, 0.0, 0.0)));
    CHECK(
        NearVector(bounds.boxExtent, Vec3d(MeshLength * 0.5, MeshHalfWidth + 7.0, MeshHalfHeight)));
    // 경계 값의 범위도 확장하지 않은 상자로 잰다.
    const SplineMeshCurve bounded(SplineMeshParams(), Vec3d::UnitZ(), SplineMeshAxis::X, false,
                                  25.0, 75.0, extended, SlabBounds());
    CHECK(Near(bounded.MinRatio(), -0.5) && Near(bounded.MaxRatio(), 1.5));
}

// 휜 상자: 곧으면 메시 상자 그대로이고, 접선이 대칭인 활의 꼭대기(ERD238)와 S자의 두 극값이 든다.
TEST(SplineMesh_BoundsCoverBends) {
    const SplineMeshParams straight;
    const ComponentBounds same = CurveOf(straight).DeformBounds();
    CHECK(NearVector(same.origin, SlabBounds().origin));
    CHECK(NearVector(same.boxExtent, SlabBounds().boxExtent));
    CHECK(Near(same.sphereRadius, SlabBounds().sphereRadius));

    // z(A) = 200(A − A²)라 A = 0.5에서 50이고 그 단면은 곧게 선다.
    SplineMeshParams arch;
    arch.startTangent = Vec3d(100.0, 0.0, 200.0);
    arch.endTangent = Vec3d(100.0, 0.0, -200.0);
    const ComponentBounds arched = CurveOf(arch).DeformBounds();
    const double top = arched.origin.z + arched.boxExtent.z;
    CHECK(top >= 50.0 + MeshHalfHeight - Tolerance && top < 50.0 + MeshHalfHeight + 0.2);

    // z(A) = 200(2A³ − 3A² + A)라 극값이 ±19.245다.
    SplineMeshParams wave;
    wave.startTangent = wave.endTangent = Vec3d(100.0, 0.0, 200.0);
    const ComponentBounds waved = CurveOf(wave).DeformBounds();
    const double crest = 200.0 / (6.0 * sqrt(3.0));
    CHECK(waved.origin.z + waved.boxExtent.z >= crest + MeshHalfHeight - Tolerance);
    CHECK(waved.origin.z - waved.boxExtent.z <= -crest - MeshHalfHeight + Tolerance);
}

// 무작위 곡선(roll, 배율, offset, smoothstep, 경계 값으로 늘인 범위)의 모든 단면 귀퉁이가 휜 상자
// 안에 있다. 상자가 메시보다 쓸데없이 크지도 않다.
TEST(SplineMesh_BoundsHoldEverySection) {
    RandomStream random(RandomSeed + 2);
    constexpr double Slack = 1.0e-6;
    constexpr int32 Sections = 500;
    for (int32 index = 0; index < RandomCurves; ++index) {
        SplineMeshParams params = RandomParams(random);
        if (index % 8 == 0) {
            params.endRoll = params.startRoll + 40.0 * math::Pi<double>;
        }

        const bool hasBoundaries = index % 2 != 0;
        const SplineMeshCurve curve =
            CurveOf(params, index % 3 == 0, hasBoundaries ? 20.0 : 0.0, hasBoundaries ? 70.0 : 0.0);
        const ComponentBounds bounds = curve.DeformBounds();
        Vec3d low = curve.DeformPoint(Vec3d::Zero());
        Vec3d high = low;
        for (int32 sample = 0; sample <= Sections; ++sample) {
            const double distance = MeshLength * sample / Sections;
            for (uint32 corner = 0; corner < 4; ++corner) {
                const Vec3d point = curve.DeformPoint(
                    Vec3d(distance, (corner & 1u) != 0 ? MeshHalfWidth : -MeshHalfWidth,
                          (corner & 2u) != 0 ? MeshHalfHeight : -MeshHalfHeight));
                REQUIRE(Contains(bounds, point, Slack));
                low = ComponentMin(low, point);
                high = ComponentMax(high, point);
            }
        }

        REQUIRE(bounds.sphereRadius <= (high - low).Length() * 0.5 * 1.25);
    }
}

// 접선은 그대로인데 반 바퀴 도는 널빤지다. 양 끝 단면은 눕고 가운데 단면은 선다.
TEST(SplineMesh_BoundsHoldTwistedMiddle) {
    SplineMeshParams twisted;
    twisted.endRoll = math::Pi<double>;
    const double tallest = math::Max(MeshHalfWidth, MeshHalfHeight);
    const ComponentBounds bounds = CurveOf(twisted).DeformBounds();
    CHECK(bounds.boxExtent.y >= tallest - Tolerance && bounds.boxExtent.y < tallest * 1.1);
    CHECK(bounds.boxExtent.z >= tallest - Tolerance && bounds.boxExtent.z < tallest * 1.1);
}

// 진행 방향이 up 옆을 스치는 곡선이다. 스치는 거리가 가까울수록 단면이 짧은 구간에서 반 바퀴 돈다.
// 그 사이의 단면도 상자 안에 있고, 비켜난 단면도 같다.
TEST(SplineMesh_BoundsHoldSkimmedUp) {
    constexpr int32 Sections = 20000;
    for (const double miss : {100.0, 20.0, 3.0, 0.4, 0.05, 0.001, 0.0}) {
        for (const double offset : {0.0, 60.0}) {
            SplineMeshParams params;
            params.startTangent = Vec3d(200.0, 0.0, 100.0);
            params.endPos = Vec3d(0.0, miss, 100.0);
            params.endTangent = Vec3d(-200.0, 0.0, 100.0);
            params.startOffset = params.endOffset = Vec2d(offset, 0.0);
            const SplineMeshCurve curve = CurveOf(params);
            const ComponentBounds bounds = curve.DeformBounds();
            for (int32 sample = 0; sample <= Sections; ++sample) {
                const double distance = MeshLength * sample / Sections;
                for (uint32 corner = 0; corner < 4; ++corner) {
                    REQUIRE(
                        Contains(bounds,
                                 curve.DeformPoint(Vec3d(
                                     distance, (corner & 1u) != 0 ? MeshHalfWidth : -MeshHalfWidth,
                                     (corner & 2u) != 0 ? MeshHalfHeight : -MeshHalfHeight)),
                                 1.0e-6));
                }
            }

            // 곡선의 상자에 단면이 어느 쪽으로든 뻗는 길이를 더한 것보다 크지 않다.
            const double reach =
                offset + sqrt(MeshHalfWidth * MeshHalfWidth + MeshHalfHeight * MeshHalfHeight);
            CHECK(bounds.boxExtent.x <= 25.0 + reach * 1.25 &&
                  bounds.boxExtent.z <= 50.0 + reach * 1.25);
        }
    }
}

// 텍스처가 덮는 길이가 늘어난 배율이다: 곡선에서 가장 많이 늘어난 자리와 단면 배율 가운데 큰 값이고
// 1보다 작지 않다. 두께가 없는 메시는 단면만 본다.
TEST(SplineMesh_LargestStretch) {
    SplineMeshParams params;
    params.endPos = Vec3d(MeshLength, 0.0, 0.0);
    params.startTangent = params.endTangent = params.endPos;
    CHECK(Near(CurveOf(params).LargestStretch(), 1.0));

    params.endPos = Vec3d(MeshLength * 6.0, 0.0, 0.0);
    params.startTangent = params.endTangent = params.endPos;
    CHECK(Near(CurveOf(params).LargestStretch(), 6.0));
    // 메시가 곡선의 절반만 덮으면 그만큼만 늘어난다. 거꾸로 따라가도 같다.
    CHECK(Near(CurveOf(params, false, 0.0, MeshLength * 2.0).LargestStretch(), 3.0));
    CHECK(Near(CurveOf(params, false, MeshLength * 2.0, 0.0).LargestStretch(), 3.0));

    params.startScale = Vec2d(1.0, -9.0);
    CHECK(Near(CurveOf(params).LargestStretch(), 9.0));
    params.endPos = Vec3d(MeshLength * 0.1, 0.0, 0.0);
    params.startTangent = params.endTangent = params.endPos;
    params.startScale = Vec2d(0.5, 0.5);
    params.endScale = Vec2d(0.25, 0.25);
    CHECK(Near(CurveOf(params).LargestStretch(), 1.0));

    // 접선이 고르지 않으면 가장 많이 늘어난 자리로 정한다. 끝점 사이는 메시 길이와 같아도 시작에서
    // 다섯 배로 늘어난다.
    params = SplineMeshParams();
    params.endPos = Vec3d(MeshLength, 0.0, 0.0);
    params.startTangent = Vec3d(MeshLength * 5.0, 0.0, 0.0);
    params.endTangent = params.endPos;
    CHECK(Near(CurveOf(params).LargestStretch(), 5.0));
    // 끝에서만 늘어나는 곡선의 앞 절반을 덮는 메시는 그 절반만 본다.
    params.startTangent = params.endPos;
    params.endTangent = Vec3d(MeshLength * 5.0, 0.0, 0.0);
    CHECK(Near(CurveOf(params, false, 0.0, MeshLength * 2.0).LargestStretch(), 1.0));

    // 양 끝의 접선이 없으면 가운데가 가장 많이 늘어난다(3차 보간의 기울기 1.5배).
    params.startTangent = params.endTangent = Vec3d();
    params.endPos = Vec3d(MeshLength * 4.0, 0.0, 0.0);
    CHECK(Near(CurveOf(params).LargestStretch(), 6.0));

    // 반지름 100인 사분원에 가까운 곡선이다. 접선의 길이는 호를 고르게 나눈 것에 가깝다.
    constexpr double Radius = 100.0;
    params = SplineMeshParams();
    params.endPos = Vec3d(Radius, Radius, 0.0);
    params.startTangent = Vec3d(Radius * HalfPi, 0.0, 0.0);
    params.endTangent = Vec3d(0.0, Radius * HalfPi, 0.0);
    CHECK(Near(CurveOf(params).LargestStretch(), Radius * HalfPi / MeshLength, 0.02));

    ComponentBounds flat = SlabBounds();
    flat.boxExtent.x = 0.0;
    params.endScale = Vec2d(2.0, 1.0);
    const SplineMeshCurve sheet(params, Vec3d::UnitZ(), SplineMeshAxis::X, false, 0.0, 0.0, flat,
                                flat);
    CHECK(Near(sheet.LargestStretch(), 2.0));
}

} // namespace spline_mesh_curve_tests_file
