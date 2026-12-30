// EQS 질의 보조 시험이다(Docs/Design/Navigation 3.7절 ND51–ND54): raycast 시작 표지, batch 투영,
// 여러 높이 투영, 경로 거리 검색.
#include "../Private/NavCoordinates.h"
#include "../Private/NavMeshState.h"
#include "NavTestGeometry.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Platform/PlatformMath.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks::test::nav_eqs_query_tests_file {

using nav_test_geometry::AddBox;
using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;

namespace {

constexpr double Half = 1000.0;           // cm(바닥 반 크기)
constexpr double BoxHalf = 200.0;         // cm(가운데 상자 반 크기)
constexpr double BoxHeight = 200.0;       // cm
constexpr double UpperFloorZ = 200.0;     // cm(겹친 위 바닥 높이)
constexpr double IslandGap = 400.0;       // cm(섬 사이 틈)
constexpr double HeightTolerance = 20.0;  // cm(cell 높이 근사)
constexpr double SearchDistance = 500.0;  // cm
constexpr double WideDistance = 5000.0;   // cm
constexpr double SearchStep = 50.0;       // cm(거리 훑기 간격)
constexpr double AttemptTolerance = 0.05; // cm(Detour float 계산과 double 재계산 차이)
constexpr uint32 TinyNodePool = 4;
constexpr uint16 AllPolyFlags = 0xffff;

// 2000 × 2000 바닥 가운데 400 × 400 × 200 상자다.
NavMesh FloorWithBox(const NavMeshGenerationSettings& generation = {}) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -Half, -Half, Half, Half, 0.0);
    (void)AddBox(geometry, 0.0, 0.0, BoxHalf, 0.0, BoxHeight);
    return BuildDefault(geometry, Bounds(-Half, -Half, -100, Half, Half, 400), generation);
}

// 아래 바닥(z 0)과 x < 0 쪽 위 바닥(z 200)이다.
NavMesh StackedFloors() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -Half, -Half, Half, Half, 0.0);
    (void)AddFloor(geometry, -Half, -Half, 0.0, Half, UpperFloorZ);
    return BuildDefault(geometry, Bounds(-Half, -Half, -100, Half, Half, 500));
}

// 바닥 둘: 왼쪽 [-2000, -200], 오른쪽 [200, 2000] (x), y는 [-500, 500].
NavMesh TwoIslands() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -2000.0, -500.0, -IslandGap * 0.5, 500.0, 0.0);
    (void)AddFloor(geometry, IslandGap * 0.5, -500.0, 2000.0, 500.0, 0.0);
    return BuildDefault(geometry, Bounds(-2000, -500, -100, 2000, 500, 300));
}

// 점과 선분의 수평(x·y) 거리 제곱이다(Detour dtDistancePtSegSqr2D와 같은 식).
double SegmentDistanceSquared2D(const Vec3d& point, const Vec3d& a, const Vec3d& b) noexcept {
    const double dx = b.x - a.x;
    const double dy = b.y - a.y;
    const double length = dx * dx + dy * dy;
    double t = length > 0.0 ? ((point.x - a.x) * dx + (point.y - a.y) * dy) / length : 0.0;
    t = math::Clamp(t, 0.0, 1.0);
    const double ex = a.x + t * dx - point.x;
    const double ey = a.y + t * dy - point.y;
    return ex * ex + ey * ey;
}

// 펼치지 않은 node가 3.7.2절 규칙을 지키는지 Detour 이웃으로 다시 계산한다: 원에 닿는 portal로
// 이어진 펼친 이웃 p마다 후보 = p 거리 + |p 위치 − portal 가운데|, node 거리 = 가장 작은 후보, 위치
// = 그 후보의 portal 가운데.
bool MatchesSmallestAttempt(NavMesh& navMesh, const Vec3d& origin, double distance,
                            const NavPathingDistanceResult& reach,
                            const NavPathingDistanceNode& node) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    double best = NumericLimits<double>::Max();
    Vec3d bestPosition;
    for (const NavPathingDistanceNode& parent : reach.Nodes()) {
        if (!parent.expanded) {
            continue;
        }

        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        if (dtStatusFailed(state->mesh->getTileAndPolyByRef(parent.poly, &tile, &poly))) {
            continue;
        }

        for (unsigned int link = poly->firstLink; link != DT_NULL_LINK;
             link = tile->links[link].next) {
            if (tile->links[link].ref != node.poly) {
                continue;
            }

            float left[3];
            float right[3];
            unsigned char fromType = 0;
            unsigned char toType = 0;
            if (dtStatusFailed(state->context.query->getPortalPoints(parent.poly, node.poly, left,
                                                                     right, fromType, toType))) {
                continue;
            }

            const Vec3d a = navigation::FromRecastPoint(left, state->origin);
            const Vec3d b = navigation::FromRecastPoint(right, state->origin);
            if (SegmentDistanceSquared2D(origin, a, b) > distance * distance) {
                continue;
            }

            const Vec3d portal = (a + b) * 0.5;
            const double candidate = parent.distance + Distance(parent.position, portal);
            if (candidate < best) {
                best = candidate;
                bestPosition = portal;
            }
        }
    }

    return math::Abs(best - node.distance) < AttemptTolerance &&
           Distance(bestPosition, node.position) < AttemptTolerance;
}

NavQueryFilter ExcludeAll(Allocator& allocator) noexcept {
    NavQueryFilter filter(allocator);
    filter.excludeFlags = AllPolyFlags;
    return filter;
}

} // namespace

TEST(Navigation_RaycastStartNotNavigable) {
    NavMesh navMesh = FloorWithBox();
    REQUIRE(navMesh.IsValid());

    NavRaycastResult outside = navMesh.Raycast({3000, 0, 0}, {800, 0, 0});
    CHECK(outside.result == NavQueryResult::Success && outside.hit);
    CHECK(outside.startNotNavigable);
    CHECK(outside.hitLocation == Vec3d(3000, 0, 0));

    // navmesh 위 시작은 막혀도 표지가 없다.
    NavRaycastResult blocked = navMesh.Raycast({-800, 0, 0}, {800, 0, 0});
    CHECK(blocked.result == NavQueryResult::Success && blocked.hit);
    CHECK(!blocked.startNotNavigable);
    NavRaycastResult open = navMesh.Raycast({-800, 700, 0}, {800, 700, 0});
    CHECK(!open.hit && !open.startNotNavigable);
}

TEST(Navigation_BatchProjectPoints) {
    NavMesh navMesh = FloorWithBox();
    REQUIRE(navMesh.IsValid());

    NavProjectionWork work[3];
    work[0].point = Vec3d(-600.0, 600.0, 30.0);
    work[1].point = Vec3d(5000.0, 0.0, 0.0);
    work[2].point = Vec3d(0.0, 0.0, platform::PlatformMath::Infinity<double>());
    work[1].projected = true; // 앞선 값은 지운다.
    REQUIRE(navMesh.BatchProjectPoints(Span<NavProjectionWork>(work, 3)));
    CHECK(work[0].projected);
    CHECK(math::Abs(work[0].location.location.x + 600.0) < 1.0);
    CHECK(math::Abs(work[0].location.location.y - 600.0) < 1.0);
    CHECK(math::Abs(work[0].location.location.z) < HeightTolerance);
    CHECK(work[0].location.polyRef != InvalidNavPolyRef);
    CHECK(!work[1].projected);
    CHECK(!work[2].projected);

    // 범위를 주면 그 범위다(높이 10이면 30 위 점이 닿지 않는다).
    NavProjectionWork high;
    high.point = Vec3d(-600.0, 600.0, 60.0);
    REQUIRE(navMesh.BatchProjectPoints(Span<NavProjectionWork>(&high, 1), Vec3d(10.0, 10.0, 10.0)));
    CHECK(!high.projected);

    // filter가 모든 다각형을 빼면 투영하지 않는다.
    SystemAllocator allocator;
    NavQueryFilter none = ExcludeAll(allocator);
    NavProjectionWork filtered;
    filtered.point = Vec3d(-600.0, 600.0, 30.0);
    REQUIRE(navMesh.BatchProjectPoints(Span<NavProjectionWork>(&filtered, 1), {}, &none));
    CHECK(!filtered.projected);

    CHECK(navMesh.BatchProjectPoints(Span<NavProjectionWork>()));
    CHECK(navMesh.BatchProjectPoints(Span<NavProjectionWork>(work, 1), Vec3d(-1.0, 1.0, 1.0))
              .Error() == ErrorCode::InvalidArgument);
    NavMesh empty;
    CHECK(empty.BatchProjectPoints(Span<NavProjectionWork>(work, 1)).Error() ==
          ErrorCode::NotReady);
    CHECK(!work[0].projected);
}

TEST(Navigation_ProjectPointMulti) {
    NavMesh navMesh = StackedFloors();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    Array<NavLocation> hits(allocator);

    // 두 층이 겹친 자리: 둘 다.
    const Vec3d point(-500.0, 0.0, 100.0);
    REQUIRE(navMesh.ProjectPointMulti(point, Vec3d(10.0, 10.0, 10.0), -100.0, 300.0, hits));
    REQUIRE(hits.Size() == 2u);
    bool lower = false;
    bool upper = false;
    for (const NavLocation& hit : hits) {
        CHECK(math::Abs(hit.location.x - point.x) < 0.01 &&
              math::Abs(hit.location.y - point.y) < 0.01);
        CHECK(hit.polyRef != InvalidNavPolyRef);
        lower = lower || math::Abs(hit.location.z) < HeightTolerance;
        upper = upper || math::Abs(hit.location.z - UpperFloorZ) < HeightTolerance;
    }

    CHECK(lower && upper);

    // 높이 범위가 위 층만 품는다.
    REQUIRE(navMesh.ProjectPointMulti(point, Vec3d(10.0, 10.0, 10.0), 150.0, 300.0, hits));
    REQUIRE(hits.Size() == 1u);
    CHECK(math::Abs(hits[0].location.z - UpperFloorZ) < HeightTolerance);

    // 한 층뿐인 자리와 바닥 밖.
    REQUIRE(navMesh.ProjectPointMulti({500.0, 0.0, 100.0}, Vec3d(10.0, 10.0, 10.0), -100.0, 300.0,
                                      hits));
    CHECK(hits.Size() == 1u);
    REQUIRE(navMesh.ProjectPointMulti({5000.0, 0.0, 0.0}, Vec3d(10.0, 10.0, 10.0), -100.0, 300.0,
                                      hits));
    CHECK(hits.IsEmpty());

    CHECK(navMesh.ProjectPointMulti(point, Vec3d(10.0, 10.0, 10.0), 300.0, -100.0, hits).Error() ==
          ErrorCode::InvalidArgument);
    NavMesh empty;
    CHECK(empty.ProjectPointMulti(point, Vec3d(10.0, 10.0, 10.0), -100.0, 300.0, hits).Error() ==
          ErrorCode::NotReady);
}

TEST(Navigation_SearchPathingDistance) {
    NavMesh navMesh = FloorWithBox();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    NavPathingDistanceResult reach(allocator);
    const Vec3d origin(-800.0, 0.0, 0.0);
    REQUIRE(navMesh.SearchPathingDistance(origin, SearchDistance, reach));
    REQUIRE(!reach.Nodes().IsEmpty());

    // 시작 node는 origin·거리 0·펼침이다.
    Result<NavLocation> start = navMesh.ProjectPoint(origin);
    REQUIRE(start);
    const NavPathingDistanceNode* first = reach.Find(start.Value().polyRef);
    REQUIRE(first != nullptr);
    CHECK(first == &reach.Nodes()[0]);
    CHECK(first->expanded && first->distance == 0.0);
    CHECK(first->position == origin);

    // 펼친 node는 거리 안, 펼치지 않은 node는 거절된 거리(≥ distance)다. 거리를 넓혀 가며 보면
    // portal만 원에 닿고 portal 가운데가 거리 밖인 node가 나온다.
    usize unexpanded = 0;
    for (double distance = SearchStep; distance <= WideDistance; distance += SearchStep) {
        REQUIRE(navMesh.SearchPathingDistance(origin, distance, reach));
        CHECK(!reach.OutOfNodes());
        for (const NavPathingDistanceNode& node : reach.Nodes()) {
            CHECK(node.poly != InvalidNavPolyRef);
            CHECK(reach.Find(node.poly) == &node);
            if (node.expanded) {
                CHECK(node.distance < distance);
            } else {
                ++unexpanded;
                CHECK(node.distance >= distance);
                CHECK(MatchesSmallestAttempt(navMesh, origin, distance, reach, node));
            }
        }
    }

    CHECK(unexpanded > 0u);
    REQUIRE(navMesh.SearchPathingDistance(origin, SearchDistance, reach));

    // 상자 너머 먼 다각형은 없다.
    Result<NavLocation> far = navMesh.ProjectPoint({800.0, 800.0, 0.0});
    REQUIRE(far);
    CHECK(reach.Find(far.Value().polyRef) == nullptr);
    CHECK(reach.Find(InvalidNavPolyRef) == nullptr);

    // filter가 모든 다각형을 빼면 시작 다각형이 없어 빈 결과다.
    NavQueryFilter none = ExcludeAll(allocator);
    REQUIRE(navMesh.SearchPathingDistance(origin, SearchDistance, reach, &none));
    CHECK(reach.Nodes().IsEmpty());

    // 시작 다각형이 없으면 빈 결과로 성공이다.
    REQUIRE(navMesh.SearchPathingDistance({0.0, 0.0, 5000.0}, SearchDistance, reach));
    CHECK(reach.Nodes().IsEmpty());

    CHECK(navMesh.SearchPathingDistance(origin, 0.0, reach).Error() == ErrorCode::InvalidArgument);
    CHECK(navMesh.SearchPathingDistance(origin, platform::PlatformMath::Infinity<double>(), reach)
              .Error() == ErrorCode::InvalidArgument);
    NavMesh empty;
    CHECK(empty.SearchPathingDistance(origin, SearchDistance, reach).Error() ==
          ErrorCode::NotReady);
}

TEST(Navigation_SearchPathingDistanceIslandsAndPool) {
    NavMesh islands = TwoIslands();
    REQUIRE(islands.IsValid());
    SystemAllocator allocator;
    NavPathingDistanceResult reach(allocator);
    REQUIRE(islands.SearchPathingDistance({-1000.0, 0.0, 0.0}, WideDistance, reach));
    REQUIRE(!reach.Nodes().IsEmpty());
    for (const NavPathingDistanceNode& node : reach.Nodes()) {
        CHECK(node.position.x < 0.0);
    }

    Result<NavLocation> right = islands.ProjectPoint({1000.0, 0.0, 0.0});
    REQUIRE(right);
    CHECK(reach.Find(right.Value().polyRef) == nullptr);

    // node pool이 모자라면 outOfNodes다.
    NavMeshGenerationSettings tiny;
    tiny.maxSearchNodes = TinyNodePool;
    NavMesh small = FloorWithBox(tiny);
    REQUIRE(small.IsValid());
    REQUIRE(small.SearchPathingDistance({-800.0, 0.0, 0.0}, WideDistance, reach));
    CHECK(reach.OutOfNodes());
    CHECK(reach.Nodes().Size() <= TinyNodePool);
}

} // namespace rocks::test::nav_eqs_query_tests_file
