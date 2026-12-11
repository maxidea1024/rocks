// navmesh 질의 시험이다(Docs/Design/Navigation 4.5절 NV1): 경로(상자 돌아가기, 끊어진 섬, navmesh
// 밖 끝점, 비용 상한, node pool, 시작점 밖, 같은 점), 투영, raycast(막힘·안 막힘·시작점 밖·겹친
// 층), 임의 점 (이어진 다각형·같은 seed·음수 반경).
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Platform/PlatformMath.h>

namespace rocks::test::nav_mesh_query_tests_file {

using nav_test_geometry::AddBox;
using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;
using nav_test_geometry::PathQuery;
using nav_test_geometry::Succeeded;

namespace {

constexpr double Half = 1000.0;        // cm(바닥 반 크기)
constexpr double BoxHalf = 200.0;      // cm(가운데 상자 반 크기)
constexpr double BoxHeight = 200.0;    // cm
constexpr double CellTolerance = 19.0; // cm(기본 cellSize)
constexpr double IslandGap = 400.0;    // cm(섬 사이 틈)
constexpr int RandomDraws = 32;
constexpr uint64 RandomSeed = 1234;

// 2000 × 2000 바닥 가운데 400 × 400 × 200 상자다.
NavMesh FloorWithBox() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -Half, -Half, Half, Half, 0.0);
    (void)AddBox(geometry, 0.0, 0.0, BoxHalf, 0.0, BoxHeight);
    return BuildDefault(geometry, Bounds(-Half, -Half, -100, Half, Half, 400));
}

// 바닥 둘: 왼쪽 [-2000, -200], 오른쪽 [200, 2000] (x), y는 [-500, 500].
NavMesh TwoIslands() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -2000.0, -500.0, -IslandGap * 0.5, 500.0, 0.0);
    (void)AddFloor(geometry, IslandGap * 0.5, -500.0, 2000.0, 500.0, 0.0);
    return BuildDefault(geometry, Bounds(-2000, -500, -100, 2000, 500, 300));
}

} // namespace

TEST(Navigation_PathGoesAroundBox) {
    NavMesh navMesh = FloorWithBox();
    REQUIRE(navMesh.IsValid());
    NavPathResult path = navMesh.FindPath(PathQuery({-800, 10, 0}, {800, 10, 0}));
    REQUIRE(Succeeded(path));
    CHECK(!path.partial);
    CHECK(path.path.Length() > 1600.0 + 1.0);
    CHECK(path.path.points.Size() >= 3u);

    const double clearance = BoxHalf + NavAgentSettings{}.radius - CellTolerance;
    for (const NavPathPoint& point : path.path.points) {
        const bool outside =
            math::Abs(point.location.x) >= clearance || math::Abs(point.location.y) >= clearance;
        CHECK(outside);
    }
}

TEST(Navigation_PathToIslandIsPartial) {
    NavMesh navMesh = TwoIslands();
    REQUIRE(navMesh.IsValid());
    NavPathQuery query = PathQuery({-1500, 0, 0}, {1500, 0, 0});
    NavPathResult partial = navMesh.FindPath(query);
    REQUIRE(Succeeded(partial));
    CHECK(partial.partial && partial.path.partial);
    // 왼쪽 섬 오른쪽 끝(틈 앞)까지 간다.
    const NavPathPoint& last = partial.path.points[partial.path.points.Size() - 1];
    CHECK(last.location.x < -IslandGap * 0.5 && last.location.x > -IslandGap * 0.5 - 100.0);

    query.allowPartialPaths = false;
    CHECK(navMesh.FindPath(query).result == NavQueryResult::Fail);
}

TEST(Navigation_EndOffNavMesh) {
    NavMesh navMesh = FloorWithBox();
    REQUIRE(navMesh.IsValid());
    NavPathQuery query = PathQuery({-800, 600, 0}, {3000, 600, 0});
    CHECK(navMesh.FindPath(query).result == NavQueryResult::Fail);

    // 끝점 쪽으로 가장 가까이 간 부분 경로(Rocks.patch endRef 0).
    query.requireNavigableEndLocation = false;
    NavPathResult path = navMesh.FindPath(query);
    REQUIRE(Succeeded(path));
    CHECK(path.partial);
    const NavPathPoint& last = path.path.points[path.path.points.Size() - 1];
    CHECK(last.location.x > Half - 100.0 && last.location.x < Half);
    // 끝 다각형은 heuristic(통로 node 위치 — 다각형 가장자리 가운데)이 가장 작은 것이라 끝점의 y를
    // 지나지 않을 수 있다(UE와 같다). 시작점보다 끝점에 훨씬 가깝기만 본다.
    const double startDistance = (query.end - query.start).Length();
    CHECK((query.end - last.location).Length() < startDistance - 1500.0);

    query.allowPartialPaths = false;
    CHECK(navMesh.FindPath(query).result == NavQueryResult::Fail);
}

TEST(Navigation_CostLimitGivesPartialPath) {
    NavMesh navMesh = TwoIslands();
    REQUIRE(navMesh.IsValid());
    NavPathQuery query = PathQuery({-1900, 0, 0}, {-300, 0, 0});
    NavPathResult full = navMesh.FindPath(query);
    REQUIRE(Succeeded(full));
    CHECK(!full.partial);

    query.costLimit = 300.0;
    NavPathResult limited = navMesh.FindPath(query);
    REQUIRE(Succeeded(limited));
    CHECK(limited.partial);
    CHECK(limited.path.Length() < full.path.Length());

    // 전체 비용보다 큰 한도는 결과를 바꾸지 않는다.
    query.costLimit = full.path.cost * 2.0;
    NavPathResult roomy = navMesh.FindPath(query);
    REQUIRE(Succeeded(roomy));
    CHECK(!roomy.partial);
    CHECK(roomy.path.points.Size() == full.path.points.Size());

    query.costLimit = -1.0;
    CHECK(navMesh.FindPath(query).result == NavQueryResult::Invalid);
}

TEST(Navigation_SmallNodePoolRunsOutOfNodes) {
    NavMeshGenerationSettings generation;
    generation.maxSearchNodes = MinNavSearchNodes;
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -4000, -300, 4000, 300, 0.0));
    NavMesh navMesh = BuildDefault(geometry, Bounds(-4000, -300, -100, 4000, 300, 300), generation);
    REQUIRE(navMesh.IsValid());
    NavPathResult path = navMesh.FindPath(PathQuery({-3800, 0, 0}, {3800, 0, 0}));
    REQUIRE(Succeeded(path));
    CHECK(path.outOfNodes);
    CHECK(path.partial);
}

TEST(Navigation_StartOffNavMeshAndSamePoint) {
    NavMesh navMesh = FloorWithBox();
    REQUIRE(navMesh.IsValid());
    NavPathResult off = navMesh.FindPath(PathQuery({3000, 0, 0}, {-800, 0, 0}));
    CHECK(off.result == NavQueryResult::Error && off.startNotNavigable);

    NavPathResult same = navMesh.FindPath(PathQuery({-800, 0, 0}, {-800, 0, 0.00001}));
    REQUIRE(Succeeded(same));
    CHECK(same.path.points.Size() == 1u);
    CHECK((same.path.points[0].flags & NavPathPointEnd) != 0);

    NavPathQuery invalid = PathQuery({-800, 0, 0}, {800, 0, 0});
    invalid.queryExtent = Vec3d(-1.0, 50.0, 50.0);
    CHECK(navMesh.FindPath(invalid).result == NavQueryResult::Invalid);
    invalid = PathQuery({platform::PlatformMath::QuietNaN<double>(), 0, 0}, {800, 0, 0});
    CHECK(navMesh.FindPath(invalid).result == NavQueryResult::Invalid);
}

TEST(Navigation_Raycast) {
    NavMesh navMesh = FloorWithBox();
    REQUIRE(navMesh.IsValid());

    // 막히지 않음: 끝점.
    NavRaycastResult open = navMesh.Raycast({-800, 700, 0}, {800, 700, 0});
    CHECK(open.result == NavQueryResult::Success && !open.hit);
    CHECK(open.hitLocation == Vec3d(800, 700, 0));
    CHECK(open.hitPoly != InvalidNavPolyRef);

    // 상자에 막힘: 상자 앞(반경만큼 떨어진 곳)에서 멈춘다.
    NavRaycastResult blocked = navMesh.Raycast({-800, 0, 0}, {800, 0, 0});
    CHECK(blocked.result == NavQueryResult::Success && blocked.hit);
    CHECK(blocked.hitLocation.x < -BoxHalf && blocked.hitLocation.x > -BoxHalf - 100.0);
    CHECK(math::Abs(blocked.hitLocation.y) < 1.0);
    CHECK(blocked.hitPoly != InvalidNavPolyRef);

    // 시작점이 navmesh 밖이면 시작점에서 막힌다.
    NavRaycastResult outside = navMesh.Raycast({3000, 0, 0}, {800, 0, 0});
    CHECK(outside.result == NavQueryResult::Success && outside.hit);
    CHECK(outside.hitLocation == Vec3d(3000, 0, 0));
    CHECK(outside.hitPoly == InvalidNavPolyRef);

    CHECK(navMesh.Raycast({0, 0, platform::PlatformMath::Infinity<double>()}, {0, 0, 0}).result ==
          NavQueryResult::Invalid);
}

TEST(Navigation_RaycastStartsOnContainingLayer) {
    // 아래 바닥(z 0, x [-1000, 1000])과 위 바닥(z 200, x [-1000, 0]). 점 (10, 0, 190)은 위 바닥
    // 가장자리에 수평으로 더 가깝지만(가장 가까운 다각형 = 위) 수평으로 품는 다각형은 아래
    // 바닥이다.
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -Half, -Half, Half, Half, 0.0));
    REQUIRE(AddFloor(geometry, -Half, -Half, 0.0, Half, 200.0));
    NavMesh navMesh = BuildDefault(geometry, Bounds(-Half, -Half, -100, Half, Half, 500));
    REQUIRE(navMesh.IsValid());

    const Vec3d start(10.0, 0.0, 190.0);
    Result<NavLocation> nearest = navMesh.ProjectPoint(start);
    REQUIRE(nearest);
    CHECK(math::Abs(nearest.Value().location.z - 200.0) < 20.0);

    NavRaycastResult ray = navMesh.Raycast(start, {800, 0, 0});
    CHECK(ray.result == NavQueryResult::Success && !ray.hit);
}

TEST(Navigation_RandomReachablePoint) {
    NavMesh navMesh = TwoIslands();
    REQUIRE(navMesh.IsValid());
    RandomStream random(RandomSeed);
    for (int i = 0; i < RandomDraws; ++i) {
        Result<NavLocation> point =
            navMesh.RandomReachablePointInRadius({-400, 0, 0}, 600.0, random);
        REQUIRE(point);
        // 이어진 왼쪽 섬 위에만 나온다(오른쪽 섬은 원과 닿아도 이어지지 않았다).
        CHECK(point.Value().location.x < -IslandGap * 0.5);
        CHECK(point.Value().polyRef != InvalidNavPolyRef);
        Result<NavLocation> projected =
            navMesh.ProjectPoint(point.Value().location, Vec3d(1.0, 1.0, 20.0));
        CHECK(static_cast<bool>(projected));
    }

    RandomStream first(RandomSeed);
    RandomStream second(RandomSeed);
    Result<NavLocation> a = navMesh.RandomReachablePointInRadius({-1000, 0, 0}, 500.0, first);
    Result<NavLocation> b = navMesh.RandomReachablePointInRadius({-1000, 0, 0}, 500.0, second);
    REQUIRE(a && b);
    CHECK(a.Value().location == b.Value().location);

    Result<NavLocation> negative = navMesh.RandomReachablePointInRadius({-1000, 0, 0}, -1.0, first);
    CHECK(!negative && negative.Error() == ErrorCode::InvalidArgument);
    Result<NavLocation> offMesh = navMesh.RandomReachablePointInRadius({0, 5000, 0}, 100.0, first);
    CHECK(!offMesh && offMesh.Error() == ErrorCode::NotFound);
    NavMesh none;
    Result<NavLocation> empty = none.RandomReachablePointInRadius({0, 0, 0}, 100.0, first);
    CHECK(!empty && empty.Error() == ErrorCode::NotReady);
}

} // namespace rocks::test::nav_mesh_query_tests_file
