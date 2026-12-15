// navmesh 질의 시험이다(Docs/Design/Navigation 4.5절 NV1): 경로(상자 돌아가기, 끊어진 섬, navmesh
// 밖 끝점, 비용 상한, node pool, 시작점 밖, 같은 점), 투영, raycast(막힘·안 막힘·시작점 밖·겹친
// 층), 임의 점 (이어진 다각형·같은 seed·음수 반경), 원 안 투영 임의 점(6.6절 NV6d — 섬, 첫 투영,
// 대체 경로, 오류, filter).
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Platform/PlatformMath.h>
#include <World/Navigation/NavQueryFilter.h>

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
// 원 안 투영 시험(NV6d): 원 가장자리 쪽 바닥 조각과 반경이다.
constexpr double PatchMinX = 700.0;    // cm
constexpr double PatchMaxX = 950.0;    // cm
constexpr double PatchHalfY = 150.0;   // cm
constexpr double PatchRadius = 1000.0; // cm
// 첫 후보가 바닥 조각에서 이만큼 떨어지면 투영이 실패한다(기본 범위 50 + 여유).
constexpr double ProjectionMiss = 100.0; // cm
// 첫 후보가 바닥 조각 가장자리에서 이만큼 안이면 투영이 그 자리다: 깎임(agent 반경을 cell로 올림 +
// 격자 정렬 cell 하나)에 여유 cell 하나를 더한다.
const double ProjectionHit =
    (math::Ceil(static_cast<double>(DefaultNavAgentRadius) / DefaultNavCellSize) + 2.0) *
    static_cast<double>(DefaultNavCellSize); // cm
// 투영 실패를 확인하는 높이 범위다(cm — 바닥 높이 차이보다 충분히 크다).
constexpr double ProbeHeightExtent = 1000.0;
constexpr double ProjectionTolerance = 0.5; // cm(투영 점의 수평 차이)
// 조건에 맞는 첫 후보 seed를 찾는 범위다(결정적 계산).
constexpr uint64 SeedSearchLimit = 20000;
// 모든 다각형 flag를 빼는 filter 값이다.
constexpr uint16 AllPolyFlags = 0xffff;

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

// 원 가장자리 쪽 바닥 조각 하나뿐인 navmesh다(origin = 원점, 반경 PatchRadius).
NavMesh EdgePatch() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, PatchMinX, -PatchHalfY, PatchMaxX, PatchHalfY, 0.0);
    return BuildDefault(geometry, Bounds(-1100, -1100, -100, 1100, 1100, 300));
}

// seed로 RandomPointInNavigableRadius가 처음 고를 원 안 후보 점이다(6.6절 난수 차례 — 각도, u1,
// u2).
Vec3d FirstCandidate(const Vec3d& origin, double radius, uint64 seed) noexcept {
    RandomStream random(seed);
    const double angle = math::TwoPi<double> * static_cast<double>(random.NextFloat01());
    const double sum =
        static_cast<double>(random.NextFloat01()) + static_cast<double>(random.NextFloat01());
    const double distance = radius * (sum > 1.0 ? 2.0 - sum : sum);
    return Vec3d(origin.x + math::Cos(angle) * distance, origin.y + math::Sin(angle) * distance,
                 origin.z);
}

// 점에서 바닥 조각 사각형까지 수평 거리다(안이면 음수 — 가장자리까지 거리의 음수).
double PatchDistance(const Vec3d& point) noexcept {
    const double dx = math::Max(PatchMinX - point.x, point.x - PatchMaxX);
    const double dy = math::Abs(point.y) - PatchHalfY;
    if (dx <= 0.0 && dy <= 0.0) {
        return math::Max(dx, dy);
    }

    const double ox = math::Max(dx, 0.0);
    const double oy = math::Max(dy, 0.0);
    return math::Sqrt(ox * ox + oy * oy);
}

// 결과 점이 그 다각형 위인지다(작은 범위 투영이 같은 다각형을 낸다).
bool OnItsPoly(NavMesh& navMesh, const NavLocation& location) noexcept {
    Result<NavLocation> projected = navMesh.ProjectPoint(location.location, Vec3d(1.0, 1.0, 20.0));
    return location.polyRef != InvalidNavPolyRef && projected &&
           projected.Value().polyRef == location.polyRef;
}

// 결과 점이 navmesh 위인지다(작은 범위 투영이 제자리다 — 변 위 점은 이웃 다각형 ref일 수 있다).
bool OnNavMesh(NavMesh& navMesh, const NavLocation& location) noexcept {
    Result<NavLocation> projected = navMesh.ProjectPoint(location.location, Vec3d(1.0, 1.0, 20.0));
    return location.polyRef != InvalidNavPolyRef && projected &&
           math::Abs(projected.Value().location.x - location.location.x) < ProjectionTolerance &&
           math::Abs(projected.Value().location.y - location.location.y) < ProjectionTolerance;
}

// 첫 후보의 바닥 조각 거리가 조건에 맞는 첫 seed다(없으면 0).
template <typename Predicate>
uint64 FindSeed(Predicate predicate) noexcept {
    for (uint64 seed = 1; seed <= SeedSearchLimit; ++seed) {
        if (predicate(PatchDistance(FirstCandidate(Vec3d::Zero(), PatchRadius, seed)))) {
            return seed;
        }
    }

    return 0;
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

    // 위 바닥 가장자리(agent 반경만큼 깎임)가 들도록 기본보다 넓은 범위로 투영한다.
    const Vec3d start(10.0, 0.0, 190.0);
    Result<NavLocation> nearest = navMesh.ProjectPoint(start, Vec3d(100.0, 100.0, 250.0));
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

TEST(Navigation_RandomNavigablePointIslands) {
    // origin이 틈 위여도(첫 투영은 범위 상자 밖 다각형을 버린다) 원 안 섬 위 점이 나온다.
    NavMesh navMesh = TwoIslands();
    REQUIRE(navMesh.IsValid());
    RandomStream random(RandomSeed);
    for (int i = 0; i < RandomDraws; ++i) {
        Result<NavLocation> point = navMesh.RandomPointInNavigableRadius({0, 0, 0}, 600.0, random);
        REQUIRE(point);
        CHECK(math::Abs(point.Value().location.x) > IslandGap * 0.5);
        CHECK(OnNavMesh(navMesh, point.Value()));
    }

    // 왼쪽 섬 위 origin에서 Reachable은 왼쪽 섬만 내지만(Navigation_RandomReachablePoint) 이 질의는
    // 이어지지 않은 오른쪽 섬도 고른다.
    usize right = 0;
    for (int i = 0; i < RandomDraws; ++i) {
        Result<NavLocation> point =
            navMesh.RandomPointInNavigableRadius({-400, 0, 0}, 1000.0, random);
        REQUIRE(point);
        right += point.Value().location.x > IslandGap * 0.5 ? 1u : 0u;
    }

    CHECK(right > 0u);

    // 같은 난수 상태면 같은 점이다.
    RandomStream first(RandomSeed);
    RandomStream second(RandomSeed);
    Result<NavLocation> a = navMesh.RandomPointInNavigableRadius({-1000, 0, 0}, 500.0, first);
    Result<NavLocation> b = navMesh.RandomPointInNavigableRadius({-1000, 0, 0}, 500.0, second);
    REQUIRE(a && b);
    CHECK(a.Value().location == b.Value().location);
    CHECK(a.Value().polyRef == b.Value().polyRef);
}

TEST(Navigation_RandomNavigablePointProjects) {
    // 첫 후보가 바닥 조각 안이면 그 자리로 투영한다(대체 경로를 타지 않는다).
    NavMesh navMesh = EdgePatch();
    REQUIRE(navMesh.IsValid());
    const uint64 seed = FindSeed([](double distance) { return distance < -ProjectionHit; });
    REQUIRE(seed != 0u);
    const Vec3d candidate = FirstCandidate(Vec3d::Zero(), PatchRadius, seed);
    RandomStream random(seed);
    Result<NavLocation> point =
        navMesh.RandomPointInNavigableRadius(Vec3d::Zero(), PatchRadius, random);
    REQUIRE(point);
    CHECK(math::Abs(point.Value().location.x - candidate.x) < ProjectionTolerance);
    CHECK(math::Abs(point.Value().location.y - candidate.y) < ProjectionTolerance);
    CHECK(math::Abs(point.Value().location.z) < CellTolerance);
    CHECK(OnItsPoly(navMesh, point.Value()));
}

TEST(Navigation_RandomNavigablePointFallback) {
    // 첫 후보 둘레에 navmesh가 없으면 대체 경로가 원 안 다각형 위 origin에 가장 가까운 점을 낸다.
    NavMesh navMesh = EdgePatch();
    REQUIRE(navMesh.IsValid());
    const uint64 seed = FindSeed([](double distance) { return distance > ProjectionMiss; });
    REQUIRE(seed != 0u);
    // 첫 후보는 기본 수평 범위로 투영되지 않는다(높이는 넉넉히).
    const Vec3d candidate = FirstCandidate(Vec3d::Zero(), PatchRadius, seed);
    CHECK(!navMesh.ProjectPoint(candidate,
                                Vec3d(DefaultNavQueryExtentHorizontal,
                                      DefaultNavQueryExtentHorizontal, ProbeHeightExtent)));
    RandomStream random(seed);
    Result<NavLocation> point =
        navMesh.RandomPointInNavigableRadius(Vec3d::Zero(), PatchRadius, random);
    REQUIRE(point);
    const Vec3d location = point.Value().location;
    CHECK(location.Length() < PatchRadius);
    CHECK(math::Max(math::Abs(location.x - candidate.x), math::Abs(location.y - candidate.y)) >
          DefaultNavQueryExtentHorizontal);
    CHECK(OnNavMesh(navMesh, point.Value()));
    CHECK(location.x > PatchMinX - CellTolerance);
    CHECK(location.x < PatchMaxX + CellTolerance);
    CHECK(math::Abs(location.y) < PatchHalfY + CellTolerance);

    // 반경이 조각에 닿지 않으면(가장 가까운 점이 반경 밖) NotFound다. 반경 0도 같다.
    RandomStream other(seed);
    Result<NavLocation> shortRadius =
        navMesh.RandomPointInNavigableRadius(Vec3d::Zero(), PatchMinX * 0.5, other);
    CHECK(!shortRadius && shortRadius.Error() == ErrorCode::NotFound);
    Result<NavLocation> zero = navMesh.RandomPointInNavigableRadius(Vec3d::Zero(), 0.0, other);
    CHECK(!zero && zero.Error() == ErrorCode::NotFound);
}

TEST(Navigation_RandomNavigablePointNearestLayer) {
    // 첫 투영은 후보 높이(origin.z)에 3차원으로 가장 가까운 층을 고른다(6.9절 차이 40).
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -Half, -Half, Half, Half, 0.0));
    REQUIRE(AddFloor(geometry, -Half, -Half, 0.0, Half, 200.0));
    NavMesh navMesh = BuildDefault(geometry, Bounds(-Half, -Half, -100, Half, Half, 500));
    REQUIRE(navMesh.IsValid());
    RandomStream random(RandomSeed);
    for (int i = 0; i < RandomDraws; ++i) {
        Result<NavLocation> point =
            navMesh.RandomPointInNavigableRadius({-500, 0, 190}, 100.0, random);
        REQUIRE(point);
        CHECK(math::Abs(point.Value().location.z - 200.0) < CellTolerance);
    }
}

TEST(Navigation_RandomNavigablePointErrors) {
    NavMesh navMesh = TwoIslands();
    REQUIRE(navMesh.IsValid());
    RandomStream random(RandomSeed);
    const double nan = platform::PlatformMath::QuietNaN<double>();
    Result<NavLocation> nanOrigin =
        navMesh.RandomPointInNavigableRadius({nan, 0, 0}, 100.0, random);
    CHECK(!nanOrigin && nanOrigin.Error() == ErrorCode::InvalidArgument);
    Result<NavLocation> negative = navMesh.RandomPointInNavigableRadius({0, 0, 0}, -1.0, random);
    CHECK(!negative && negative.Error() == ErrorCode::InvalidArgument);
    Result<NavLocation> nanRadius = navMesh.RandomPointInNavigableRadius({0, 0, 0}, nan, random);
    CHECK(!nanRadius && nanRadius.Error() == ErrorCode::InvalidArgument);
    Result<NavLocation> offMesh = navMesh.RandomPointInNavigableRadius({0, 5000, 0}, 100.0, random);
    CHECK(!offMesh && offMesh.Error() == ErrorCode::NotFound);
    NavMesh none;
    Result<NavLocation> empty = none.RandomPointInNavigableRadius({0, 0, 0}, 100.0, random);
    CHECK(!empty && empty.Error() == ErrorCode::NotReady);

    // 모든 flag를 빼는 filter는 첫 투영과 대체 경로 모두에서 다각형을 뺀다.
    SystemAllocator allocator;
    NavQueryFilter excluding(allocator);
    excluding.excludeFlags = AllPolyFlags;
    for (int i = 0; i < RandomDraws; ++i) {
        Result<NavLocation> filtered =
            navMesh.RandomPointInNavigableRadius({-1000, 0, 0}, 500.0, random, &excluding);
        CHECK(!filtered && filtered.Error() == ErrorCode::NotFound);
    }
}

// 3.2절 개정 91: string pulling을 건너뛰면 점은 투영한 시작·끝 둘이고 통로·비용은 그대로다.
TEST(Navigation_SkipStringPullingKeepsCorridor) {
    NavMesh navMesh = FloorWithBox();
    REQUIRE(navMesh.IsValid());
    NavPathQuery query = PathQuery({-800, 10, 0}, {800, 10, 0});
    NavPathResult pulled = navMesh.FindPath(query);
    REQUIRE(Succeeded(pulled));
    REQUIRE(pulled.path.points.Size() >= 3u);

    query.skipStringPulling = true;
    NavPathResult skipped = navMesh.FindPath(query);
    REQUIRE(Succeeded(skipped));
    CHECK(!skipped.partial);
    REQUIRE(skipped.path.points.Size() == 2u);
    REQUIRE(skipped.path.corridor.Size() == pulled.path.corridor.Size());
    for (usize index = 0; index < pulled.path.corridor.Size(); ++index) {
        CHECK(skipped.path.corridor[index] == pulled.path.corridor[index]);
    }

    CHECK(skipped.path.cost == pulled.path.cost);
    const NavPathPoint& first = skipped.path.points[0];
    const NavPathPoint& last = skipped.path.points[1];
    CHECK(first.flags == NavPathPointStart && last.flags == NavPathPointEnd);
    CHECK(first.polyRef == pulled.path.corridor[0]);
    CHECK(last.polyRef == pulled.path.corridor[pulled.path.corridor.Size() - 1]);
    CHECK(math::Abs(first.location.x + 800.0) < ProjectionTolerance);
    CHECK(math::Abs(last.location.x - 800.0) < ProjectionTolerance);
    CHECK(!first.customLinkId.IsValid() && !last.customLinkId.IsValid());
}

// 3.2절 개정 91: 부분 경로도 끝점은 투영한 끝점(끝 poly — 통로 밖)이고 부분 표지는 남는다(UE
// EndLoc·EndPolyID).
TEST(Navigation_SkipStringPullingPartialEnd) {
    NavMesh navMesh = TwoIslands();
    REQUIRE(navMesh.IsValid());
    NavPathQuery query = PathQuery({-1500, 0, 0}, {1500, 0, 0});
    query.skipStringPulling = true;
    NavPathResult partial = navMesh.FindPath(query);
    REQUIRE(Succeeded(partial));
    CHECK(partial.partial && partial.path.partial);
    REQUIRE(partial.path.points.Size() == 2u);
    const NavPathPoint& last = partial.path.points[1];
    CHECK(last.location.x > IslandGap * 0.5);
    bool inCorridor = false;
    for (const NavPolyRef poly : partial.path.corridor) {
        inCorridor = inCorridor || poly == last.polyRef;
    }

    CHECK(!inCorridor);
}

} // namespace rocks::test::nav_mesh_query_tests_file
