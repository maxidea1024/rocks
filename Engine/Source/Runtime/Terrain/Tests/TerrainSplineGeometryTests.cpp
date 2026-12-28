// 지형 spline의 곡선과 폭의 계산 시험이다(Docs/Design/Terrain 8.12.2절, 8.12.8절): UE
// ULandscapeSplineSegment::UpdateSplinePoints와 LandscapeSplineRaster::Pointify의 식을 닫힌 식으로
// 옮긴 참조와 점마다 대조하고, 끝 감쇠, 길이 0, 곧게 선 접선, 옆선이 겹친 곳을 본다.
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Platform/Memory.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplineShape.h>
#include <TestSupport/Test.h>

namespace rocks::test::terrain_spline_geometry_tests_file {

namespace {

// key와 폭이 float라 자리의 오차가 1e-3 cm쯤이다.
constexpr double GeometryTolerance = 1.0e-2;
constexpr float GeometryRatioTolerance = 1.0e-4f;

bool IsNearSpline(const Vec3d& left, const Vec3d& right,
                  double tolerance = GeometryTolerance) noexcept {
    return (left - right).Length() <= tolerance;
}

double ReferenceRadians(double degrees) noexcept {
    return degrees * math::Pi<double> / 180.0;
}

Vec3d ReferenceForward(const Rotator<double>& rotation) noexcept {
    const double pitch = ReferenceRadians(rotation.pitch);
    const double yaw = ReferenceRadians(rotation.yaw);
    return Vec3d(math::Cos(pitch) * math::Cos(yaw), math::Cos(pitch) * math::Sin(yaw),
                 math::Sin(pitch));
}

// 두 점을 잇는 3차 Hermite 곡선이다.
struct ReferenceCurve {
    Vec3d start;
    Vec3d leave;
    Vec3d end;
    Vec3d arrive;

    Vec3d At(double t) const noexcept {
        const double t2 = t * t;
        const double t3 = t2 * t;
        return start * (2.0 * t3 - 3.0 * t2 + 1.0) + leave * (t3 - 2.0 * t2 + t) +
               end * (3.0 * t2 - 2.0 * t3) + arrive * (t3 - t2);
    }

    Vec3d DerivativeAt(double t) const noexcept {
        const double t2 = t * t;
        return start * (6.0 * t2 - 6.0 * t) + leave * (3.0 * t2 - 4.0 * t + 1.0) +
               end * (6.0 * t - 6.0 * t2) + arrive * (3.0 * t2 - 2.0 * t);
    }
};

// 참조 segment다: 점 둘, 접선 길이 둘, 다른 segment가 이어졌는지다.
struct ReferenceSegment {
    TerrainSplinePointValues start;
    TerrainSplinePointValues end;
    float startTangent = 0.0f;
    float endTangent = 0.0f;
    bool startContinues = false;
    bool endContinues = false;

    ReferenceCurve Curve() const noexcept {
        return ReferenceCurve{start.location, ReferenceForward(start.rotation) * startTangent,
                              end.location, ReferenceForward(end.rotation) * -endTangent};
    }

    double Length() const noexcept {
        const ReferenceCurve curve = Curve();
        double length = 0.0;
        for (int32 section = 0; section < 4; ++section) {
            length += (curve.At((section + 1) / 4.0) - curve.At(section / 4.0)).Length();
        }

        return length;
    }

    int32 Subdivisions() const noexcept {
        return math::Clamp(math::CeilToInt32(static_cast<float>(Length() / 512.0)), 1, 1000);
    }

    // 곡선을 t에서 자른 자리다(옆선의 겹침을 고치기 전).
    TerrainSplineCurvePoint At(double t) const noexcept {
        const ReferenceCurve curve = Curve();
        const double ratio = 0.5 - 0.5 * math::Cos(t * math::Pi<double>);
        const auto mix = [ratio](double from, double to) noexcept {
            return from * (1.0 - ratio) + to * ratio;
        };
        const Vec3d tangent = curve.DerivativeAt(t).NormalizedOr(Vec3d(), 1.0e-4);
        const Vec3d level = Vec3d(-tangent.y, tangent.x, 0.0).NormalizedOr(Vec3d(), 1.0e-4);
        const double roll = mix(ReferenceRadians(start.rotation.roll) * (startTangent > 0 ? 1 : -1),
                                ReferenceRadians(end.rotation.roll) * (endTangent > 0 ? -1 : 1));
        // 접선 둘레로 −roll만큼 돌린다(level은 접선과 수직이다).
        const Vec3d side = level * math::Cos(-roll) + Cross(tangent, level) * math::Sin(-roll);
        const double width = mix(start.width, end.width);
        const double layerWidth =
            mix(start.width * start.layerWidthRatio, end.width * end.layerWidthRatio);
        const double left = mix(start.leftSideFalloffFactor * start.sideFalloff,
                                end.leftSideFalloffFactor * end.sideFalloff);
        const double right = mix(start.rightSideFalloffFactor * start.sideFalloff,
                                 end.rightSideFalloffFactor * end.sideFalloff);
        const double layerLeft = mix(start.leftSideLayerFalloffFactor * start.sideFalloff,
                                     end.leftSideLayerFalloffFactor * end.sideFalloff);
        const double layerRight = mix(start.rightSideLayerFalloffFactor * start.sideFalloff,
                                      end.rightSideLayerFalloffFactor * end.sideFalloff);
        TerrainSplineCurvePoint point;
        point.center = curve.At(t);
        point.left = point.center - side * width;
        point.right = point.center + side * width;
        point.falloffLeft = point.center - side * (width + left);
        point.falloffRight = point.center + side * (width + right);
        point.layerLeft = point.center - side * layerWidth;
        point.layerRight = point.center + side * layerWidth;
        point.layerFalloffLeft = point.center - side * (layerWidth + layerLeft);
        point.layerFalloffRight = point.center + side * (layerWidth + layerRight);

        double fromStart = startContinues ? 0.0 : start.endFalloff / Length();
        double fromEnd = endContinues ? 0.0 : end.endFalloff / Length();
        if (fromStart + fromEnd > 1.0) {
            const double total = fromStart + fromEnd;
            fromStart /= total;
            fromEnd /= total;
        }

        point.startEndFalloff = static_cast<float>(math::Min(
            fromStart > 0.0 ? t / fromStart : 1.0, fromEnd > 0.0 ? (1.0 - t) / fromEnd : 1.0));
        return point;
    }
};

bool IsNearReference(const TerrainSplineCurvePoint& point,
                     const TerrainSplineCurvePoint& expected) noexcept {
    return IsNearSpline(point.center, expected.center) && IsNearSpline(point.left, expected.left) &&
           IsNearSpline(point.right, expected.right) &&
           IsNearSpline(point.falloffLeft, expected.falloffLeft) &&
           IsNearSpline(point.falloffRight, expected.falloffRight) &&
           IsNearSpline(point.layerLeft, expected.layerLeft) &&
           IsNearSpline(point.layerRight, expected.layerRight) &&
           IsNearSpline(point.layerFalloffLeft, expected.layerFalloffLeft) &&
           IsNearSpline(point.layerFalloffRight, expected.layerFalloffRight) &&
           math::Abs(point.startEndFalloff - expected.startEndFalloff) <= GeometryRatioTolerance;
}

// segment 하나만 가진 network다. 이어짐은 짝이 없는 segment를 더해 만든다.
bool FillNetwork(const ReferenceSegment& segment, TerrainSplineNetwork& network) noexcept {
    TerrainSplineSegmentValues values;
    values.startPoint = 0;
    values.endPoint = 1;
    values.startTangentLength = segment.startTangent;
    values.endTangentLength = segment.endTangent;
    if (!network.points.TryPushBack(segment.start) || !network.points.TryPushBack(segment.end) ||
        !network.segments.TryPushBack(values)) {
        return false;
    }

    TerrainSplineSegmentValues other;
    if (segment.startContinues) {
        other.endPoint = 0;
        if (!network.segments.TryPushBack(other)) {
            return false;
        }
    }

    other = TerrainSplineSegmentValues{};
    if (segment.endContinues) {
        other.startPoint = 1;
        return network.segments.TryPushBack(other).IsOk();
    }

    return true;
}

// 나눈 점 모두가 참조와 같은지 본다.
void CheckReference(const ReferenceSegment& segment, int32 subdivisions) {
    SystemAllocator allocator;
    TerrainSplineNetwork network;
    REQUIRE(FillNetwork(segment, network));
    Array<TerrainSplineCurvePoint> points(allocator);
    REQUIRE(BuildTerrainSplineSegmentPoints(network, 0, points));
    CHECK(segment.Subdivisions() == subdivisions);
    REQUIRE(points.Size() == static_cast<usize>(subdivisions) + 1);
    for (usize index = 0; index < points.Size(); ++index) {
        CHECK(IsNearReference(points[index], segment.At(static_cast<double>(index) /
                                                        static_cast<double>(subdivisions))));
    }
}

TerrainSplinePointValues PointAt(const Vec3d& location, const Rotator<double>& rotation) noexcept {
    TerrainSplinePointValues values;
    values.location = location;
    values.rotation = rotation;
    return values;
}

// 가운데가 +X로 100씩 가고 옆선 left가 sides인 점들이다. left의 z는 번호다.
template <usize Count>
bool FillSides(const Vec2d (&sides)[Count], Array<TerrainSplineCurvePoint>& points) noexcept {
    points.Clear();
    for (usize index = 0; index < Count; ++index) {
        TerrainSplineCurvePoint point;
        point.center = Vec3d(100.0 * static_cast<double>(index), 0.0, 0.0);
        point.left = Vec3d(sides[index].x, sides[index].y, static_cast<double>(index));
        if (!points.TryPushBack(point)) {
            return false;
        }
    }

    return true;
}

// 고친 옆선이 expected고 z와 가운데는 그대로인지다.
template <usize Count>
bool HasSides(const Array<TerrainSplineCurvePoint>& points,
              const Vec2d (&expected)[Count]) noexcept {
    for (usize index = 0; index < Count; ++index) {
        const double number = static_cast<double>(index);
        if (!IsNearSpline(points[index].left, Vec3d(expected[index].x, expected[index].y, number),
                          1.0e-4) ||
            points[index].center != Vec3d(100.0 * number, 0.0, 0.0)) {
            return false;
        }
    }

    return points.Size() == Count;
}

float SplineNaN() noexcept {
    return platform::BitCast<float>(0x7fc00000u);
}

} // namespace

TEST(Terrain_SplineSegmentMatchesUnrealStraight) {
    ReferenceSegment segment;
    segment.start = PointAt(Vec3d(100.0, 200.0, 300.0), Rotator<double>());
    segment.end = PointAt(Vec3d(5100.0, 200.0, 300.0), Rotator<double>());
    segment.start.width = 300.0f;
    segment.end.width = 700.0f;
    segment.start.layerWidthRatio = 0.5f;
    segment.end.layerWidthRatio = 1.5f;
    segment.start.leftSideFalloffFactor = 0.25f;
    segment.end.rightSideLayerFalloffFactor = 0.0f;
    segment.startTangent = 5000.0f;
    segment.endTangent = -5000.0f;
    CheckReference(segment, 10);
}

TEST(Terrain_SplineSegmentMatchesUnrealBendAndRoll) {
    ReferenceSegment segment;
    segment.start = PointAt(Vec3d(0.0, 0.0, 0.0), Rotator<double>(10.0, 0.0, 20.0));
    segment.end = PointAt(Vec3d(6000.0, 4000.0, 900.0), Rotator<double>(-5.0, 80.0, -35.0));
    segment.start.width = 200.0f;
    segment.end.width = 100.0f;
    segment.start.sideFalloff = 300.0f;
    segment.end.sideFalloff = 150.0f;
    segment.startTangent = 7000.0f;
    segment.endTangent = -7000.0f;
    CheckReference(segment, segment.Subdivisions());
    CHECK(segment.Subdivisions() > 10);

    // 시작은 점의 뒤로 나가고 끝은 앞에서 들어온다: 같은 곡선이고 roll의 부호가 둘 다 뒤집힌다.
    segment.start.rotation = Rotator<double>(-10.0, 180.0, 20.0);
    segment.end.rotation = Rotator<double>(5.0, -100.0, -35.0);
    segment.startTangent = -7000.0f;
    segment.endTangent = 7000.0f;
    CheckReference(segment, segment.Subdivisions());
}

// 곡률보다 넓은 segment의 옆선 여덟을 모두 고치는지 본다. 첫째는 왼쪽 넷이, 거울에 비친 둘째는
// 오른쪽 넷이 겹친다.
TEST(Terrain_SplineSegmentFixesEverySide) {
    Vec3d TerrainSplineCurvePoint::* const leftSides[] = {
        &TerrainSplineCurvePoint::left, &TerrainSplineCurvePoint::falloffLeft,
        &TerrainSplineCurvePoint::layerLeft, &TerrainSplineCurvePoint::layerFalloffLeft};
    Vec3d TerrainSplineCurvePoint::* const rightSides[] = {
        &TerrainSplineCurvePoint::right, &TerrainSplineCurvePoint::falloffRight,
        &TerrainSplineCurvePoint::layerRight, &TerrainSplineCurvePoint::layerFalloffRight};
    for (const double mirror : {1.0, -1.0}) {
        ReferenceSegment segment;
        segment.start = PointAt(Vec3d(0.0, 0.0, 0.0), Rotator<double>(10.0, 0.0, 20.0 * mirror));
        segment.end = PointAt(Vec3d(6000.0, 4000.0 * mirror, 900.0),
                              Rotator<double>(-5.0, 80.0 * mirror, -35.0 * mirror));
        for (TerrainSplinePointValues* const point : {&segment.start, &segment.end}) {
            point->width = 1500.0f;
            point->sideFalloff = 500.0f;
            point->layerWidthRatio = 1.2f;
        }

        segment.startTangent = -5000.0f;
        segment.endTangent = 6000.0f;

        SystemAllocator allocator;
        TerrainSplineNetwork network;
        REQUIRE(FillNetwork(segment, network));
        Array<TerrainSplineCurvePoint> points(allocator);
        REQUIRE(BuildTerrainSplineSegmentPoints(network, 0, points));
        Array<TerrainSplineCurvePoint> expected(allocator);
        for (usize index = 0; index < points.Size(); ++index) {
            const double key = static_cast<double>(index) / static_cast<double>(points.Size() - 1);
            REQUIRE(expected.TryPushBack(segment.At(key)));
        }

        for (const auto& sides : {leftSides, rightSides}) {
            const bool isReversed = (sides == leftSides) == (mirror > 0.0);
            for (usize side = 0; side < 4; ++side) {
                Vec3d TerrainSplineCurvePoint::* const place = sides[side];
                CHECK(FixTerrainSplineSelfIntersection(
                    Span<TerrainSplineCurvePoint>(expected.Data(), expected.Size()), place));
                double moved = 0.0;
                for (usize index = 0; index < points.Size(); ++index) {
                    const double key =
                        static_cast<double>(index) / static_cast<double>(points.Size() - 1);
                    moved =
                        math::Max(moved, (points[index].*place - segment.At(key).*place).Length());
                }

                CHECK((moved > 1.0) == isReversed);
            }
        }

        for (usize index = 0; index < points.Size(); ++index) {
            CHECK(IsNearReference(points[index], expected[index]));
        }
    }
}

TEST(Terrain_SplineEndFalloffStopsWhereAnotherSegmentStarts) {
    ReferenceSegment segment;
    segment.start = PointAt(Vec3d(0.0, 0.0, 0.0), Rotator<double>());
    segment.end = PointAt(Vec3d(4096.0, 0.0, 0.0), Rotator<double>());
    segment.startTangent = 4096.0f;
    segment.endTangent = -4096.0f;
    segment.start.endFalloff = 1024.0f;
    segment.end.endFalloff = 2048.0f;
    CheckReference(segment, 8);
    segment.startContinues = true;
    CheckReference(segment, 8);
    segment.endContinues = true;
    CheckReference(segment, 8);

    // 두 감쇠의 합이 길이보다 길면 비율대로 줄인다: 3 : 1이라 key 0.75에서 1이다.
    segment.startContinues = segment.endContinues = false;
    segment.start.endFalloff = 9000.0f;
    segment.end.endFalloff = 3000.0f;
    CheckReference(segment, 8);
    TerrainSplineNetwork network;
    REQUIRE(FillNetwork(segment, network));
    TerrainSplineShape shape;
    REQUIRE(shape.Build(network));
    const Span<const TerrainSplineCurvePoint> points = shape.SegmentPoints(0);
    REQUIRE(points.Size() == 9);
    CHECK(points[0].startEndFalloff == 0.0f && points[8].startEndFalloff == 0.0f);
    CHECK(math::Abs(points[3].startEndFalloff - 0.5f) <= GeometryRatioTolerance);
    CHECK(math::Abs(points[6].startEndFalloff - 1.0f) <= GeometryRatioTolerance);
}

TEST(Terrain_SplineCountsConnections) {
    TerrainSplineNetwork network;
    for (uint32 index = 0; index < 4; ++index) {
        REQUIRE(network.points.TryPushBack(PointAt(Vec3d(index * 1000.0, 0.0, 0.0), {})));
    }

    for (uint32 other : {1u, 2u}) {
        TerrainSplineSegmentValues values;
        values.startPoint = 0;
        values.endPoint = other;
        REQUIRE(network.segments.TryPushBack(values));
    }

    TerrainSplineSegmentValues loop;
    loop.startPoint = loop.endPoint = 0;
    REQUIRE(network.segments.TryPushBack(loop));
    CHECK(network.ConnectionCount(0) == 4);
    CHECK(network.ConnectionCount(1) == 1 && network.ConnectionCount(3) == 0);

    // 한 점에 이은 셋의 그 끝에는 감쇠가 없고 혼자인 끝에는 있다.
    TerrainSplineShape shape;
    REQUIRE(shape.Build(network));
    const Span<const TerrainSplineCurvePoint> points = shape.SegmentPoints(1);
    REQUIRE(points.Size() >= 2);
    CHECK(points[points.Size() - 1].startEndFalloff == 0.0f);
    CHECK(points[0].startEndFalloff == 1.0f);

    TerrainSplineNetwork copy;
    REQUIRE(copy.TryCopyFrom(network));
    CHECK(copy.IsSame(network));
    copy.segments[2].lowersTerrain = false;
    CHECK(!copy.IsSame(network));
    REQUIRE(copy.TryCopyFrom(network));
    copy.points[3].rotation.roll = 1.0;
    CHECK(!copy.IsSame(network));
}

TEST(Terrain_SplineWithoutLengthOrSide) {
    // 두 점이 한 자리고 접선이 없으면 나눔은 1이고 모든 자리가 가운데며 감쇠는 없다.
    ReferenceSegment segment;
    segment.start = segment.end = PointAt(Vec3d(50.0, 60.0, 70.0), Rotator<double>());
    TerrainSplineNetwork network;
    REQUIRE(FillNetwork(segment, network));
    TerrainSplineShape shape;
    REQUIRE(shape.Build(network));
    CHECK(shape.SkippedCount() == 0);
    Span<const TerrainSplineCurvePoint> points = shape.SegmentPoints(0);
    REQUIRE(points.Size() == 2);
    for (const TerrainSplineCurvePoint& point : points) {
        CHECK(point.center == Vec3d(50.0, 60.0, 70.0) && point.falloffLeft == point.center);
        CHECK(point.layerFalloffRight == point.center && point.startEndFalloff == 1.0f);
    }

    // 곧게 위를 보는 점은 옆 방향이 없다.
    segment.start.rotation = Rotator<double>(90.0, 0.0, 30.0);
    const TerrainSplineCurvePoint upright = TerrainSplinePointShape(segment.start);
    CHECK(upright.left == upright.center && upright.falloffRight == upright.center);

    // 눕힌 점은 roll이 0이면 +Y가 오른쪽이고, roll 90도면 오른쪽이 아래다(UE).
    segment.start.rotation = Rotator<double>();
    TerrainSplineCurvePoint level = TerrainSplinePointShape(segment.start);
    CHECK(IsNearSpline(level.right, Vec3d(50.0, 1060.0, 70.0)));
    CHECK(IsNearSpline(level.falloffLeft, Vec3d(50.0, -1940.0, 70.0)));
    CHECK(IsNearSpline(level.layerFalloffRight, Vec3d(50.0, 1560.0, 70.0)));
    segment.start.rotation.roll = 90.0;
    level = TerrainSplinePointShape(segment.start);
    CHECK(IsNearSpline(level.right, Vec3d(50.0, 60.0, -930.0)));
}

TEST(Terrain_SplineCollapsesReversedSides) {
    SystemAllocator allocator;
    Array<TerrainSplineCurvePoint> points(allocator);
    const auto fix = [&]() noexcept {
        return FixTerrainSplineSelfIntersection(
            Span<TerrainSplineCurvePoint>(points.Data(), points.Size()),
            &TerrainSplineCurvePoint::left);
    };

    // 가운데: 앞뒤 직선이 만나는 자리로 모은다.
    REQUIRE(FillSides(
        {Vec2d(0.0, 0.0), Vec2d(200.0, 100.0), Vec2d(100.0, 100.0), Vec2d(300.0, 0.0)}, points));
    CHECK(fix());
    CHECK(HasSides(points,
                   {Vec2d(0.0, 0.0), Vec2d(150.0, 75.0), Vec2d(150.0, 75.0), Vec2d(300.0, 0.0)}));

    // 한 직선이면 뒤 직선의 가운데다.
    REQUIRE(FillSides(
        {Vec2d(0.0, 50.0), Vec2d(150.0, 50.0), Vec2d(120.0, 50.0), Vec2d(300.0, 50.0)}, points));
    CHECK(fix());
    CHECK(HasSides(points,
                   {Vec2d(0.0, 50.0), Vec2d(210.0, 50.0), Vec2d(210.0, 50.0), Vec2d(300.0, 50.0)}));

    // 시작에 닿으면 첫 자리, 끝에 닿으면 마지막 자리로 모은다.
    REQUIRE(FillSides({Vec2d(100.0, 0.0), Vec2d(0.0, 10.0), Vec2d(50.0, 20.0), Vec2d(300.0, 0.0),
                       Vec2d(400.0, 0.0)},
                      points));
    CHECK(fix());
    CHECK(HasSides(points, {Vec2d(100.0, 0.0), Vec2d(100.0, 0.0), Vec2d(100.0, 0.0),
                            Vec2d(300.0, 0.0), Vec2d(400.0, 0.0)}));
    REQUIRE(FillSides({Vec2d(0.0, 0.0), Vec2d(100.0, 0.0), Vec2d(350.0, 20.0), Vec2d(400.0, 10.0),
                       Vec2d(300.0, 0.0)},
                      points));
    CHECK(fix());
    CHECK(HasSides(points, {Vec2d(0.0, 0.0), Vec2d(100.0, 0.0), Vec2d(300.0, 0.0),
                            Vec2d(300.0, 0.0), Vec2d(300.0, 0.0)}));

    // 처음과 끝이 함께 겹치면 고칠 수 없다.
    REQUIRE(FillSides({Vec2d(100.0, 0.0), Vec2d(0.0, 0.0)}, points));
    CHECK(!fix());
    CHECK(HasSides(points, {Vec2d(100.0, 0.0), Vec2d(0.0, 0.0)}));
}

TEST(Terrain_SplineShapeSkipsBrokenValues) {
    SystemAllocator allocator;
    TerrainSplineNetwork network;
    REQUIRE(network.points.TryPushBack(PointAt(Vec3d(0.0, 0.0, 0.0), {})));
    REQUIRE(network.points.TryPushBack(PointAt(Vec3d(3000.0, 0.0, 500.0), {})));
    TerrainSplinePointValues broken = PointAt(Vec3d(9000.0, 0.0, 0.0), {});
    broken.endFalloff = SplineNaN();
    REQUIRE(network.points.TryPushBack(broken));
    for (uint32 end : {1u, 2u, TerrainSplineSegmentValues::NoPoint}) {
        TerrainSplineSegmentValues values;
        values.startPoint = 0;
        values.endPoint = end;
        values.startTangentLength = 3000.0f;
        values.endTangentLength = -3000.0f;
        REQUIRE(network.segments.TryPushBack(values));
    }

    TerrainSplineShape shape;
    REQUIRE(shape.Build(network));
    CHECK(shape.PointCount() == 3 && shape.SegmentCount() == 3);
    CHECK(shape.SkippedCount() == 3);
    CHECK(shape.Point(1) != nullptr && shape.Point(2) == nullptr);
    CHECK(shape.SegmentPoints(0).Size() > 2);
    CHECK(shape.SegmentPoints(1).IsEmpty() && shape.SegmentPoints(2).IsEmpty());
    CHECK(shape.SegmentBounds(1).IsEmpty());

    // 상자는 점과 감쇠의 끝까지다: 폭 1000 + 감쇠 1000.
    const Box<double>& bounds = shape.Bounds();
    CHECK(IsNearSpline(bounds.min, Vec3d(0.0, -2000.0, 0.0)));
    CHECK(IsNearSpline(bounds.max, Vec3d(3000.0, 2000.0, 500.0)));
    CHECK(!network.IsSame(network));

    Array<TerrainSplineCurvePoint> points(allocator);
    CHECK(BuildTerrainSplineSegmentPoints(network, 3, points).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(BuildTerrainSplineSegmentPoints(network, 1, points).Error() ==
          ErrorCode::InvalidArgument);

    // 유한한 폭의 합이 넘치는 segment와 없어진 점도 건너뛴다.
    network.points[2] = network.points[0];
    network.points[2].isMissing = true;
    network.points[1].width = 3.0e38f;
    network.points[1].layerWidthRatio = 100.0f;
    REQUIRE(shape.Build(network));
    CHECK(shape.SkippedCount() == 5);
    CHECK(shape.Point(1) == nullptr && shape.Point(2) == nullptr);
    CHECK(shape.SegmentPoints(0).IsEmpty());
    CHECK(shape.Bounds().min.IsFinite() && shape.Bounds().max.IsFinite());

    shape.Clear();
    CHECK(shape.PointCount() == 0 && shape.Bounds().IsEmpty() && shape.SkippedCount() == 0);
}

} // namespace rocks::test::terrain_spline_geometry_tests_file
