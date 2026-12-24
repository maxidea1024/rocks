// navmesh에서 디버그 형상을 꺼내는 시험이다(Docs/Design/Navigation 9.4·9.9절 NV8a): 삼각형과 변의
// 분류·높이·감김, off-mesh link의 끝 상태, 칸 고르기, 할당 실패, 거리로 tile 고르기.
#include "NavTestGeometry.h"

#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Navigation/NavDebugGeometry.h>
#include <Navigation/NavDebugGeometryOptions.h>
#include <Navigation/NavMesh.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

namespace rocks::test::nav_debug_geometry_tests_file {

using nav_test_geometry::AddBox;
using nav_test_geometry::AddFloor;
using nav_test_geometry::AddQuad;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;
using nav_test_geometry::BuildIn;

namespace {

// 바닥 반 크기(cm)다. tile 넷에 걸친다.
constexpr double FloorHalf = 900.0;
// 넓은 바닥 반 크기(cm)다. tile이 서른여섯이다.
constexpr double WideHalf = 2900.0;
constexpr double DefaultTileWidth = 988.0;
constexpr double FarOffset = DefaultTileWidth * 1012.0;
// 바닥 가장자리에서 깎이는 폭의 범위(cm)다. agent 반경 34와 cell 19의 반올림이다.
constexpr double MinErosion = 34.0;
constexpr double MaxErosion = 34.0 + 2.0 * 19.0;
constexpr double HeightTolerance = 15.0;
constexpr double RampSlope = 0.3;
constexpr double PointTolerance = 1.0e-3;

const Vec3d Center(0.0, 0.0, 0.0);

NavMesh FlatFloor(double half, const Vec3d& at) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, at.x - half, at.y - half, at.x + half, at.y + half, at.z);
    return BuildDefault(geometry, Bounds(at.x - half, at.y - half, at.z - 200.0, at.x + half,
                                         at.y + half, at.z + 600.0));
}

// 모든 tile의 형상을 꺼낸다.
bool ExtractAll(const NavMesh& navMesh, const NavDebugGeometryOptions& options,
                NavDebugGeometry& out) noexcept {
    SystemAllocator allocator;
    Array<NavTileCoord> tiles(allocator);
    if (!navMesh.AppendTileCoordsNear(Center, 0.0, tiles)) {
        return false;
    }

    for (const NavTileCoord tile : tiles) {
        if (!navMesh.AppendDebugGeometry(tile, options, out)) {
            return false;
        }
    }

    return true;
}

double LengthOf(const Array<NavDebugEdge>& edges) noexcept {
    double length = 0.0;
    for (const NavDebugEdge& edge : edges) {
        length += (edge.end - edge.start).Length();
    }

    return length;
}

Vec3d AreaNormal(const NavDebugTriangle& triangle) noexcept {
    return Cross(triangle.b - triangle.a, triangle.c - triangle.a) * 0.5;
}

} // namespace

// 평평한 바닥이면 삼각형 넓이의 합이 정사각형이고, 경계 변이 그 둘레다.
TEST(NavDebugGeometry_FlatFloorCoversItsArea) {
    const NavMesh navMesh = FlatFloor(FloorHalf, Center);
    REQUIRE(navMesh.IsValid() && navMesh.TileCount() == 4);
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    REQUIRE(ExtractAll(navMesh, NavDebugGeometryOptions{}, geometry));
    REQUIRE(!geometry.triangles.IsEmpty() && geometry.links.IsEmpty());

    double area = 0.0;
    for (const NavDebugTriangle& triangle : geometry.triangles) {
        const Vec3d normal = AreaNormal(triangle);
        // 걸을 면 쪽에서 보아 반시계다.
        CHECK(normal.z > 0.0);
        CHECK(triangle.area == NavAreaDefault);
        CHECK(math::Abs(triangle.a.z) <= HeightTolerance);
        area += normal.z;
    }

    const double side = math::Sqrt(area);
    CHECK(side >= 2.0 * (FloorHalf - MaxErosion) && side <= 2.0 * (FloorHalf - MinErosion));
    CHECK(math::Abs(LengthOf(geometry.boundaryEdges) - 4.0 * side) <= side * 0.02);
    // tile 사이의 두 이음새가 양쪽 tile에 하나씩 있고, tile 안의 변은 한 번만 있다.
    CHECK(LengthOf(geometry.polyEdges) >= 4.0 * side * 0.98);
}

// 구멍 둘레는 경계 변이고, tile 안에서 나뉜 다각형 사이는 이어진 변이다.
TEST(NavDebugGeometry_HoleSplitsInteriorEdges) {
    NavGeometry input;
    // tile 하나 안의 바닥과 가운데 벽이다. 벽 위는 좁아 걸을 수 없다.
    REQUIRE(AddFloor(input, 50.0, 50.0, 950.0, 950.0, 0.0));
    REQUIRE(AddBox(input, 500.0, 500.0, 50.0, 0.0, 300.0));
    const NavMesh navMesh = BuildDefault(input, Bounds(50.0, 50.0, -200.0, 950.0, 950.0, 600.0));
    REQUIRE(navMesh.TileCount() == 1);
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    REQUIRE(ExtractAll(navMesh, NavDebugGeometryOptions{}, geometry));
    REQUIRE(!geometry.polyEdges.IsEmpty());
    bool aroundHole = false;
    for (const NavDebugEdge& edge : geometry.boundaryEdges) {
        const Vec3d middle = (edge.start + edge.end) * 0.5 - Vec3d(500.0, 500.0, 0.0);
        aroundHole = aroundHole || math::Max(math::Abs(middle.x), math::Abs(middle.y)) < 200.0;
    }

    CHECK(aroundHole);
    // tile이 하나라 이어진 변은 모두 tile 안에 있고 겹치지 않는다.
    for (usize i = 0; i < geometry.polyEdges.Size(); ++i) {
        for (usize j = 0; j < i; ++j) {
            const NavDebugEdge& a = geometry.polyEdges[i];
            const NavDebugEdge& b = geometry.polyEdges[j];
            const bool same = (a.start - b.start).Length() < PointTolerance &&
                              (a.end - b.end).Length() < PointTolerance;
            const bool reversed = (a.start - b.end).Length() < PointTolerance &&
                                  (a.end - b.start).Length() < PointTolerance;
            CHECK(!same && !reversed);
        }
    }
}

TEST(NavDebugGeometry_FollowsSlopeHeight) {
    NavGeometry input;
    const double rise = FloorHalf * RampSlope;
    REQUIRE(AddQuad(input, Vec3d(-FloorHalf, -FloorHalf, -rise), Vec3d(FloorHalf, -FloorHalf, rise),
                    Vec3d(FloorHalf, FloorHalf, rise), Vec3d(-FloorHalf, FloorHalf, -rise)));
    const NavMesh navMesh =
        BuildDefault(input, Bounds(-FloorHalf, -FloorHalf, -600.0, FloorHalf, FloorHalf, 600.0));
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    REQUIRE(ExtractAll(navMesh, NavDebugGeometryOptions{}, geometry));
    REQUIRE(!geometry.boundaryEdges.IsEmpty() && !geometry.polyEdges.IsEmpty());
    const auto onRamp = [](const Vec3d& point) noexcept {
        return math::Abs(point.z - point.x * RampSlope) <= 2.0 * HeightTolerance;
    };
    for (const NavDebugEdge& edge : geometry.boundaryEdges) {
        CHECK(onRamp(edge.start) && onRamp(edge.end));
    }

    for (const NavDebugEdge& edge : geometry.polyEdges) {
        CHECK(onRamp(edge.start) && onRamp(edge.end));
    }

    for (const NavDebugTriangle& triangle : geometry.triangles) {
        CHECK(onRamp(triangle.a) && onRamp(triangle.b) && onRamp(triangle.c));
        CHECK(AreaNormal(triangle).z > 0.0);
    }
}

TEST(NavDebugGeometry_StackedFloorsAndFarOrigin) {
    NavGeometry input;
    const Vec3d at(FarOffset, -FarOffset, 0.0);
    constexpr double UpperHeight = 400.0;
    REQUIRE(AddFloor(input, at.x + 50.0, at.y + 50.0, at.x + 900.0, at.y + 900.0, 0.0));
    REQUIRE(AddFloor(input, at.x + 50.0, at.y + 50.0, at.x + 900.0, at.y + 900.0, UpperHeight));
    const NavMesh navMesh = BuildDefault(
        input, Bounds(at.x + 50.0, at.y + 50.0, -200.0, at.x + 900.0, at.y + 900.0, 800.0));
    REQUIRE(navMesh.TileCount() == 1);
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    REQUIRE(ExtractAll(navMesh, NavDebugGeometryOptions{}, geometry));
    usize lower = 0;
    usize upper = 0;
    for (const NavDebugTriangle& triangle : geometry.triangles) {
        CHECK(triangle.a.x > at.x && triangle.a.x < at.x + 950.0);
        CHECK(triangle.a.y > at.y && triangle.a.y < at.y + 950.0);
        lower += math::Abs(triangle.a.z) <= HeightTolerance ? 1u : 0u;
        upper += math::Abs(triangle.a.z - UpperHeight) <= HeightTolerance ? 1u : 0u;
    }

    CHECK(lower > 0 && upper > 0 && lower + upper == geometry.triangles.Size());
}

TEST(NavDebugGeometry_ReportsPaintedArea) {
    NavGeometry input;
    REQUIRE(AddFloor(input, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0));
    REQUIRE(input.AddBoxModifier(Bounds(-300.0, -300.0, -100.0, 300.0, 300.0, 100.0), Transform(),
                                 NavAreaObstacle));
    const NavMesh navMesh =
        BuildDefault(input, Bounds(-FloorHalf, -FloorHalf, -200.0, FloorHalf, FloorHalf, 600.0));
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    REQUIRE(ExtractAll(navMesh, NavDebugGeometryOptions{}, geometry));
    double painted = 0.0;
    for (const NavDebugTriangle& triangle : geometry.triangles) {
        const Vec3d middle = (triangle.a + triangle.b + triangle.c) / 3.0;
        const bool inside = math::Abs(middle.x) < 300.0 && math::Abs(middle.y) < 300.0;
        CHECK((triangle.area == NavAreaObstacle) == inside);
        CHECK(triangle.passable);
        painted += triangle.area == NavAreaObstacle ? AreaNormal(triangle).z : 0.0;
    }

    CHECK(painted > 500.0 * 500.0);
}

// 기본 filter가 지나지 못하는 area다(flag 0).
TEST(NavDebugGeometry_ReportsImpassableArea) {
    NavGeometry input;
    REQUIRE(AddFloor(input, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0));
    REQUIRE(input.AddBoxModifier(Bounds(-300.0, -300.0, -100.0, 300.0, 300.0, 100.0), Transform(),
                                 NavAreaLowHeight));
    const NavMesh navMesh =
        BuildDefault(input, Bounds(-FloorHalf, -FloorHalf, -200.0, FloorHalf, FloorHalf, 600.0));
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    REQUIRE(ExtractAll(navMesh, NavDebugGeometryOptions{}, geometry));
    usize blocked = 0;
    for (const NavDebugTriangle& triangle : geometry.triangles) {
        CHECK(triangle.passable == (triangle.area != NavAreaLowHeight));
        blocked += triangle.passable ? 0u : 1u;
    }

    CHECK(blocked > 0 && blocked < geometry.triangles.Size());
}

// 다각형은 지면만이고, 가운데는 꼭짓점의 평균이다. 한 tile 안의 번호는 겹치지 않는다.
TEST(NavDebugGeometry_PolygonsKeepTheirNumbers) {
    NavGeometry input;
    REQUIRE(AddFloor(input, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0));
    REQUIRE(input.AddBoxModifier(Bounds(-300.0, -300.0, -100.0, 300.0, 300.0, 100.0), Transform(),
                                 NavAreaLowHeight));
    NavOffMeshLink link;
    link.start = Vec3d(-500.0, 500.0, 0.0);
    link.end = Vec3d(500.0, 500.0, 0.0);
    REQUIRE(input.AddLink(link));
    const NavMesh navMesh =
        BuildDefault(input, Bounds(-FloorHalf, -FloorHalf, -200.0, FloorHalf, FloorHalf, 600.0));
    REQUIRE(navMesh.IsValid() && navMesh.TileCount() == 4);
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    REQUIRE(ExtractAll(navMesh, NavDebugGeometryOptions{}, geometry));
    REQUIRE(geometry.links.Size() == 1 && !geometry.polygons.IsEmpty());
    usize painted = 0;
    for (usize i = 0; i < geometry.polygons.Size(); ++i) {
        const NavDebugPolygon& polygon = geometry.polygons[i];
        const bool inside =
            math::Abs(polygon.center.x) < 300.0 && math::Abs(polygon.center.y) < 300.0;
        CHECK(polygon.area == (inside ? NavAreaLowHeight : NavAreaDefault));
        CHECK(polygon.flags == (inside ? 0 : 1));
        CHECK(math::Abs(polygon.center.z) <= HeightTolerance);
        painted += inside ? 1u : 0u;
        for (usize j = 0; j < i; ++j) {
            CHECK(geometry.polygons[j].tile != polygon.tile ||
                  geometry.polygons[j].index != polygon.index);
        }
    }

    CHECK(painted > 0 && painted < geometry.polygons.Size());

    // 네모난 바닥 하나면 다각형도 하나이고 가운데가 같다.
    NavGeometry square;
    REQUIRE(AddFloor(square, 100.0, 200.0, 700.0, 800.0, 0.0));
    const NavMesh single = BuildDefault(square, Bounds(100.0, 200.0, -200.0, 700.0, 800.0, 600.0));
    REQUIRE(single.TileCount() == 1);
    geometry.Clear();
    REQUIRE(ExtractAll(single, NavDebugGeometryOptions{}, geometry));
    REQUIRE(geometry.polygons.Size() == 1);
    CHECK(math::Abs(geometry.polygons[0].center.x - 400.0) <= MaxErosion - MinErosion);
    CHECK(math::Abs(geometry.polygons[0].center.y - 500.0) <= MaxErosion - MinErosion);
}

TEST(NavDebugGeometry_OnlyRequestedParts) {
    const NavMesh navMesh = FlatFloor(FloorHalf, Center);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    for (uint32 part = 0; part < 5; ++part) {
        NavDebugGeometryOptions options;
        options.triangles = part == 0;
        options.polyEdges = part == 1;
        options.boundaryEdges = part == 2;
        options.links = part == 3;
        options.polygons = part == 4;
        NavDebugGeometry geometry(allocator);
        REQUIRE(ExtractAll(navMesh, options, geometry));
        CHECK(geometry.triangles.IsEmpty() == (part != 0));
        CHECK(geometry.polyEdges.IsEmpty() == (part != 1));
        CHECK(geometry.boundaryEdges.IsEmpty() == (part != 2));
        CHECK(geometry.polygons.IsEmpty() == (part != 4));
        CHECK(geometry.links.IsEmpty());
    }
}

TEST(NavDebugGeometry_MissingTileAndEmptyNavMesh) {
    SystemAllocator allocator;
    NavDebugGeometry geometry(allocator);
    Array<NavTileCoord> tiles(allocator);
    const NavMesh empty;
    CHECK(empty.AppendDebugGeometry({}, NavDebugGeometryOptions{}, geometry).Error() ==
          ErrorCode::NotReady);
    CHECK(empty.AppendTileCoordsNear(Center, 100.0, tiles).Error() == ErrorCode::NotReady);

    const NavMesh navMesh = FlatFloor(FloorHalf, Center);
    REQUIRE(navMesh.IsValid());
    REQUIRE(navMesh.AppendDebugGeometry(NavTileCoord{50, 50}, NavDebugGeometryOptions{}, geometry));
    CHECK(geometry.triangles.IsEmpty() && geometry.boundaryEdges.IsEmpty());
}

// 어느 할당이 실패해도 out은 부르기 전 그대로다.
TEST(NavDebugGeometry_AllocationFailureKeepsOutput) {
    const NavMesh navMesh = FlatFloor(FloorHalf, Center);
    REQUIRE(navMesh.IsValid());
    SystemAllocator system;
    Array<NavTileCoord> tiles(system);
    REQUIRE(navMesh.AppendTileCoordsNear(Center, 0.0, tiles));
    REQUIRE(tiles.Size() == 4);
    test::NFailAllocator failing(system);
    NavDebugGeometry geometry(failing);
    REQUIRE(navMesh.AppendDebugGeometry(tiles[0], NavDebugGeometryOptions{}, geometry));
    const usize triangles = geometry.triangles.Size();
    const usize polyEdges = geometry.polyEdges.Size();
    const usize boundaryEdges = geometry.boundaryEdges.Size();
    const usize polygons = geometry.polygons.Size();
    constexpr uint64 MaxAttempts = 64;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        failing.FailOnAttempt(attempt);
        Result<void> added = Result<void>::Success();
        for (usize i = 1; added && i < tiles.Size(); ++i) {
            const usize had = geometry.triangles.Size();
            const usize hadEdges = geometry.polyEdges.Size();
            const usize hadBoundaries = geometry.boundaryEdges.Size();
            const usize hadPolygons = geometry.polygons.Size();
            added = navMesh.AppendDebugGeometry(tiles[i], NavDebugGeometryOptions{}, geometry);
            if (!added) {
                ++failures;
                CHECK(added.Error() == ErrorCode::OutOfMemory);
                CHECK(geometry.triangles.Size() == had);
                CHECK(geometry.polyEdges.Size() == hadEdges);
                CHECK(geometry.boundaryEdges.Size() == hadBoundaries);
                CHECK(geometry.polygons.Size() == hadPolygons);
            }
        }

        failing.DisableFailure();
        if (added) {
            break;
        }

        // 다시 처음 상태의 배열로 다음 할당을 실패시킨다.
        geometry = NavDebugGeometry(failing);
        REQUIRE(navMesh.AppendDebugGeometry(tiles[0], NavDebugGeometryOptions{}, geometry));
        CHECK(geometry.triangles.Size() == triangles);
        CHECK(geometry.polyEdges.Size() == polyEdges);
        CHECK(geometry.boundaryEdges.Size() == boundaryEdges);
        CHECK(geometry.polygons.Size() == polygons);
    }

    CHECK(failures > 0);

    Array<NavTileCoord> near(failing);
    failing.FailOnAttempt(1);
    CHECK(navMesh.AppendTileCoordsNear(Center, 0.0, near).Error() == ErrorCode::OutOfMemory);
    CHECK(near.IsEmpty());
    failing.DisableFailure();
}

namespace {

// 아래층 tile (−1, −1)과 위층 tile (−1, 0)이다.
constexpr double UpperFloorHeight = 200.0;
constexpr double LinkRadius = 30.0;
const Vec3d LinkStart(500.0, 800.0, 0.0);
const Vec3d LinkEnd(500.0, -300.0, UpperFloorHeight);
// 바닥이 없는, 아래층과 같은 tile 안의 점이다.
const Vec3d OffFloorStart(500.0, 60.0, 0.0);

NavOffMeshLink LinkFrom(const Vec3d& start, bool bidirectional) noexcept {
    NavOffMeshLink link;
    link.start = start;
    link.end = LinkEnd;
    link.radius = LinkRadius;
    link.bidirectional = bidirectional;
    link.area = NavAreaObstacle;
    return link;
}

// 그 장면에서 꺼낸 link다. 하나가 아니면 found가 거짓이다.
struct ExtractedLink {
    ExtractedLink(bool upperFloor, const NavOffMeshLink& shape) noexcept {
        NavGeometry input;
        (void)AddFloor(input, 100.0, 200.0, 900.0, 900.0, 0.0);
        if (upperFloor) {
            (void)AddFloor(input, 100.0, -900.0, 900.0, -200.0, UpperFloorHeight);
        }

        (void)input.AddLink(shape);
        const NavMesh navMesh =
            BuildDefault(input, Bounds(-1000.0, -1000.0, -100.0, 1000.0, 1000.0, 400.0));
        SystemAllocator allocator;
        NavDebugGeometry geometry(allocator);
        found = navMesh.IsValid() && ExtractAll(navMesh, NavDebugGeometryOptions{}, geometry) &&
                geometry.links.Size() == 1;
        if (found) {
            link = geometry.links[0];
        }
    }

    NavDebugLink link;
    bool found = false;
};

} // namespace

TEST(NavDebugGeometry_LinkEndsAndDirection) {
    const ExtractedLink both(true, LinkFrom(LinkStart, true));
    REQUIRE(both.found);
    CHECK(both.link.startAttached && both.link.endAttached && both.link.bidirectional);
    CHECK(both.link.area == NavAreaObstacle && both.link.passable);
    CHECK(math::Abs(both.link.radius - LinkRadius) <= PointTolerance);
    CHECK((both.link.start - LinkStart).Length() <= HeightTolerance);
    CHECK((both.link.end - LinkEnd).Length() <= HeightTolerance);

    const ExtractedLink oneWay(true, LinkFrom(LinkStart, false));
    REQUIRE(oneWay.found);
    CHECK(oneWay.link.startAttached && oneWay.link.endAttached && !oneWay.link.bidirectional);

    NavOffMeshLink closed = LinkFrom(LinkStart, true);
    closed.area = NavAreaLowHeight;
    const ExtractedLink impassable(true, closed);
    REQUIRE(impassable.found);
    CHECK(!impassable.link.passable && impassable.link.startAttached);

    const ExtractedLink noUpper(false, LinkFrom(LinkStart, true));
    REQUIRE(noUpper.found);
    CHECK(noUpper.link.startAttached && !noUpper.link.endAttached);

    const ExtractedLink offFloor(true, LinkFrom(OffFloorStart, true));
    REQUIRE(offFloor.found);
    CHECK(!offFloor.link.startAttached);
}

namespace {

// point에서 좌표 칸까지 수평 거리다(구현과 따로 센다).
double TileDistance(const NavMesh& navMesh, NavTileCoord tile, const Vec3d& point) noexcept {
    const double maxX = navMesh.Origin().x - tile.x * DefaultTileWidth;
    const double maxY = navMesh.Origin().y - tile.y * DefaultTileWidth;
    const double dx = point.x - math::Clamp(point.x, maxX - DefaultTileWidth, maxX);
    const double dy = point.y - math::Clamp(point.y, maxY - DefaultTileWidth, maxY);
    return math::Sqrt(dx * dx + dy * dy);
}

} // namespace

// 가까운 차례이고, 거리 안의 목록은 전체 목록의 앞부분이다. 좌표를 훑는 길(좁은 범위)과 tile
// 자리를 훑는 길(넓은 범위와 0)의 결과가 같다.
TEST(NavDebugGeometry_TilesNearestFirst) {
    const NavMesh navMesh = FlatFloor(WideHalf, Center);
    REQUIRE(navMesh.IsValid() && navMesh.TileCount() == 36);
    SystemAllocator allocator;
    const Vec3d points[] = {Center, Vec3d(1234.5, -777.0, 5000.0), Vec3d(9000.0, 100.0, 0.0)};
    // DefaultTileWidth와 그 배수는 tile의 변에 정확히 닿는다.
    const double distances[] = {1.0,    500.0,  DefaultTileWidth, DefaultTileWidth * 2.0,
                                1500.0, 3000.0, 7000.0,           1.0e5,
                                1.0e13};
    for (const Vec3d& point : points) {
        Array<NavTileCoord> all(allocator);
        REQUIRE(navMesh.AppendTileCoordsNear(point, 0.0, all));
        REQUIRE(all.Size() == navMesh.TileCount());
        for (usize i = 1; i < all.Size(); ++i) {
            const double before = TileDistance(navMesh, all[i - 1], point);
            const double after = TileDistance(navMesh, all[i], point);
            CHECK(before <= after + PointTolerance);
            if (before == after) {
                CHECK(all[i - 1].y < all[i].y ||
                      (all[i - 1].y == all[i].y && all[i - 1].x < all[i].x));
            }
        }

        for (const double distance : distances) {
            Array<NavTileCoord> near(allocator);
            REQUIRE(navMesh.AppendTileCoordsNear(point, distance, near));
            usize expected = 0;
            for (const NavTileCoord tile : all) {
                expected += TileDistance(navMesh, tile, point) <= distance ? 1u : 0u;
            }

            REQUIRE(near.Size() == expected);
            for (usize i = 0; i < near.Size(); ++i) {
                CHECK(near[i] == all[i]);
            }
        }
    }
}

// 칸에 닿는 거리는 안이고, 목록은 뒤에 더한다.
TEST(NavDebugGeometry_NearDistanceIsInclusive) {
    const NavMesh navMesh = FlatFloor(WideHalf, Center);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    const Vec3d middle =
        navMesh.Origin() + Vec3d(DefaultTileWidth * 0.5, DefaultTileWidth * 0.5, 0.0);
    Array<NavTileCoord> tiles(allocator);
    REQUIRE(tiles.TryPushBack(NavTileCoord{77, 77}));
    REQUIRE(navMesh.AppendTileCoordsNear(middle, DefaultTileWidth * 0.5, tiles));
    REQUIRE(tiles.Size() == 1 + 5);
    CHECK(tiles[0] == NavTileCoord(77, 77));
    CHECK(tiles[1] == NavTileCoord(-1, -1));

    tiles.Clear();
    REQUIRE(navMesh.AppendTileCoordsNear(middle, DefaultTileWidth * 0.5 - 0.01, tiles));
    CHECK(tiles.Size() == 1);
}

TEST(NavDebugGeometry_RejectsBadDistance) {
    const NavMesh navMesh = FlatFloor(FloorHalf, Center);
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    Array<NavTileCoord> tiles(allocator);
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(navMesh.AppendTileCoordsNear(Center, -1.0, tiles).Error() == ErrorCode::InvalidArgument);
    CHECK(navMesh.AppendTileCoordsNear(Center, nan, tiles).Error() == ErrorCode::InvalidArgument);
    CHECK(navMesh.AppendTileCoordsNear(Vec3d(nan, 0.0, 0.0), 1.0, tiles).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(navMesh.AppendTileCoordsNear(Vec3d(0.0, nan, 0.0), 1.0, tiles).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(tiles.IsEmpty());
}

} // namespace rocks::test::nav_debug_geometry_tests_file
