// area 표·modifier 빌드 시험(Docs/Design/Navigation 4.9절 NV3a — World 없이 형상과 modifier를 직접
// 만든다).
#include "NavTestGeometry.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaTable.h>
#include <Platform/PlatformMath.h>
#include <stdio.h>
#include <string.h>

namespace rocks::test::nav_area_modifier_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildIn;
using nav_test_geometry::PathQuery;
using nav_test_geometry::Succeeded;

namespace {

constexpr double FloorHalf = 1000.0; // cm
// 투영 범위다(점을 품는 poly만 — 수평 1 cm).
constexpr double ProbeExtent = 1.0;  // cm
constexpr double ProbeHeight = 50.0; // cm
constexpr int MissingPoly = -1;
constexpr int MissingArea = -2;

NavGeometry Floor() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0);
    return geometry;
}

Box<double> FloorBounds() noexcept {
    return Bounds(-FloorHalf, -FloorHalf, -200.0, FloorHalf, FloorHalf, 600.0);
}

// 바닥 높이 z −50–50의 로컬 상자다.
Box<double> Slab(double x0, double y0, double x1, double y1) noexcept {
    return Box<double>(Vec3d(x0, y0, -50.0), Vec3d(x1, y1, 50.0));
}

Transform Yaw(double degrees) noexcept {
    return Transform(Rotator<double>(0.0, degrees, 0.0).ToQuaternion(), Vec3d::Zero(),
                     Vec3d::One());
}

// (x, y, z)를 품는 poly의 area 번호다(poly가 없으면 MissingPoly).
int AreaAt(NavMesh& navMesh, double x, double y, double z = 0.0) noexcept {
    Result<NavLocation> found =
        navMesh.ProjectPoint(Vec3d(x, y, z), Vec3d(ProbeExtent, ProbeExtent, ProbeHeight));
    if (!found) {
        return MissingPoly;
    }

    Result<uint8> area = navMesh.PolyArea(found.Value().polyRef);
    return area ? static_cast<int>(area.Value()) : MissingArea;
}

NavMesh BuildWith(const NavGeometry& geometry, const NavAreaTable& areas = NavAreaTable(),
                  const NavAgentSettings& agent = {}) noexcept {
    Result<NavMesh> built =
        BuildIn(geometry, FloorBounds(), agent, NavMeshGenerationSettings{}, areas);
    if (!built) {
        return NavMesh();
    }

    return Move(built.Value());
}

bool BuildRejected(const NavGeometry& geometry,
                   const NavAreaTable& areas = NavAreaTable()) noexcept {
    Result<NavMesh> built =
        BuildIn(geometry, FloorBounds(), NavAgentSettings{}, NavMeshGenerationSettings{}, areas);
    return !built && built.Error() == ErrorCode::InvalidArgument;
}

// 시험 name pool과 project area 표다(Expensive 번호 2 비용 10, Cheap 번호 3 비용 2).
struct AreaNames {
    AreaNames() noexcept : pool(allocator) {
        ready = pool.Initialize().IsOk();
    }

    ~AreaNames() {
        CHECK(pool.Shutdown());
    }

    Name Intern(const char* text) noexcept {
        auto interned = pool.TryIntern(StringView(text, strlen(text)));
        ready = ready && interned.IsOk();
        return interned ? interned.Value() : Name();
    }

    NavAreaDefinition Area(const char* name, float cost, float entering = 0.0f) noexcept {
        NavAreaDefinition area;
        area.name = Intern(name);
        area.defaultCost = cost;
        area.fixedAreaEnteringCost = entering;
        return area;
    }

    SystemAllocator allocator;
    NamePool pool;
    bool ready = false;
};

constexpr uint8 Expensive = NavFirstProjectArea;
constexpr uint8 Cheap = NavFirstProjectArea + 1;

NavAreaTable CostTable(AreaNames& names) noexcept {
    const NavAreaDefinition project[] = {names.Area("Expensive", 10.0f), names.Area("Cheap", 2.0f)};
    Result<NavAreaTable> table = NavAreaTable::Create(&names.pool, project);
    return table ? table.Value() : NavAreaTable();
}

} // namespace

TEST(NavArea_BuiltInTable) {
    const NavAreaTable table;
    CHECK(table.IsDefined(NavAreaNull));
    CHECK(table.IsDefined(NavAreaObstacle));
    CHECK(table.IsDefined(NavAreaLowHeight));
    CHECK(table.IsDefined(NavAreaDefault));
    CHECK(!table.IsDefined(NavFirstProjectArea));
    CHECK(!table.IsDefined(NavMaxAreas));
    CHECK(table.TravelCost(NavAreaNull) == NumericLimits<float>::Max());
    CHECK(table.Flags(NavAreaNull) == 0);
    CHECK(table.TravelCost(NavAreaObstacle) == NavObstacleAreaCost);
    CHECK(table.Flags(NavAreaObstacle) == 1);
    CHECK(table.TravelCost(NavAreaLowHeight) == NavLowHeightAreaCost);
    CHECK(table.Flags(NavAreaLowHeight) == 0);
    CHECK(table.TravelCost(NavAreaDefault) == 1.0f);
    CHECK(table.Flags(NavAreaDefault) == 1);
    CHECK(table.Definition(NavAreaDefault).drawColor == Color(140, 255, 0, 164));
    CHECK(table.Definition(NavAreaNull).drawColor == Color(38, 38, 38, 64));
    // 없는 번호는 Null과 같다.
    CHECK(table.TravelCost(NavFirstProjectArea) == NumericLimits<float>::Max());
    CHECK(table.Flags(NavFirstProjectArea) == 0);
    // pool 없이 만든 표의 기본 area는 이름으로 찾을 수 없다.
    CHECK(table.Find(Name()) == -1);
}

TEST(NavArea_ProjectTable) {
    AreaNames names;
    const NavAreaDefinition project[] = {names.Area("Road", 0.5f, 3.0f), names.Area("Mud", 4.0f)};
    REQUIRE(names.ready);
    Result<NavAreaTable> created = NavAreaTable::Create(&names.pool, project);
    REQUIRE(created);
    const NavAreaTable& table = created.Value();
    CHECK(table.Find(names.Intern("Road")) == NavFirstProjectArea);
    CHECK(table.Find(names.Intern("Mud")) == NavFirstProjectArea + 1);
    CHECK(table.Find(names.Intern("Default")) == NavAreaDefault);
    CHECK(table.Find(names.Intern("Null")) == NavAreaNull);
    CHECK(table.Find(names.Intern("Obstacle")) == NavAreaObstacle);
    CHECK(table.Find(names.Intern("LowHeight")) == NavAreaLowHeight);
    CHECK(table.Find(names.Intern("Grass")) == -1);
    CHECK(table.TravelCost(NavFirstProjectArea) == 0.5f);
    CHECK(table.EnteringCost(NavFirstProjectArea) == 3.0f);
    CHECK(table.Flags(NavFirstProjectArea) == 1);
}

TEST(NavArea_ProjectTableRejected) {
    AreaNames names;
    Array<NavAreaDefinition> many(names.allocator);
    char text[16];
    for (usize i = 0; i <= NavMaxProjectAreas; ++i) {
        (void)snprintf(text, sizeof(text), "Area%u", static_cast<unsigned>(i));
        NavAreaDefinition area;
        area.name = names.Intern(text);
        REQUIRE(many.TryPushBack(area));
    }

    REQUIRE(names.ready);
    // 60개까지는 된다(번호 2–61).
    Result<NavAreaTable> full = NavAreaTable::Create(
        &names.pool, Span<const NavAreaDefinition>(many.Data(), NavMaxProjectAreas));
    REQUIRE(full);
    CHECK(full.Value().IsDefined(NavFirstProjectArea + NavMaxProjectAreas - 1));
    CHECK(!NavAreaTable::Create(&names.pool, many.View()));

    const NavAreaDefinition duplicate[] = {names.Area("Road", 1.0f), names.Area("Road", 2.0f)};
    CHECK(!NavAreaTable::Create(&names.pool, duplicate));
    const NavAreaDefinition builtIn[] = {names.Area("Obstacle", 1.0f)};
    CHECK(!NavAreaTable::Create(&names.pool, builtIn));
    const NavAreaDefinition unnamed[] = {NavAreaDefinition{}};
    CHECK(!NavAreaTable::ValidateProject(unnamed));
    const NavAreaDefinition negative[] = {names.Area("Road", -1.0f)};
    CHECK(!NavAreaTable::ValidateProject(negative));
    const NavAreaDefinition negativeEntering[] = {names.Area("Road", 1.0f, -1.0f)};
    CHECK(!NavAreaTable::ValidateProject(negativeEntering));
    const NavAreaDefinition infinite[] = {
        names.Area("Road", platform::PlatformMath::Infinity<float>())};
    CHECK(!NavAreaTable::ValidateProject(infinite));
    // 기본 이름 겹침은 pool로 보므로 pool 없는 project 표는 거부한다.
    const NavAreaDefinition road[] = {names.Area("Road", 1.0f)};
    Result<NavAreaTable> noPool = NavAreaTable::Create(nullptr, road);
    CHECK(!noPool && noPool.Error() == ErrorCode::InvalidArgument);
}

TEST(NavArea_NullModifierMakesHole) {
    NavGeometry geometry = Floor();
    REQUIRE(geometry.AddBoxModifier(Slab(-200.0, -200.0, 200.0, 200.0), Transform(), NavAreaNull));
    NavMesh navMesh = BuildWith(geometry);
    REQUIRE(navMesh.IsValid());
    // 구멍 가운데를 품는 poly는 없다(경계 상자가 겹치는 둘레 poly가 있으면 그 가장 가까운 점 —
    // 구멍 가장자리 — 으로 투영된다, Detour findNearestPoly).
    Result<NavLocation> center =
        navMesh.ProjectPoint(Vec3d(0.0, 0.0, 0.0), Vec3d(50.0, 50.0, ProbeHeight));
    REQUIRE(center);
    const Vec3d& location = center.Value().location;
    CHECK(math::Max(math::Abs(location.x), math::Abs(location.y)) > 200.0);
    // 구멍을 가로지르는 raycast는 막힌다.
    const NavRaycastResult ray = navMesh.Raycast(Vec3d(-600.0, 0.0, 0.0), Vec3d(600.0, 0.0, 0.0));
    CHECK(ray.result == NavQueryResult::Success);
    CHECK(ray.hit);
    NavPathResult path = navMesh.FindPath(PathQuery({-600.0, 0.0, 0.0}, {600.0, 0.0, 0.0}));
    REQUIRE(Succeeded(path));
    double widest = 0.0;
    for (const NavPathPoint& point : path.path.points) {
        widest = math::Max(widest, math::Abs(point.location.y));
    }

    // 구멍(반 크기 200 + agent 반경)을 돌아간다.
    CHECK(widest > 200.0);
}

TEST(NavArea_ObstacleModifierAreaAndFlags) {
    NavGeometry geometry = Floor();
    REQUIRE(
        geometry.AddBoxModifier(Slab(300.0, -150.0, 600.0, 150.0), Transform(), NavAreaObstacle));
    // agent 반경 100 — 넓힌 칠하기가 경계 밖 r 안을 덮는다.
    NavAgentSettings agent;
    agent.radius = 100.0f;
    NavMesh navMesh = BuildWith(geometry, NavAreaTable(), agent);
    REQUIRE(navMesh.IsValid());
    CHECK(AreaAt(navMesh, 450.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 650.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 450.0, 200.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 780.0, 0.0) == NavAreaDefault);
    CHECK(AreaAt(navMesh, 450.0, 330.0) == NavAreaDefault);
    CHECK(AreaAt(navMesh, -500.0, 0.0) == NavAreaDefault);

    Result<NavLocation> obstacle =
        navMesh.ProjectPoint(Vec3d(450.0, 0.0, 0.0), Vec3d(ProbeExtent, ProbeExtent, ProbeHeight));
    REQUIRE(obstacle);
    Result<uint16> flags = navMesh.PolyFlags(obstacle.Value().polyRef);
    REQUIRE(flags);
    CHECK(flags.Value() == 1);
    CHECK(navMesh.Areas().TravelCost(NavAreaObstacle) == NavObstacleAreaCost);
}

TEST(NavArea_ExpensiveAreaPaintsLast) {
    AreaNames names;
    const NavAreaTable table = CostTable(names);
    REQUIRE(names.ready);
    REQUIRE(table.IsDefined(Cheap));
    NavGeometry geometry = Floor();
    // 비싼 area를 먼저 넣어도 싼 area 뒤에 칠해 이긴다.
    REQUIRE(geometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(), Expensive));
    REQUIRE(geometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(), Cheap));
    NavMesh navMesh = BuildWith(geometry, table);
    REQUIRE(navMesh.IsValid());
    CHECK(AreaAt(navMesh, 0.0, 0.0) == Expensive);
}

TEST(NavArea_ReplaceRunsAfterPainting) {
    AreaNames names;
    const NavAreaTable table = CostTable(names);
    REQUIRE(names.ready);
    NavGeometry geometry = Floor();
    // 바꾸기(Expensive → Cheap)를 먼저 넣고 바꾸기 area가 더 싸도 칠하기 뒤에 바꾼다.
    REQUIRE(
        geometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(), Cheap, Expensive));
    REQUIRE(geometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(), Expensive));
    NavMesh navMesh = BuildWith(geometry, table);
    REQUIRE(navMesh.IsValid());
    CHECK(AreaAt(navMesh, 0.0, 0.0) == Cheap);
}

TEST(NavArea_ReplaceOnlyChangesMatchingSpans) {
    AreaNames names;
    const NavAreaTable table = CostTable(names);
    REQUIRE(names.ready);
    NavGeometry geometry = Floor();
    REQUIRE(
        geometry.AddBoxModifier(Slab(-600.0, -200.0, -100.0, 200.0), Transform(), NavAreaObstacle));
    REQUIRE(geometry.AddBoxModifier(Slab(-600.0, -200.0, 600.0, 200.0), Transform(), Cheap,
                                    NavAreaObstacle));
    NavMesh navMesh = BuildWith(geometry, table);
    REQUIRE(navMesh.IsValid());
    CHECK(AreaAt(navMesh, -350.0, 0.0) == Cheap);
    CHECK(AreaAt(navMesh, 350.0, 0.0) == NavAreaDefault);
}

TEST(NavArea_LowHeightReplaceIsSkipped) {
    NavGeometry geometry = Floor();
    REQUIRE(geometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(),
                                    NavAreaObstacle, NavAreaLowHeight));
    NavMesh navMesh = BuildWith(geometry);
    REQUIRE(navMesh.IsValid());
    CHECK(AreaAt(navMesh, 0.0, 0.0) == NavAreaDefault);
}

TEST(NavArea_RotatedBoxPaintsConvex) {
    NavGeometry geometry = Floor();
    REQUIRE(
        geometry.AddBoxModifier(Slab(-200.0, -200.0, 200.0, 200.0), Yaw(45.0), NavAreaObstacle));
    REQUIRE(geometry.modifiers.Size() == 1u);
    CHECK(geometry.modifiers[0].shape == NavAreaShape::Convex);
    CHECK(geometry.modifiers[0].pointCount == 4u);
    NavMesh navMesh = BuildWith(geometry);
    REQUIRE(navMesh.IsValid());
    // 꼭짓점 쪽(축 위 반 대각선 283 cm 안)은 칠하고, 축 정렬 AABB 모서리 쪽은 칠하지 않는다.
    CHECK(AreaAt(navMesh, 200.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 0.0, -200.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 250.0, 250.0) == NavAreaDefault);

    // 90° 배수에서 1° 안이면 축 정렬 상자다.
    NavGeometry aligned;
    REQUIRE(aligned.AddBoxModifier(Slab(-200.0, -100.0, 200.0, 100.0), Yaw(90.5), NavAreaObstacle));
    REQUIRE(aligned.modifiers.Size() == 1u);
    CHECK(aligned.modifiers[0].shape == NavAreaShape::Box);
    CHECK(math::Abs(aligned.modifiers[0].bounds.max.x - 100.0) < 2.0);
    CHECK(math::Abs(aligned.modifiers[0].bounds.max.y - 200.0) < 2.0);
}

TEST(NavArea_CylinderShapes) {
    // 수직 원기둥: 반경 × max(|sx|, |sy|), 높이 × |sz|, 밑면은 원점.
    NavGeometry geometry;
    const Transform scaled(Quatd(), Vec3d(100.0, 50.0, 10.0), Vec3d(2.0, -3.0, 0.5));
    REQUIRE(geometry.AddCylinderModifier(40.0, 200.0, scaled, NavAreaObstacle));
    const NavAreaModifier& upright = geometry.modifiers[0];
    CHECK(upright.shape == NavAreaShape::Cylinder);
    CHECK(upright.radius == 120.0);
    CHECK(upright.bounds.min.z == 10.0);
    CHECK(upright.bounds.max.z == 110.0);
    CHECK(upright.bounds.min.x == -20.0);
    CHECK(upright.bounds.max.y == 170.0);

    // 거울 scale.z(음수)도 원기둥이 아래로 뻗는다.
    const Transform mirrored(Quatd(), Vec3d(0.0, 0.0, 300.0), Vec3d(1.0, 1.0, -1.0));
    NavGeometry mirror;
    REQUIRE(mirror.AddCylinderModifier(50.0, 100.0, mirrored, NavAreaObstacle));
    CHECK(mirror.modifiers[0].bounds.min.z == 200.0);
    CHECK(mirror.modifiers[0].bounds.max.z == 300.0);

    // Z축이 아래를 향하면 밑면은 원점에서 높이만큼 아래다.
    const Transform down(Rotator<double>(0.0, 0.0, 180.0).ToQuaternion(), Vec3d(0.0, 0.0, 300.0),
                         Vec3d::One());
    REQUIRE(geometry.AddCylinderModifier(50.0, 100.0, down, NavAreaObstacle));
    const NavAreaModifier& flipped = geometry.modifiers[1];
    CHECK(flipped.shape == NavAreaShape::Cylinder);
    CHECK(math::Abs(flipped.bounds.min.z - 200.0) < 1.0e-9);
    CHECK(math::Abs(flipped.bounds.max.z - 300.0) < 1.0e-9);

    // 수직이 아니면 같은 크기 상자다(roll 90° — 축 정렬 상자).
    const Transform side(Rotator<double>(0.0, 0.0, 90.0).ToQuaternion(), Vec3d::Zero(),
                         Vec3d::One());
    REQUIRE(geometry.AddCylinderModifier(50.0, 400.0, side, NavAreaObstacle));
    const NavAreaModifier& lying = geometry.modifiers[2];
    CHECK(lying.shape == NavAreaShape::Box);
    CHECK(math::Abs(lying.bounds.max.z - 50.0) < 1.0e-6);
    CHECK(math::Abs((lying.bounds.max.y - lying.bounds.min.y) - 400.0) < 1.0e-6);

    CHECK(!geometry.AddCylinderModifier(-1.0, 100.0, Transform(), NavAreaObstacle));
    CHECK(!geometry.AddCylinderModifier(10.0, platform::PlatformMath::Infinity<double>(),
                                        Transform(), NavAreaObstacle));
}

TEST(NavArea_CylinderPaintsCircle) {
    NavGeometry geometry = Floor();
    REQUIRE(geometry.AddCylinderModifier(
        150.0, 100.0, Transform(Quatd(), Vec3d(0.0, 0.0, -50.0), Vec3d::One()), NavAreaObstacle));
    NavMesh navMesh = BuildWith(geometry);
    REQUIRE(navMesh.IsValid());
    // 반경 150 + agent 34 원 안은 칠하고 같은 크기 상자의 모서리 쪽은 아니다.
    CHECK(AreaAt(navMesh, 0.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 120.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 0.0, -120.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 175.0, 175.0) == NavAreaDefault);
    CHECK(AreaAt(navMesh, 300.0, 0.0) == NavAreaDefault);
}

TEST(NavArea_ModifierAcrossTilesAndBounds) {
    NavGeometry geometry = Floor();
    // 원점 X = 0이 tile 이음매다(원점이 경계 중심의 tile 격자 점).
    REQUIRE(
        geometry.AddBoxModifier(Slab(-300.0, -200.0, 300.0, 200.0), Transform(), NavAreaObstacle));
    // 빌드 경계 밖으로 나간 modifier.
    REQUIRE(
        geometry.AddBoxModifier(Slab(700.0, -200.0, 1500.0, 200.0), Transform(), NavAreaObstacle));
    NavMesh navMesh = BuildWith(geometry);
    REQUIRE(navMesh.IsValid());
    REQUIRE(navMesh.TileCount() > 1u);
    CHECK(AreaAt(navMesh, -150.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 150.0, 0.0) == NavAreaObstacle);
    CHECK(Succeeded(navMesh.FindPath(PathQuery({-150.0, 0.0, 0.0}, {150.0, 0.0, 0.0}))));
    CHECK(AreaAt(navMesh, 850.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 500.0, 0.0) == NavAreaDefault);
}

TEST(NavArea_ConvexShapes) {
    NavGeometry geometry;
    // 4 cm보다 얇게 돌린 판자는 양 끝 점이 합쳐져 hull이 없다.
    const Vec3d plank[] = {{0.0, 0.0, 0.0}, {400.0, 0.0, 0.0}, {400.0, 3.0, 0.0}, {0.0, 3.0, 0.0}};
    Result<void> thin = geometry.AddConvexModifier(plank, Yaw(30.0), NavAreaObstacle);
    CHECK(!thin && thin.Error() == ErrorCode::InvalidArgument);
    CHECK(geometry.modifiers.IsEmpty());

    // 안쪽 점·일직선 점은 hull에서 빠진다.
    const Vec3d points[] = {{0.0, 0.0, 10.0},    {200.0, 0.0, 20.0}, {400.0, 0.0, 30.0},
                            {400.0, 400.0, 0.0}, {0.0, 400.0, 5.0},  {200.0, 200.0, 0.0}};
    REQUIRE(geometry.AddConvexModifier(points, Transform(), NavAreaObstacle));
    REQUIRE(geometry.modifiers.Size() == 1u);
    CHECK(geometry.modifiers[0].pointCount == 4u);
    CHECK(geometry.modifiers[0].bounds.min.z == 0.0);
    CHECK(geometry.modifiers[0].bounds.max.z == 30.0);
    CHECK(geometry.modifierPoints.Size() == 4u);

    const Vec3d bad[] = {
        {0.0, 0.0, 0.0}, {platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0}, {0.0, 100.0, 0.0}};
    CHECK(!geometry.AddConvexModifier(bad, Transform(), NavAreaObstacle));
    CHECK(!geometry.AddBoxModifier(Slab(0.0, 0.0, 10.0, 10.0), Transform(), 70));
    CHECK(!geometry.AddBoxModifier(Box<double>(Vec3d(10.0, 0.0, 0.0), Vec3d(0.0, 10.0, 10.0)),
                                   Transform(), NavAreaObstacle));
}

TEST(NavArea_AcuteHullMiterIsClamped) {
    NavGeometry geometry = Floor();
    // 꼭짓점 (0, 0)의 각이 약 7.6°인 삼각형이다. 넓힌 꼭짓점이 2r보다 멀면 r·√2로 묶는다(UE).
    const Vec3d wedge[] = {{0.0, 0.0, -50.0}, {600.0, 40.0, 50.0}, {600.0, -40.0, 50.0}};
    REQUIRE(geometry.AddConvexModifier(wedge, Transform(), NavAreaObstacle));
    NavMesh navMesh = BuildWith(geometry);
    REQUIRE(navMesh.IsValid());
    CHECK(AreaAt(navMesh, 400.0, 0.0) == NavAreaObstacle);
    // 묶지 않으면 넓힌 끝이 꼭짓점에서 약 515 cm 앞까지 간다.
    CHECK(AreaAt(navMesh, -200.0, 0.0) == NavAreaDefault);
}

TEST(NavArea_InvalidModifiersRejected) {
    {
        // area 표에 없는 번호.
        NavGeometry geometry = Floor();
        REQUIRE(geometry.AddBoxModifier(Slab(0.0, 0.0, 100.0, 100.0), Transform(),
                                        NavFirstProjectArea));
        CHECK(BuildRejected(geometry));
    }
    {
        // Null 바꾸기.
        NavGeometry geometry = Floor();
        REQUIRE(geometry.AddBoxModifier(Slab(0.0, 0.0, 100.0, 100.0), Transform(), NavAreaObstacle,
                                        NavAreaNull));
        CHECK(BuildRejected(geometry));
    }
    {
        // 표에 없는 바꾸기 번호.
        NavGeometry geometry = Floor();
        REQUIRE(geometry.AddBoxModifier(Slab(0.0, 0.0, 100.0, 100.0), Transform(), NavAreaObstacle,
                                        30));
        CHECK(BuildRejected(geometry));
    }
    {
        // 직접 넣은 비유한 경계·음수 반경·점 3개 미만 Convex.
        NavGeometry geometry = Floor();
        NavAreaModifier modifier;
        modifier.area = NavAreaObstacle;
        modifier.bounds = Box<double>(
            Vec3d(0.0, 0.0, 0.0), Vec3d(platform::PlatformMath::Infinity<double>(), 10.0, 10.0));
        REQUIRE(geometry.modifiers.TryPushBack(modifier));
        CHECK(BuildRejected(geometry));
        geometry.modifiers[0].bounds = Slab(0.0, 0.0, 10.0, 10.0);
        geometry.modifiers[0].shape = NavAreaShape::Cylinder;
        geometry.modifiers[0].radius = -1.0;
        CHECK(BuildRejected(geometry));
        geometry.modifiers[0].radius = 0.0;
        geometry.modifiers[0].shape = NavAreaShape::Convex;
        REQUIRE(geometry.modifierPoints.TryPushBack(Vec2d(0.0, 0.0)));
        REQUIRE(geometry.modifierPoints.TryPushBack(Vec2d(10.0, 0.0)));
        geometry.modifiers[0].pointCount = 2;
        CHECK(BuildRejected(geometry));
        // 범위 밖 점 번호.
        geometry.modifiers[0].pointCount = 3;
        CHECK(BuildRejected(geometry));
    }
    {
        // 일직선 점 셋을 직접 넣은 Convex는 Warning 뒤 그 modifier만 뺀다.
        NavGeometry geometry = Floor();
        REQUIRE(geometry.modifierPoints.TryPushBack(Vec2d(-100.0, 0.0)));
        REQUIRE(geometry.modifierPoints.TryPushBack(Vec2d(0.0, 0.0)));
        REQUIRE(geometry.modifierPoints.TryPushBack(Vec2d(100.0, 0.0)));
        NavAreaModifier modifier;
        modifier.shape = NavAreaShape::Convex;
        modifier.bounds = Slab(-100.0, 0.0, 100.0, 0.0);
        modifier.pointCount = 3;
        modifier.area = NavAreaObstacle;
        REQUIRE(geometry.modifiers.TryPushBack(modifier));
        NavMesh navMesh = BuildWith(geometry);
        REQUIRE(navMesh.IsValid());
        CHECK(AreaAt(navMesh, 0.0, 0.0) == NavAreaDefault);
    }
}

TEST(NavArea_AsymmetricModifierKeepsAxes) {
    // X·Y 모두 원점에 대칭이 아닌 상자다(Recast x·z 부호 바뀜을 잡는다).
    NavGeometry geometry = Floor();
    REQUIRE(
        geometry.AddBoxModifier(Slab(200.0, 300.0, 500.0, 600.0), Transform(), NavAreaObstacle));
    NavMesh navMesh = BuildWith(geometry);
    REQUIRE(navMesh.IsValid());
    CHECK(AreaAt(navMesh, 350.0, 450.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 350.0, -450.0) == NavAreaDefault);
    CHECK(AreaAt(navMesh, -350.0, 450.0) == NavAreaDefault);
    CHECK(AreaAt(navMesh, -350.0, -450.0) == NavAreaDefault);
}

TEST(NavArea_ModifierHeightRange) {
    // 아래층(z 0) 위에 위층(z 300, y 0–1000)이 있다.
    NavGeometry geometry = Floor();
    REQUIRE(AddFloor(geometry, -FloorHalf, 0.0, FloorHalf, FloorHalf, 300.0));
    // 위층만 품는 상자와 아래층만 품는 원기둥이다.
    REQUIRE(geometry.AddBoxModifier(
        Box<double>(Vec3d(-600.0, 300.0, 250.0), Vec3d(-200.0, 700.0, 350.0)), Transform(),
        NavAreaObstacle));
    REQUIRE(geometry.AddCylinderModifier(
        150.0, 100.0, Transform(Quatd(), Vec3d(400.0, 500.0, -50.0), Vec3d::One()),
        NavAreaObstacle));
    NavMesh navMesh = BuildWith(geometry);
    REQUIRE(navMesh.IsValid());
    CHECK(AreaAt(navMesh, -400.0, 500.0, 300.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, -400.0, 500.0, 0.0) == NavAreaDefault);
    CHECK(AreaAt(navMesh, 400.0, 500.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 400.0, 500.0, 300.0) == NavAreaDefault);
}

TEST(NavArea_CylinderAndConvexGrowByAgentRadius) {
    NavGeometry geometry = Floor();
    // 반경 100 원기둥(중심 x −400)과 x 400–600 · y −100–100 Convex다. agent 반경 100만큼 넓힌다.
    REQUIRE(geometry.AddCylinderModifier(
        100.0, 100.0, Transform(Quatd(), Vec3d(-400.0, 0.0, -50.0), Vec3d::One()),
        NavAreaObstacle));
    const Vec3d square[] = {
        {400.0, -100.0, -50.0}, {600.0, -100.0, -50.0}, {600.0, 100.0, 50.0}, {400.0, 100.0, 50.0}};
    REQUIRE(geometry.AddConvexModifier(square, Transform(), NavAreaObstacle));
    NavAgentSettings agent;
    agent.radius = 100.0f;
    NavMesh navMesh = BuildWith(geometry, NavAreaTable(), agent);
    REQUIRE(navMesh.IsValid());
    CHECK(AreaAt(navMesh, -400.0 + 170.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, -400.0, -170.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, -400.0 + 260.0, 0.0) == NavAreaDefault);
    CHECK(AreaAt(navMesh, 670.0, 0.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 500.0, 170.0) == NavAreaObstacle);
    CHECK(AreaAt(navMesh, 760.0, 0.0) == NavAreaDefault);
}

TEST(NavArea_SameCostLaterModifierWins) {
    AreaNames names;
    const NavAreaDefinition project[] = {names.Area("First", 2.0f), names.Area("Second", 2.0f)};
    REQUIRE(names.ready);
    Result<NavAreaTable> table = NavAreaTable::Create(&names.pool, project);
    REQUIRE(table);
    constexpr uint8 First = NavFirstProjectArea;
    constexpr uint8 Second = NavFirstProjectArea + 1;
    for (int order = 0; order < 2; ++order) {
        const bool firstLast = order == 1;
        NavGeometry geometry = Floor();
        const uint8 earlier = firstLast ? Second : First;
        const uint8 later = firstLast ? First : Second;
        REQUIRE(geometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(), earlier));
        REQUIRE(geometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(), later));
        NavMesh navMesh = BuildWith(geometry, table.Value());
        REQUIRE(navMesh.IsValid());
        CHECK(AreaAt(navMesh, 0.0, 0.0) == later);
    }
}

TEST(NavArea_ProjectAreaFlags) {
    AreaNames names;
    NavAreaDefinition swim = names.Area("Swim", 3.0f);
    swim.areaFlags = 4;
    const NavAreaDefinition project[] = {swim};
    REQUIRE(names.ready);
    Result<NavAreaTable> table = NavAreaTable::Create(&names.pool, project);
    REQUIRE(table);
    NavGeometry geometry = Floor();
    REQUIRE(geometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(),
                                    NavFirstProjectArea));
    NavMesh navMesh = BuildWith(geometry, table.Value());
    REQUIRE(navMesh.IsValid());
    Result<NavLocation> found =
        navMesh.ProjectPoint(Vec3d(0.0, 0.0, 0.0), Vec3d(ProbeExtent, ProbeExtent, ProbeHeight));
    REQUIRE(found);
    Result<uint16> flags = navMesh.PolyFlags(found.Value().polyRef);
    REQUIRE(flags);
    CHECK(flags.Value() == 4);
}

TEST(NavArea_NullCylinderMakesHole) {
    NavGeometry geometry = Floor();
    REQUIRE(geometry.AddCylinderModifier(
        200.0, 100.0, Transform(Quatd(), Vec3d(0.0, 0.0, -50.0), Vec3d::One()), NavAreaNull));
    NavMesh navMesh = BuildWith(geometry);
    REQUIRE(navMesh.IsValid());
    const NavRaycastResult ray = navMesh.Raycast(Vec3d(-600.0, 0.0, 0.0), Vec3d(600.0, 0.0, 0.0));
    CHECK(ray.result == NavQueryResult::Success);
    CHECK(ray.hit);
    CHECK(ray.hitLocation.x < -200.0);
}

TEST(NavArea_PolyQueriesOnEmptyMesh) {
    const NavMesh empty;
    Result<uint8> area = empty.PolyArea(1);
    CHECK(!area && area.Error() == ErrorCode::NotReady);
    CHECK(empty.Areas().IsDefined(NavAreaDefault));
    NavMesh navMesh = BuildWith(Floor());
    REQUIRE(navMesh.IsValid());
    Result<uint16> flags = navMesh.PolyFlags(InvalidNavPolyRef);
    CHECK(!flags && flags.Error() == ErrorCode::InvalidArgument);
}

} // namespace rocks::test::nav_area_modifier_tests_file
