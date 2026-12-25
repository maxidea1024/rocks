// 메시가 있는 spline 점의 모양 시험이다(Docs/Design/Terrain 8.13.2절, 8.13.9절): socket에 붙은
// 끝의 자리를 UE 식의 참조와 대조, 메시가 없는 점, 점의 단면의 순서와 값, socket에서 시작하는
// segment, 나눠 쥐는 메시 값.
#include "TerrainSplineSocketTestSupport.h"
#include "TerrainSplineTestSupport.h"
#include "TerrainWorldTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Splines/TerrainSplineGeometry.h>
#include <Terrain/Splines/TerrainSplineShape.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>

namespace rocks::test::terrain_spline_connection_tests_file {

using namespace rocks::test::terrain_spline;

namespace {

constexpr double ConnectionTolerance = 1.0e-6;
// 쿼터니언을 각도로 바꿨다가 다시 푼 방향의 오차다.
constexpr double ConnectionDirectionTolerance = 1.0e-3;
constexpr int32 ConnectionRandomCases = 200;
constexpr float ConnectionWidth = 10.0f;
constexpr float ConnectionFalloff = 4.0f;

bool IsNearPlace(const Vec3d& left, const Vec3d& right,
                 double tolerance = ConnectionTolerance) noexcept {
    return (left - right).Length() <= tolerance;
}

TerrainSplinePointValues ConnectionPoint(const Vec3d& location) noexcept {
    TerrainSplinePointValues point;
    point.location = location;
    point.width = ConnectionWidth;
    point.sideFalloff = ConnectionFalloff;
    point.endFalloff = 0.0f;
    return point;
}

bool ConnectionAddSegment(TerrainSplineNetwork& network, uint32 start, uint32 end,
                          const TerrainSplineSocket& startSocket,
                          const TerrainSplineSocket& endSocket) noexcept {
    TerrainSplineSegmentValues segment;
    segment.startPoint = start;
    segment.endPoint = end;
    segment.startTangentLength = 100.0f;
    segment.endTangentLength = 100.0f;
    segment.startSocket = startSocket;
    segment.endSocket = endSocket;
    return network.segments.TryPushBack(segment).IsOk();
}

} // namespace

// 자리와 방향이 UE의 FTransform 곱과 같다. 배율은 축마다 다르고 자리에만 곱한다.
TEST(Terrain_SplineConnectionPlaceMatchesReference) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    const Name name = owner.Intern("Exit");
    RandomStream random(0x5e0c7);
    for (int32 index = 0; index < ConnectionRandomCases; ++index) {
        TerrainSplinePointValues point = ConnectionPoint(SplineRandomVector(random, 100000.0));
        REQUIRE(SetSplineTestMesh(point, SplineCrossing));
        point.rotation = SplineRandomRotation(random);
        point.meshScale.x = SplineRandomBetween(random, 0.25, 4.0);
        point.meshScale.y = SplineRandomBetween(random, 0.25, 4.0);
        point.meshScale.z = SplineRandomBetween(random, 0.25, 4.0);
        const TerrainSplineSocket socket{name, SplineRandomVector(random, 500.0),
                                         SplineRandomRotation(random)};
        const TerrainSplinePlace place = TerrainSplineConnectionPlace(point, socket);
        CHECK(IsNearPlace(place.location, ReferenceSocketLocation(point, socket)));
        const SplineReferenceAxes axes(place.rotation);
        CHECK(IsNearPlace(axes.x, ReferenceSocketDirection(point, socket, Vec3d(1.0, 0.0, 0.0)),
                          ConnectionDirectionTolerance));
        CHECK(IsNearPlace(axes.y, ReferenceSocketDirection(point, socket, Vec3d(0.0, 1.0, 0.0)),
                          ConnectionDirectionTolerance));
    }

    // 손으로 구한 자리다. 음수 배율은 자리를 뒤집는다.
    TerrainSplinePointValues point = ConnectionPoint(Vec3d(100.0, 200.0, 300.0));
    REQUIRE(SetSplineTestMesh(point, SplineCrossing));
    point.rotation.yaw = 90.0;
    point.meshScale = Vec3d(2.0, 3.0, 4.0);
    const TerrainSplineSocket socket = SplineTestSocket(name, Vec3d(10.0, 20.0, 30.0), 30.0);
    const TerrainSplinePlace place = TerrainSplineConnectionPlace(point, socket);
    CHECK(IsNearPlace(place.location, Vec3d(40.0, 220.0, 420.0)));
    CHECK(math::Abs(place.rotation.yaw - 120.0) < ConnectionDirectionTolerance);
    point.rotation.yaw = 0.0;
    point.meshScale = Vec3d(-2.0, 1.0, 1.0);
    CHECK(IsNearPlace(TerrainSplineConnectionPlace(point, socket).location,
                      Vec3d(80.0, 220.0, 330.0)));
}

// 메시가 없는 점과 이름이 빈 socket은 점의 자리와 회전 그대로다.
TEST(Terrain_SplineConnectionNeedsMeshAndName) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    const Vec3d offset(10.0, 20.0, 30.0);
    TerrainSplinePointValues point = ConnectionPoint(Vec3d(1.0, 2.0, 3.0));
    point.rotation = Rotator<double>(10.0, 200.0, 30.0);
    const auto isPlain = [&point](const TerrainSplineSocket& socket) noexcept {
        const TerrainSplinePlace place = TerrainSplineConnectionPlace(point, socket);
        return place.location == point.location && place.rotation == point.rotation;
    };
    CHECK(isPlain(SplineTestSocket(owner.Intern("Exit"), offset, 45.0)));
    REQUIRE(SetSplineTestMesh(point, SplineCrossing));
    CHECK(isPlain(SplineTestSocket(Name{}, offset, 45.0)));
    CHECK(!isPlain(SplineTestSocket(owner.Intern("Exit"), offset, 45.0)));
}

// 메시가 있는 점은 이어진 끝마다 단면 하나고, 점에서 본 yaw의 순서다.
TEST(Terrain_SplinePointSidesFollowConnections) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    const Name name = owner.Intern("Exit");
    TerrainSplineNetwork network;
    const Vec3d center(100.0, 0.0, 5.0);
    TerrainSplinePointValues crossing = ConnectionPoint(center);
    REQUIRE(SetSplineTestMesh(crossing, SplineCrossing));
    REQUIRE(network.points.TryPushBack(crossing));
    REQUIRE(network.points.TryPushBack(ConnectionPoint(Vec3d(100.0, 500.0, 0.0))));
    TerrainSplinePointValues lone = ConnectionPoint(Vec3d(900.0, 900.0, 0.0));
    REQUIRE(SetSplineTestMesh(lone, SplineCrossing));
    REQUIRE(network.points.TryPushBack(lone));

    // 서쪽의 둘은 ±180도를 사이에 두고 갈린다.
    const TerrainSplineSocket north = SplineTestSocket(name, Vec3d(0.0, 50.0, 0.0), 90.0);
    const TerrainSplineSocket south = SplineTestSocket(name, Vec3d(0.0, -50.0, 0.0), -90.0);
    const TerrainSplineSocket westAbove = SplineTestSocket(name, Vec3d(-50.0, 1.0, 0.0), 180.0);
    const TerrainSplineSocket westBelow = SplineTestSocket(name, Vec3d(-50.0, -1.0, 0.0), 180.0);
    REQUIRE(ConnectionAddSegment(network, 0, 1, north, TerrainSplineSocket{}));
    REQUIRE(ConnectionAddSegment(network, 1, 0, TerrainSplineSocket{}, westAbove));
    REQUIRE(ConnectionAddSegment(network, 0, 1, south, TerrainSplineSocket{}));
    REQUIRE(ConnectionAddSegment(network, 1, 0, TerrainSplineSocket{}, westBelow));

    TerrainSplineShape shape;
    REQUIRE(shape.Build(network));
    CHECK(shape.SkippedCount() == 0);
    const Span<const TerrainSplineCurvePoint> sides = shape.PointSides(0);
    REQUIRE(sides.Size() == 4);
    const TerrainSplineSocket expected[] = {westBelow, south, north, westAbove};
    Box<double> bounds = Box<double>::Empty();
    for (usize index = 0; index < 4; ++index) {
        const Vec3d at = center + expected[index].location;
        CHECK(IsNearPlace(sides[index].center, at));
        // 밖을 보는 쪽의 오른쪽이다.
        const Vec3d forward = SplineReferenceAxes(expected[index].rotation).x;
        const Vec3d right(-forward.y, forward.x, 0.0);
        CHECK(IsNearPlace(sides[index].right, at + right * 10.0));
        CHECK(IsNearPlace(sides[index].left, at - right * 10.0));
        CHECK(IsNearPlace(sides[index].falloffRight, at + right * 14.0));
        CHECK(IsNearPlace(sides[index].falloffLeft, at - right * 14.0));
        CHECK(sides[index].startEndFalloff == 1.0f);
        bounds = bounds.ExpandedToInclude(at + right * 14.0).ExpandedToInclude(at - right * 14.0);
    }

    CHECK(IsNearPlace(shape.PointBounds(0).min, bounds.min));
    CHECK(IsNearPlace(shape.PointBounds(0).max, bounds.max));
    CHECK(shape.Bounds().min.x <= bounds.min.x && shape.Bounds().max.x >= bounds.max.x);

    // 메시가 없는 점과, 메시가 있어도 이어진 것이 없는 점은 자기 단면 하나다.
    for (const usize point : {usize{1}, usize{2}}) {
        REQUIRE(shape.PointSides(point).Size() == 1 && shape.Point(point) != nullptr);
        CHECK(shape.PointSides(point)[0].center == network.points[point].location);
        CHECK(shape.PointSides(point)[0].right == shape.Point(point)->right);
    }

    // 쓸 수 없는 socket의 단면만 빠진다.
    network.segments[0].startSocket.location.x = platform::PlatformMath::QuietNaN<double>();
    REQUIRE(shape.Build(network));
    CHECK(shape.SkippedCount() == 1);
    CHECK(shape.PointSides(0).Size() == 3 && shape.SegmentPoints(0).IsEmpty());
}

// 같은 socket에 붙은 끝들은 단면도 여럿이다.
TEST(Terrain_SplinePointSidesKeepRepeats) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    TerrainSplineNetwork network;
    TerrainSplinePointValues crossing = ConnectionPoint(Vec3d());
    REQUIRE(SetSplineTestMesh(crossing, SplineCrossing));
    REQUIRE(network.points.TryPushBack(crossing));
    REQUIRE(network.points.TryPushBack(ConnectionPoint(Vec3d(500.0, 0.0, 0.0))));
    // 이름이 비면 점의 자리다. 자리가 점과 같으면 yaw는 0이다.
    const TerrainSplineSocket east = SplineTestSocket(owner.Intern("East"), Vec3d(50.0, 0.0, 0.0));
    REQUIRE(ConnectionAddSegment(network, 0, 1, TerrainSplineSocket{}, TerrainSplineSocket{}));
    REQUIRE(ConnectionAddSegment(network, 1, 0, TerrainSplineSocket{}, east));
    REQUIRE(ConnectionAddSegment(network, 0, 1, east, TerrainSplineSocket{}));
    TerrainSplineShape shape;
    REQUIRE(shape.Build(network));
    const Span<const TerrainSplineCurvePoint> sides = shape.PointSides(0);
    REQUIRE(sides.Size() == 3);
    // yaw가 같으면 이어진 순서다.
    CHECK(IsNearPlace(sides[0].center, Vec3d()));
    CHECK(IsNearPlace(sides[1].center, east.location));
    CHECK(IsNearPlace(sides[2].center, east.location));
}

// segment의 곡선은 socket의 자리에서 socket의 앞쪽으로 나가고 socket의 roll로 기운다.
TEST(Terrain_SplineSegmentStartsAtSocket) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    TerrainSplineNetwork network;
    TerrainSplinePointValues start = ConnectionPoint(Vec3d());
    REQUIRE(SetSplineTestMesh(start, SplineCrossing));
    REQUIRE(network.points.TryPushBack(start));
    REQUIRE(network.points.TryPushBack(ConnectionPoint(Vec3d(1100.0, 0.0, 50.0))));
    TerrainSplineSocket socket = SplineTestSocket(owner.Intern("East"), Vec3d(100.0, 0.0, 50.0));
    socket.rotation.roll = 30.0;
    REQUIRE(ConnectionAddSegment(network, 0, 1, socket, TerrainSplineSocket{}));
    TerrainSplineSegmentValues& segment = network.segments[0];
    segment.startTangentLength = 1000.0f;
    segment.endTangentLength = -1000.0f;

    // 좌표가 float를 거친다.
    constexpr double Tolerance = 1.0e-2;
    Array<TerrainSplineCurvePoint> points(TerrainAllocator());
    REQUIRE(BuildTerrainSplineSegmentPoints(network, 0, points));
    REQUIRE(points.Size() == 3);
    CHECK(IsNearPlace(points[0].center, Vec3d(100.0, 0.0, 50.0), Tolerance));
    CHECK(IsNearPlace(points[1].center, Vec3d(600.0, 0.0, 50.0), Tolerance));
    CHECK(IsNearPlace(points[2].center, Vec3d(1100.0, 0.0, 50.0), Tolerance));
    const double tilt = math::Pi<double> / 6.0;
    const Vec3d side(0.0, math::Cos(tilt) * 10.0, -math::Sin(tilt) * 10.0);
    CHECK(IsNearPlace(points[0].right, points[0].center + side, Tolerance));
    CHECK(IsNearPlace(points[0].left, points[0].center - side, Tolerance));
    CHECK(IsNearPlace(points[2].right, points[2].center + Vec3d(0.0, 10.0, 0.0), Tolerance));

    network.points[0].mesh = {};
    REQUIRE(BuildTerrainSplineSegmentPoints(network, 0, points));
    CHECK(IsNearPlace(points[0].center, Vec3d(), Tolerance));
}

// 바뀌지 않은 메시 값은 사본마다 다시 만들지 않는다. 필드를 바꿔도 앞의 사본은 그대로다.
TEST(Terrain_SplinePointSharesMeshValues) {
    TerrainTestWorld owner;
    REQUIRE(owner.Ready());
    World& world = *owner.world;
    auto actor = world.SpawnActor<Actor>();
    REQUIRE(actor);
    auto component = world.AddComponent<TerrainSplinesComponent>(actor.Value());
    REQUIRE(component);
    TerrainSplinePointValues values = ConnectionPoint(Vec3d());
    REQUIRE(SetSplineTestMesh(values, SplineCrossing));
    const ObjectHandle point = AddSplinePoint(world, component.Value(), values);
    REQUIRE(!point.IsNull());
    REQUIRE(world.With<TerrainSplinePoint>(point, [&](TerrainSplinePoint& object) noexcept {
        const auto first = object.Values();
        const auto second = object.Values();
        REQUIRE(first && second);
        CHECK(first.Value() == values);
        CHECK(&first.Value().mesh.Get() == &second.Value().mesh.Get());
        REQUIRE(object.mesh.TryAssign(SplineBridge, StringView()));
        object.rendering.castShadow = false;
        const auto changed = object.Values();
        REQUIRE(changed);
        CHECK(changed.Value().mesh->mesh.asset == SplineBridge);
        CHECK(!changed.Value().mesh->rendering.castShadow);
        CHECK(first.Value().mesh->mesh.asset == SplineCrossing);
        CHECK(first.Value().mesh->rendering.castShadow);
        CHECK(!(changed.Value() == first.Value()));

        // 메시를 떼면 새 점과 같은 값이다.
        object.rendering.castShadow = true;
        REQUIRE(object.mesh.TryAssign(AssetId{}, StringView()));
        const auto removed = object.Values();
        REQUIRE(removed);
        CHECK(!removed.Value().HasMesh());
        CHECK(&removed.Value().mesh.Get() == &TerrainSplinePointMesh::Default());
    }));
}

} // namespace rocks::test::terrain_spline_connection_tests_file
