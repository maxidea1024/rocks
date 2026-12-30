// navmesh 빌드 시험이다(Docs/Design/Navigation 4.5절 NV1): 설정 기본값·거부, 좌표·감김(앞면 바닥,
// 뒤집은 감김, 먼 원점, 축 부호, 범위 높이 성분), 여러 tile·빈 경계, agent(침식·단 높이·경사·낮은
// 천장), 경계 밖 거르기, Recast 한도 거부, 분할 방식. NV2c(4.7절): 떨어진 경계 사이 tile 없음,
// 겹친 경계, scheduler 빌드와 직렬 빌드의 tile byte 같음.
#include <Navigation/NavMeshTileBytes.h>
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Platform/PlatformMath.h>
#include <Task/WorkerScheduler.h>

namespace rocks::test::nav_mesh_build_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::AddQuad;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;
using nav_test_geometry::BuildIn;
using nav_test_geometry::PathQuery;
using nav_test_geometry::Succeeded;

namespace {

constexpr double FloorHalf = 1000.0;     // cm
constexpr double HeightTolerance = 15.0; // cm(detail mesh 오차 + cell 높이)
// 기본 tile 너비(trunc(1000 / 19) × 19 = 988 cm)의 배수인 약 10 km다. 원점이 tile 격자에 맞춰지므로
// 배수여야 두 navmesh의 원점 상대 형상이 같다.
constexpr double DefaultTileWidth = 988.0;
constexpr double FarOffset = DefaultTileWidth * 1012.0; // cm
constexpr double CellTolerance = 19.0;                  // cm(기본 cellSize — voxel 경계 오차)

NavGeometry Floor(double z = 0.0, bool up = true) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, z, up);
    return geometry;
}

Box<double> FloorBounds(double offsetX = 0.0, double offsetY = 0.0) noexcept {
    return Bounds(offsetX - FloorHalf, offsetY - FloorHalf, -200.0, offsetX + FloorHalf,
                  offsetY + FloorHalf, 600.0);
}

bool Rejected(const NavAgentSettings& agent, const NavMeshGenerationSettings& generation) noexcept {
    const NavGeometry geometry = Floor();
    Result<NavMesh> built = BuildIn(geometry, FloorBounds(), agent, generation);
    return !built && built.Error() == ErrorCode::InvalidArgument;
}

} // namespace

TEST(Navigation_SettingsDefaultsMatchUnreal) {
    const NavAgentSettings agent;
    CHECK(agent.radius == 34.0f);
    CHECK(agent.height == 144.0f);
    CHECK(agent.maxStepHeight == 35.0f);
    CHECK(agent.maxSlope == 44.0f);
    CHECK(agent.defaultQueryExtent == Vec3d(50.0, 50.0, 250.0));
    CHECK(static_cast<bool>(NavAgentSettings::Validate(agent)));

    const NavMeshGenerationSettings generation;
    CHECK(generation.tileSize == 1000.0f);
    CHECK(generation.cellSize == 19.0f);
    CHECK(generation.cellHeight == 10.0f);
    CHECK(generation.minRegionArea == 0.0f);
    CHECK(generation.mergeRegionSize == 400.0f);
    CHECK(generation.maxSimplificationError == 1.3f);
    CHECK(generation.partitioning == NavRegionPartitioning::Watershed);
    CHECK(generation.maxSearchNodes == 2048u);
    CHECK(generation.heuristicScale == 0.999f);
    CHECK(generation.verticalDeviationFromGroundCompensation == 0.0f);
    CHECK(static_cast<bool>(NavMeshGenerationSettings::Validate(generation)));
}

TEST(Navigation_SettingsRejectOutOfRange) {
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const NavMeshGenerationSettings generation;
    auto agentRejected = [&](auto change) noexcept {
        NavAgentSettings agent;
        change(agent);
        return !NavAgentSettings::Validate(agent) && Rejected(agent, generation);
    };
    CHECK(agentRejected([](NavAgentSettings& a) noexcept { a.radius = -1.0f; }));
    CHECK(agentRejected([](NavAgentSettings& a) noexcept { a.radius = 100001.0f; }));
    CHECK(agentRejected([&](NavAgentSettings& a) noexcept { a.height = nan; }));
    CHECK(agentRejected([](NavAgentSettings& a) noexcept { a.maxStepHeight = -0.5f; }));
    CHECK(agentRejected([](NavAgentSettings& a) noexcept { a.maxSlope = 89.5f; }));
    CHECK(agentRejected([](NavAgentSettings& a) noexcept { a.defaultQueryExtent.z = -1.0; }));

    const NavAgentSettings agent;
    auto generationRejected = [&](auto change) noexcept {
        NavMeshGenerationSettings settings;
        change(settings);
        return !NavMeshGenerationSettings::Validate(settings) && Rejected(agent, settings);
    };
    CHECK(generationRejected([](NavMeshGenerationSettings& g) noexcept { g.tileSize = 299.0f; }));
    CHECK(generationRejected([](NavMeshGenerationSettings& g) noexcept { g.cellSize = 0.5f; }));
    CHECK(
        generationRejected([](NavMeshGenerationSettings& g) noexcept { g.cellHeight = 2000.0f; }));
    CHECK(generationRejected(
        [&](NavMeshGenerationSettings& g) noexcept { g.mergeRegionSize = nan; }));
    CHECK(
        generationRejected([](NavMeshGenerationSettings& g) noexcept { g.minRegionArea = -1.0f; }));
    CHECK(generationRejected(
        [](NavMeshGenerationSettings& g) noexcept { g.maxSearchNodes = MinNavSearchNodes - 1; }));
    CHECK(generationRejected(
        [](NavMeshGenerationSettings& g) noexcept { g.maxSearchNodes = 65536; }));
    CHECK(generationRejected(
        [](NavMeshGenerationSettings& g) noexcept { g.heuristicScale = 0.05f; }));
    CHECK(generationRejected([](NavMeshGenerationSettings& g) noexcept {
        g.partitioning = static_cast<NavRegionPartitioning>(7);
    }));
    CHECK(generationRejected([](NavMeshGenerationSettings& g) noexcept {
        g.verticalDeviationFromGroundCompensation = -1.0f;
    }));

    // 형상·경계 거부.
    NavGeometry broken = Floor();
    (void)broken.indices.TryPushBack(0);
    CHECK(!BuildIn(broken, FloorBounds(), agent, generation));
    NavGeometry outOfRange = Floor();
    outOfRange.indices[0] = 99;
    CHECK(!BuildIn(outOfRange, FloorBounds(), agent, generation));
    NavGeometry notFinite = Floor();
    notFinite.vertices[0].x = platform::PlatformMath::QuietNaN<double>();
    CHECK(!BuildIn(notFinite, FloorBounds(), agent, generation));
    CHECK(!BuildIn(Floor(), Bounds(10, 0, 0, -10, 0, 0), agent, generation));
}

TEST(Navigation_FloorProjectsToFloorHeight) {
    const NavGeometry floor = Floor(100.0);
    NavMesh navMesh = BuildDefault(floor, FloorBounds());
    REQUIRE(navMesh.IsValid());
    CHECK(navMesh.TileCount() > 0u);
    CHECK(navMesh.Version() == 1u);

    Result<NavLocation> projected = navMesh.ProjectPoint({120.0, -340.0, 180.0});
    REQUIRE(projected);
    CHECK(math::Abs(projected.Value().location.z - 100.0) <= HeightTolerance);
    CHECK(math::Abs(projected.Value().location.x - 120.0) < 1.0);
    CHECK(math::Abs(projected.Value().location.y + 340.0) < 1.0);
    CHECK(projected.Value().polyRef != InvalidNavPolyRef);

    // 범위 밖이면 NotFound다.
    Result<NavLocation> far = navMesh.ProjectPoint({0.0, 0.0, 900.0});
    CHECK(!far && far.Error() == ErrorCode::NotFound);
}

TEST(Navigation_ReversedWindingIsNotWalkable) {
    const NavGeometry floor = Floor(0.0, false);
    NavMesh navMesh = BuildDefault(floor, FloorBounds());
    REQUIRE(navMesh.IsValid());
    CHECK(navMesh.TileCount() == 0u);
    Result<NavLocation> projected = navMesh.ProjectPoint({0.0, 0.0, 50.0});
    CHECK(!projected && projected.Error() == ErrorCode::NotFound);
}

TEST(Navigation_FarOriginGivesSameResult) {
    NavGeometry far;
    REQUIRE(AddFloor(far, FarOffset - FloorHalf, FarOffset - FloorHalf, FarOffset + FloorHalf,
                     FarOffset + FloorHalf, 50.0));
    NavMesh nearMesh = BuildDefault(Floor(50.0), FloorBounds());
    NavMesh farMesh = BuildDefault(far, FloorBounds(FarOffset, FarOffset));
    REQUIRE(nearMesh.IsValid());
    REQUIRE(farMesh.IsValid());
    CHECK(nearMesh.TileCount() == farMesh.TileCount());

    const Vec3d offset(FarOffset, FarOffset, 0.0);
    NavPathResult nearPath = nearMesh.FindPath(PathQuery({-700, -600, 60}, {650, 720, 60}));
    NavPathResult farPath =
        farMesh.FindPath(PathQuery(Vec3d(-700, -600, 60) + offset, Vec3d(650, 720, 60) + offset));
    REQUIRE(Succeeded(nearPath));
    REQUIRE(Succeeded(farPath));
    REQUIRE(nearPath.path.points.Size() == farPath.path.points.Size());
    for (usize i = 0; i < nearPath.path.points.Size(); ++i) {
        const Vec3d delta =
            farPath.path.points[i].location - offset - nearPath.path.points[i].location;
        CHECK(delta.IsNearlyZero(1.0));
    }
}

TEST(Navigation_AxisSignsKeepQuadrant) {
    // +X·+Y 사분면의 L자 바닥: 가로 [0, 1500] × [0, 400], 세로 [0, 400] × [0, 1500].
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, 0.0, 0.0, 1500.0, 400.0, 0.0));
    REQUIRE(AddFloor(geometry, 0.0, 400.0, 400.0, 1500.0, 0.0));
    NavMesh navMesh = BuildDefault(geometry, Bounds(0, 0, -100, 1500, 1500, 300));
    REQUIRE(navMesh.IsValid());

    Result<NavLocation> projected = navMesh.ProjectPoint({1300.0, 200.0, 20.0});
    REQUIRE(projected);
    CHECK(projected.Value().location.x > 1000.0 && projected.Value().location.y > 0.0);
    CHECK(!navMesh.ProjectPoint({-1300.0, 200.0, 20.0}));
    CHECK(!navMesh.ProjectPoint({1300.0, -200.0, 20.0}));

    NavPathResult path = navMesh.FindPath(PathQuery({1300, 200, 0}, {200, 1300, 0}));
    REQUIRE(Succeeded(path));
    CHECK(!path.partial);
    for (const NavPathPoint& point : path.path.points) {
        CHECK(point.location.x >= 0.0 && point.location.y >= 0.0);
        // 모퉁이 밖(가로·세로 팔 모두 바깥)으로 나가지 않는다.
        CHECK(point.location.x <= 400.0 + CellTolerance ||
              point.location.y <= 400.0 + CellTolerance);
    }
}

TEST(Navigation_QueryExtentHeightMapsToZ) {
    // 겹친 두 바닥(z 0과 400). 점은 z 600 — 위 바닥과 200 차이.
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0));
    REQUIRE(AddFloor(geometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 400.0));
    NavMesh navMesh =
        BuildDefault(geometry, Bounds(-FloorHalf, -FloorHalf, -100, FloorHalf, FloorHalf, 800));
    REQUIRE(navMesh.IsValid());

    // 수평이 넓고 높이가 좁으면 찾지 못한다(높이 성분이 Recast y로 간다).
    Result<NavLocation> narrow = navMesh.ProjectPoint({0, 0, 600}, Vec3d(300.0, 300.0, 100.0));
    CHECK(!narrow && narrow.Error() == ErrorCode::NotFound);
    // 수평이 좁고 높이가 넓으면 위 바닥을 찾는다.
    Result<NavLocation> tall = navMesh.ProjectPoint({0, 0, 600}, Vec3d(50.0, 50.0, 250.0));
    REQUIRE(tall);
    CHECK(math::Abs(tall.Value().location.z - 400.0) <= HeightTolerance);
}

TEST(Navigation_MultiTileFloorPath) {
    constexpr double Half = 2500.0;
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -Half, -Half, Half, Half, 0.0));
    NavMesh navMesh = BuildDefault(geometry, Bounds(-Half, -Half, -100, Half, Half, 300));
    REQUIRE(navMesh.IsValid());
    CHECK(navMesh.TileCount() >= 16u);

    const Vec3d end(2200, 2100, 0);
    NavPathResult path = navMesh.FindPath(PathQuery({-2200, -2300, 0}, end));
    REQUIRE(Succeeded(path));
    CHECK(!path.partial && !path.outOfNodes && !path.truncated);
    const NavPathPoint& last = path.path.points[path.path.points.Size() - 1];
    CHECK((last.flags & NavPathPointEnd) != 0);
    CHECK((path.path.points[0].flags & NavPathPointStart) != 0);
    CHECK(math::Abs(last.location.x - end.x) < 1.0 && math::Abs(last.location.y - end.y) < 1.0);
    CHECK(path.path.Length() > 6000.0);
    // 비용은 A* 누적 비용(다각형 변 위 node 사이 거리 × area 비용 1)이라 꺾이는 점 길이 이상이다.
    CHECK(path.path.cost >= path.path.Length() - 1.0);
    CHECK(path.path.cost < path.path.Length() * 1.2);
    CHECK(path.path.navMeshVersion == 1u);
}

TEST(Navigation_EmptyBoundsBuildsNoTiles) {
    const NavGeometry empty;
    NavMesh navMesh = BuildDefault(empty, FloorBounds());
    REQUIRE(navMesh.IsValid());
    CHECK(navMesh.TileCount() == 0u);
    NavPathResult path = navMesh.FindPath(PathQuery({0, 0, 0}, {500, 0, 0}));
    CHECK(path.result == NavQueryResult::Error && path.startNotNavigable);

    // 빈(기본 생성) navmesh는 질의가 Error·NotReady다.
    NavMesh none;
    CHECK(!none.IsValid() && none.TileCount() == 0u && none.Version() == 0u);
    CHECK(none.FindPath(PathQuery({0, 0, 0}, {500, 0, 0})).result == NavQueryResult::Error);
    Result<NavLocation> projected = none.ProjectPoint({0, 0, 0});
    CHECK(!projected && projected.Error() == ErrorCode::NotReady);
}

TEST(Navigation_ErosionKeepsRadiusFromEdge) {
    const NavGeometry floor = Floor();
    NavMesh navMesh = BuildDefault(floor, FloorBounds());
    REQUIRE(navMesh.IsValid());
    const NavAgentSettings agent;
    // 가장자리 바로 안쪽 점은 반경만큼 안으로 투영된다(voxel 경계 오차 한 cell).
    Result<NavLocation> projected =
        navMesh.ProjectPoint({FloorHalf - 5.0, 0.0, 20.0}, Vec3d(100.0, 100.0, 100.0));
    REQUIRE(projected);
    CHECK(projected.Value().location.x <= FloorHalf - agent.radius + CellTolerance);
    CHECK(projected.Value().location.x >= FloorHalf - agent.radius - 2.0 * CellTolerance);
}

TEST(Navigation_StepHeightLimit) {
    // 바닥 위 300 × 300 단 둘: 30 cm(오른다)와 50 cm(못 오른다). maxStepHeight 35의 voxel 문턱은
    // ceil(35/10) = 4칸이라 35–40 cm는 단언하지 않는다.
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -1500, -500, 1500, 500, 0.0));
    REQUIRE(AddFloor(geometry, -1000, -150, -700, 150, 30.0));
    REQUIRE(AddFloor(geometry, 700, -150, 1000, 150, 50.0));
    NavMesh navMesh = BuildDefault(geometry, Bounds(-1500, -500, -100, 1500, 500, 300));
    REQUIRE(navMesh.IsValid());

    NavPathResult low = navMesh.FindPath(PathQuery({0, 0, 0}, {-850, 0, 30}));
    REQUIRE(Succeeded(low));
    CHECK(!low.partial);
    NavPathResult high = navMesh.FindPath(PathQuery({0, 0, 0}, {850, 0, 50}));
    REQUIRE(Succeeded(high));
    CHECK(high.partial);
}

TEST(Navigation_SlopeLimit) {
    // 수평 600 × 600 경사면 하나: 40°는 걷고 50°는 못 걷는다(maxSlope 44).
    auto ramp = [](double degrees) noexcept {
        const double rise = 600.0 * math::Tan(math::DegreesToRadians(degrees));
        NavGeometry geometry;
        (void)AddQuad(geometry, {-300, -300, 0}, {300, -300, rise}, {300, 300, rise},
                      {-300, 300, 0});
        NavMesh navMesh = BuildDefault(geometry, Bounds(-300, -300, -100, 300, 300, rise + 100));
        return navMesh.IsValid() && static_cast<bool>(navMesh.ProjectPoint(
                                        {0, 0, rise * 0.5}, Vec3d(50.0, 50.0, 100.0)));
    };
    CHECK(ramp(40.0));
    CHECK(!ramp(50.0));
}

TEST(Navigation_LowCeilingBlocks) {
    // 통로 가운데 아래를 향한 천장(z 100 — agent 높이 144보다 낮다)이 길을 막는다.
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -1500, -300, 1500, 300, 0.0));
    REQUIRE(AddFloor(geometry, -200, -400, 200, 400, 100.0, false));
    NavMesh navMesh = BuildDefault(geometry, Bounds(-1500, -400, -100, 1500, 400, 300));
    REQUIRE(navMesh.IsValid());

    NavPathResult path = navMesh.FindPath(PathQuery({-1000, 0, 0}, {1000, 0, 0}));
    REQUIRE(Succeeded(path));
    CHECK(path.partial);

    // 천장을 300으로 올리면 지나간다.
    NavGeometry open;
    REQUIRE(AddFloor(open, -1500, -300, 1500, 300, 0.0));
    REQUIRE(AddFloor(open, -200, -400, 200, 400, 300.0, false));
    NavMesh openMesh = BuildDefault(open, Bounds(-1500, -400, -100, 1500, 400, 400));
    REQUIRE(openMesh.IsValid());
    NavPathResult through = openMesh.FindPath(PathQuery({-1000, 0, 0}, {1000, 0, 0}));
    REQUIRE(Succeeded(through));
    CHECK(!through.partial);
}

TEST(Navigation_BoundsClipGeometry) {
    // 바닥은 경계보다 넓다. navmesh는 경계 안에만 생긴다(UE ApplyVoxelFilter).
    constexpr double BoundsHalf = 500.0;
    const NavGeometry floor = Floor();
    NavMesh navMesh = BuildDefault(
        floor, Bounds(-BoundsHalf, -BoundsHalf, -200.0, BoundsHalf, BoundsHalf, 600.0));
    REQUIRE(navMesh.IsValid());
    CHECK(static_cast<bool>(navMesh.ProjectPoint({0.0, 0.0, 0.0})));
    CHECK(static_cast<bool>(navMesh.ProjectPoint({BoundsHalf - 60.0, 0.0, 0.0})));
    Result<NavLocation> outside = navMesh.ProjectPoint({BoundsHalf + 300.0, 0.0, 0.0});
    CHECK(!outside && outside.Error() == ErrorCode::NotFound);
    Result<NavLocation> corner = navMesh.ProjectPoint({-800.0, -800.0, 0.0});
    CHECK(!corner && corner.Error() == ErrorCode::NotFound);
}

TEST(Navigation_RecastLimitsRejected) {
    const NavGeometry floor = Floor();
    const NavAgentSettings agent;
    const NavMeshGenerationSettings generation;

    // tile heightfield 한 변이 16381 voxel을 넘는다.
    NavMeshGenerationSettings wideTile;
    wideTile.cellSize = MinNavCellSize;
    wideTile.tileSize = 20000.0f;
    REQUIRE(static_cast<bool>(NavMeshGenerationSettings::Validate(wideTile)));
    Result<NavMesh> wide = BuildIn(floor, FloorBounds(), agent, wideTile);
    CHECK(!wide && wide.Error() == ErrorCode::InvalidArgument);

    // 아주 큰 tile도 int 변환 전에 거부한다.
    NavMeshGenerationSettings hugeTile;
    hugeTile.tileSize = 1.0e30f;
    Result<NavMesh> huge = BuildIn(floor, FloorBounds(), agent, hugeTile);
    CHECK(!huge && huge.Error() == ErrorCode::InvalidArgument);

    // agent 높이가 span 높이 한도(8191 cell)를 넘는다.
    NavAgentSettings tall;
    tall.height = 90000.0f;
    REQUIRE(static_cast<bool>(NavAgentSettings::Validate(tall)));
    Result<NavMesh> tallBuilt = BuildIn(floor, FloorBounds(), tall, generation);
    CHECK(!tallBuilt && tallBuilt.Error() == ErrorCode::InvalidArgument);

    // 경계 높이 범위가 span 높이 한도를 넘는다(위쪽 형상이 잘리는 대신 거부).
    Result<NavMesh> high =
        BuildIn(floor, Bounds(-FloorHalf, -FloorHalf, -200.0, FloorHalf, FloorHalf, 90000.0), agent,
                generation);
    CHECK(!high && high.Error() == ErrorCode::InvalidArgument);
}

TEST(Navigation_PartitioningVariantsBuild) {
    NavGeometry geometry = Floor();
    REQUIRE(nav_test_geometry::AddBox(geometry, 0.0, 0.0, 150.0, 0.0, 300.0));
    const NavRegionPartitioning variants[] = {NavRegionPartitioning::Monotone,
                                              NavRegionPartitioning::Layers};
    for (NavRegionPartitioning partitioning : variants) {
        NavMeshGenerationSettings generation;
        generation.partitioning = partitioning;
        NavMesh navMesh = BuildDefault(geometry, FloorBounds(), generation);
        REQUIRE(navMesh.IsValid());
        CHECK(navMesh.TileCount() > 0u);
        NavPathResult path = navMesh.FindPath(PathQuery({-800, 0, 0}, {800, 0, 0}));
        REQUIRE(Succeeded(path));
        CHECK(!path.partial);
        CHECK(path.path.points.Size() > 2u);
    }
}

TEST(Navigation_DisjointBoundsSkipGap) {
    // 긴 바닥에 떨어진 경계 둘이다. 사이 tile은 짓지 않는다(UE InclusionBounds).
    constexpr double LongHalf = 3000.0; // cm
    constexpr double GapHalf = 1000.0;  // cm
    NavGeometry floor;
    REQUIRE(AddFloor(floor, -LongHalf, -FloorHalf, LongHalf, FloorHalf, 0.0));
    const Box<double> pair[] = {Bounds(-LongHalf, -FloorHalf, -200.0, -GapHalf, FloorHalf, 600.0),
                                Bounds(GapHalf, -FloorHalf, -200.0, LongHalf, FloorHalf, 600.0)};
    Result<NavMesh> built = NavMeshBuilder::Build(floor, pair, NavAgentSettings{},
                                                  NavMeshGenerationSettings{}, NavAreaTable());
    REQUIRE(built);
    NavMesh& navMesh = built.Value();
    CHECK(static_cast<bool>(navMesh.ProjectPoint({-2000.0, 0.0, 0.0})));
    CHECK(static_cast<bool>(navMesh.ProjectPoint({2000.0, 0.0, 0.0})));
    Result<NavLocation> gap = navMesh.ProjectPoint({0.0, 0.0, 0.0});
    CHECK(!gap && gap.Error() == ErrorCode::NotFound);

    // 합 상자 하나로 지으면 사이도 걷는다(사이 tile이 실제로 빠졌는지 대조).
    const Box<double> whole = Bounds(-LongHalf, -FloorHalf, -200.0, LongHalf, FloorHalf, 600.0);
    NavMesh united = BuildDefault(floor, whole);
    REQUIRE(united.IsValid());
    CHECK(static_cast<bool>(united.ProjectPoint({0.0, 0.0, 0.0})));
    CHECK(navMesh.TileCount() < united.TileCount());

    // 같은 경계를 두 번 주면 tile은 한 번만 짓는다.
    const Box<double> twice[] = {whole, whole};
    Result<NavMesh> doubled = NavMeshBuilder::Build(floor, twice, NavAgentSettings{},
                                                    NavMeshGenerationSettings{}, NavAreaTable());
    REQUIRE(doubled);
    CHECK(doubled.Value().TileCount() == united.TileCount());

    // 맞닿은 경계 둘은 이음매에서 길이 끊기지 않는다(넓힌 경계 하나라도 품으면 span을 둔다 —
    // 이음매를 tile 안 X = 300에 두어 tile 경계와 겹치지 않게 한다).
    constexpr double Seam = 300.0; // cm
    const Box<double> halves[] = {Bounds(-LongHalf, -FloorHalf, -200.0, Seam, FloorHalf, 600.0),
                                  Bounds(Seam, -FloorHalf, -200.0, LongHalf, FloorHalf, 600.0)};
    Result<NavMesh> joined = NavMeshBuilder::Build(floor, halves, NavAgentSettings{},
                                                   NavMeshGenerationSettings{}, NavAreaTable());
    REQUIRE(joined);
    CHECK(Succeeded(joined.Value().FindPath(PathQuery({-2000.0, 0.0, 0.0}, {2000.0, 0.0, 0.0}))));

    // 원점(합 상자 중심)에서 2^22 cm 넘게 떨어진 경계는 float 정밀도 때문에 거부한다.
    const Box<double> apart[] = {Bounds(-5.0e6, -100.0, -100.0, -4.9e6, 100.0, 100.0),
                                 Bounds(4.9e6, -100.0, -100.0, 5.0e6, 100.0, 100.0)};
    Result<NavMesh> far = NavMeshBuilder::Build(floor, apart, NavAgentSettings{},
                                                NavMeshGenerationSettings{}, NavAreaTable());
    CHECK(!far && far.Error() == ErrorCode::InvalidArgument);

    // 경계 없음은 거부한다.
    Result<NavMesh> none =
        NavMeshBuilder::Build(floor, Span<const Box<double>>(), NavAgentSettings{},
                              NavMeshGenerationSettings{}, NavAreaTable());
    CHECK(!none && none.Error() == ErrorCode::InvalidArgument);
}

TEST(Navigation_SchedulerMatchesSerial) {
    // 장애물이 있는 여러 tile 바닥을 worker와 함께(병렬일 수 있는 경로 — helper가 batch를
    // 가져가는지는 단언하지 않는다) 지어도 tile 데이터 byte가 직렬과 같다.
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -2500.0, -2500.0, 2500.0, 2500.0, 0.0));
    REQUIRE(nav_test_geometry::AddBox(geometry, 0.0, 0.0, 300.0, 0.0, 200.0));
    REQUIRE(nav_test_geometry::AddBox(geometry, 1100.0, -600.0, 400.0, 0.0, 120.0));
    // tile에 걸친 area modifier(상자·돌린 상자 Convex·원기둥)도 같다.
    REQUIRE(geometry.AddBoxModifier(
        Box<double>(Vec3d(-1500.0, 500.0, -50.0), Vec3d(-500.0, 900.0, 50.0)), Transform(),
        NavAreaObstacle));
    REQUIRE(geometry.AddBoxModifier(
        Box<double>(Vec3d(-300.0, -300.0, -50.0), Vec3d(300.0, 300.0, 50.0)),
        Transform(Rotator<double>(0.0, 30.0, 0.0).ToQuaternion(), Vec3d(-1200.0, -1200.0, 0.0),
                  Vec3d::One()),
        NavAreaNull));
    REQUIRE(geometry.AddCylinderModifier(
        250.0, 100.0, Transform(Quatd(), Vec3d(1200.0, 1200.0, -50.0), Vec3d::One()),
        NavAreaObstacle));
    const Box<double> bounds[] = {Bounds(-2500.0, -2500.0, -200.0, 2500.0, 2500.0, 600.0)};
    const NavAgentSettings agent;
    const NavMeshGenerationSettings generation;
    Result<NavMesh> serial =
        NavMeshBuilder::Build(geometry, bounds, agent, generation, NavAreaTable());
    REQUIRE(serial);

    SystemAllocator allocator;
    WorkerScheduler scheduler(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = 3;
    REQUIRE(scheduler.Start(config));
    Result<NavMesh> parallel =
        NavMeshBuilder::Build(geometry, bounds, agent, generation, NavAreaTable(), &scheduler);
    REQUIRE(parallel);
    REQUIRE(serial.Value().TileCount() > 1u);
    REQUIRE(parallel.Value().TileCount() == serial.Value().TileCount());

    Array<uint8> left(allocator);
    Array<uint8> right(allocator);
    REQUIRE(navigation::AppendTileBytes(serial.Value(), left));
    REQUIRE(navigation::AppendTileBytes(parallel.Value(), right));
    REQUIRE(!left.IsEmpty());
    REQUIRE(left.Size() == right.Size());
    usize differing = 0;
    for (usize i = 0; i < left.Size(); ++i) {
        differing += left[i] != right[i] ? 1u : 0u;
    }

    CHECK(differing == 0u);
}

} // namespace rocks::test::nav_mesh_build_tests_file
