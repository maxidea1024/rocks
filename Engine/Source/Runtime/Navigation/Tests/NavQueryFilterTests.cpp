// query filter·경로 비용 시험(Docs/Design/Navigation 4.9절 NV3b — World 없이 형상·area modifier·
// filter를 직접 만든다).
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaTable.h>
#include <Platform/PlatformMath.h>
#include <World/Navigation/NavQueryFilter.h>
#include <string.h>

namespace rocks::test::nav_query_filter_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildIn;
using nav_test_geometry::PathQuery;
using nav_test_geometry::Succeeded;

namespace {

constexpr double FloorHalf = 1000.0; // cm
constexpr double StripHalf = 100.0;  // cm(가운데 띠 반 폭)
constexpr double GapStart = 600.0;   // cm(띠가 끝나는 y — 그 위로 돌아갈 수 있다)
constexpr float MudCost = 10.0f;
constexpr float GateEnteringCost = 5000.0f;
constexpr float RoadCost = 0.5f;
constexpr uint16 SwimFlag = 2;
constexpr int RandomDraws = 32;
constexpr uint64 RandomSeed = 77;

constexpr uint8 Mud = NavFirstProjectArea;
constexpr uint8 Gate = NavFirstProjectArea + 1;
constexpr uint8 Swim = NavFirstProjectArea + 2;
constexpr uint8 Road = NavFirstProjectArea + 3;

// 시험 name pool과 area 표다(Mud 비용 10, Gate 진입 비용 5000, Swim flag 2, Road 비용 0.5).
struct FilterNames {
    FilterNames() noexcept : pool(allocator), table() {
        ready = pool.Initialize().IsOk();
        NavAreaDefinition project[4];
        project[0] = Area("Mud", MudCost);
        project[1] = Area("Gate", 1.0f);
        project[1].fixedAreaEnteringCost = GateEnteringCost;
        project[2] = Area("Swim", 1.0f);
        project[2].areaFlags = SwimFlag;
        project[3] = Area("Road", RoadCost);
        Result<NavAreaTable> created = NavAreaTable::Create(&pool, project);
        ready = ready && created.IsOk();
        if (created) {
            table = created.Value();
        }
    }

    ~FilterNames() {
        CHECK(pool.Shutdown());
    }

    Name Intern(const char* text) noexcept {
        auto interned = pool.TryIntern(StringView(text, strlen(text)));
        ready = ready && interned.IsOk();
        return interned ? interned.Value() : Name();
    }

    NavAreaDefinition Area(const char* name, float cost) noexcept {
        NavAreaDefinition area;
        area.name = Intern(name);
        area.defaultCost = cost;
        return area;
    }

    NavFilterArea Override(const char* name) noexcept {
        NavFilterArea entry;
        entry.area = Intern(name);
        return entry;
    }

    SystemAllocator allocator;
    NamePool pool;
    NavAreaTable table;
    bool ready = false;
};

// 바닥 높이 z −50–50의 상자다.
Box<double> Slab(double x0, double y0, double x1, double y1) noexcept {
    return Box<double>(Vec3d(x0, y0, -50.0), Vec3d(x1, y1, 50.0));
}

// 바닥 가운데 x 띠(area)다. fullWidth면 바닥을 가로지르고, 아니면 y GapStart 위로 돌아갈 틈이 있다.
NavMesh StripFloor(const NavAreaTable& table, uint8 area, bool fullWidth) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0);
    (void)geometry.AddBoxModifier(
        Slab(-StripHalf, -FloorHalf - 100.0, StripHalf, fullWidth ? FloorHalf + 100.0 : GapStart),
        Transform(), area);
    Result<NavMesh> built =
        BuildIn(geometry, Bounds(-FloorHalf, -FloorHalf, -200.0, FloorHalf, FloorHalf, 400.0),
                NavAgentSettings{}, NavMeshGenerationSettings{}, table);
    if (!built) {
        return NavMesh();
    }

    return Move(built.Value());
}

NavPathQuery Across(const NavQueryFilter* filter) noexcept {
    NavPathQuery query = PathQuery({-600.0, 0.0, 0.0}, {600.0, 0.0, 0.0});
    query.filter = filter;
    return query;
}

double WidestY(const NavPathResult& path) noexcept {
    double widest = 0.0;
    for (const NavPathPoint& point : path.path.points) {
        widest = math::Max(widest, math::Abs(point.location.y));
    }

    return widest;
}

} // namespace

TEST(NavFilter_ExpensiveAreaAndTravelOverride) {
    FilterNames names;
    REQUIRE(names.ready);
    NavMesh navMesh = StripFloor(names.table, Mud, false);
    REQUIRE(navMesh.IsValid());
    // 기본 filter: 비싼 띠를 돌아간다.
    NavPathResult around = navMesh.FindPath(Across(nullptr));
    REQUIRE(Succeeded(around));
    CHECK(WidestY(around) > GapStart);

    // 이동 비용 덮어쓰기 1이면 가로지른다.
    NavQueryFilter cheap(names.allocator);
    NavFilterArea mud = names.Override("Mud");
    mud.overrideTravelCost = true;
    mud.travelCostOverride = 0.25f; // 1 미만은 1이다
    REQUIRE(cheap.areas.TryPushBack(mud));
    NavPathResult straight = navMesh.FindPath(Across(&cheap));
    REQUIRE(Succeeded(straight));
    CHECK(WidestY(straight) < StripHalf);
    // A* 비용은 다각형 변 중점 사이 거리라 꺾이는 점 길이 이상이다(Detour·UE 같다).
    CHECK(straight.path.cost >= straight.path.Length() - 1.0);
    CHECK(straight.path.cost < straight.path.Length() * 1.3);
}

TEST(NavFilter_ExcludedAreaIsNotCrossed) {
    FilterNames names;
    REQUIRE(names.ready);
    NavQueryFilter excluded(names.allocator);
    NavFilterArea mud = names.Override("Mud");
    mud.excluded = true;
    // 같은 area 뒤 항목이 이긴다(앞 덮어쓰기는 지워진다).
    NavFilterArea earlier = names.Override("Mud");
    earlier.overrideTravelCost = true;
    REQUIRE(excluded.areas.TryPushBack(earlier));
    REQUIRE(excluded.areas.TryPushBack(mud));

    NavMesh gap = StripFloor(names.table, Mud, true);
    REQUIRE(gap.IsValid());
    // 기본 filter는 비싸도 가로지른다(다른 길 없음).
    NavPathResult crossing = gap.FindPath(Across(nullptr));
    REQUIRE(Succeeded(crossing));
    CHECK(!crossing.partial);
    // 제외하면 끝점 투영이 띠 건너편 poly라 부분 경로다.
    NavPathResult blocked = gap.FindPath(Across(&excluded));
    REQUIRE(blocked.result == NavQueryResult::Success);
    CHECK(blocked.partial);
    CHECK(blocked.path.points[blocked.path.points.Size() - 1].location.x < -StripHalf + 1.0);
}

TEST(NavFilter_EnteringCostChangesPath) {
    FilterNames names;
    REQUIRE(names.ready);
    NavMesh navMesh = StripFloor(names.table, Gate, false);
    REQUIRE(navMesh.IsValid());
    // 표의 진입 비용 5000이면 돌아간다.
    NavPathResult around = navMesh.FindPath(Across(nullptr));
    REQUIRE(Succeeded(around));
    CHECK(WidestY(around) > GapStart);
    // 진입 비용 덮어쓰기 0(음수는 0)이면 가로지른다.
    NavQueryFilter noEntering(names.allocator);
    NavFilterArea gate = names.Override("Gate");
    gate.overrideEnteringCost = true;
    gate.enteringCostOverride = -3.0f;
    REQUIRE(noEntering.areas.TryPushBack(gate));
    NavPathResult straight = navMesh.FindPath(Across(&noEntering));
    REQUIRE(Succeeded(straight));
    CHECK(WidestY(straight) < StripHalf);
}

TEST(NavFilter_IncludeAndExcludeFlags) {
    FilterNames names;
    REQUIRE(names.ready);
    NavMesh navMesh = StripFloor(names.table, Swim, true);
    REQUIRE(navMesh.IsValid());
    NavPathResult swim = navMesh.FindPath(Across(nullptr));
    REQUIRE(Succeeded(swim));
    CHECK(!swim.partial);

    NavQueryFilter noSwim(names.allocator);
    noSwim.excludeFlags = SwimFlag;
    NavPathResult excluded = navMesh.FindPath(Across(&noSwim));
    REQUIRE(excluded.result == NavQueryResult::Success);
    CHECK(excluded.partial);

    NavQueryFilter walkOnly(names.allocator);
    walkOnly.includeFlags = 1;
    NavPathResult included = navMesh.FindPath(Across(&walkOnly));
    REQUIRE(included.result == NavQueryResult::Success);
    CHECK(included.partial);
}

TEST(NavFilter_InvalidFilter) {
    FilterNames names;
    REQUIRE(names.ready);
    NavMesh navMesh = StripFloor(names.table, Mud, false);
    REQUIRE(navMesh.IsValid());
    NavQueryFilter unknown(names.allocator);
    REQUIRE(unknown.areas.TryPushBack(names.Override("Lava")));
    CHECK(navMesh.FindPath(Across(&unknown)).result == NavQueryResult::Invalid);
    CHECK(navMesh.Raycast(Vec3d(-600.0, 0.0, 0.0), Vec3d(600.0, 0.0, 0.0), &unknown).result ==
          NavQueryResult::Invalid);
    Result<NavLocation> projected = navMesh.ProjectPoint(Vec3d(0.0, 0.0, 0.0), {}, &unknown);
    CHECK(!projected && projected.Error() == ErrorCode::InvalidArgument);
    RandomStream random(RandomSeed);
    Result<NavLocation> point =
        navMesh.RandomReachablePointInRadius(Vec3d(0.0, 0.0, 0.0), 300.0, random, &unknown);
    CHECK(!point && point.Error() == ErrorCode::InvalidArgument);

    NavQueryFilter notFinite(names.allocator);
    NavFilterArea mud = names.Override("Mud");
    mud.overrideTravelCost = true;
    mud.travelCostOverride = platform::PlatformMath::QuietNaN<float>();
    REQUIRE(notFinite.areas.TryPushBack(mud));
    CHECK(navMesh.FindPath(Across(&notFinite)).result == NavQueryResult::Invalid);
    // 덮어쓰기를 켜지 않은 값은 보지 않는다.
    notFinite.areas[0].overrideTravelCost = false;
    CHECK(Succeeded(navMesh.FindPath(Across(&notFinite))));
}

TEST(NavFilter_OtherQueriesSkipExcludedArea) {
    FilterNames names;
    REQUIRE(names.ready);
    NavMesh navMesh = StripFloor(names.table, Mud, true);
    REQUIRE(navMesh.IsValid());
    NavQueryFilter excluded(names.allocator);
    NavFilterArea mud = names.Override("Mud");
    mud.excluded = true;
    REQUIRE(excluded.areas.TryPushBack(mud));

    // 투영: 띠 가운데 점은 기본 filter면 Mud poly, 제외하면 띠 밖 poly다.
    const Vec3d extent(300.0, 300.0, 50.0);
    Result<NavLocation> onMud = navMesh.ProjectPoint(Vec3d(0.0, 0.0, 0.0), extent);
    REQUIRE(onMud);
    CHECK(navMesh.PolyArea(onMud.Value().polyRef).Value() == Mud);
    Result<NavLocation> offMud = navMesh.ProjectPoint(Vec3d(0.0, 0.0, 0.0), extent, &excluded);
    REQUIRE(offMud);
    CHECK(navMesh.PolyArea(offMud.Value().polyRef).Value() != Mud);

    // raycast: 제외 area에서 막힌다.
    const NavRaycastResult open = navMesh.Raycast(Vec3d(-600.0, 0.0, 0.0), Vec3d(600.0, 0.0, 0.0));
    CHECK(open.result == NavQueryResult::Success && !open.hit);
    const NavRaycastResult blocked =
        navMesh.Raycast(Vec3d(-600.0, 0.0, 0.0), Vec3d(600.0, 0.0, 0.0), &excluded);
    CHECK(blocked.result == NavQueryResult::Success && blocked.hit);
    CHECK(blocked.hitLocation.x < -StripHalf + 1.0);

    // 임의 점: 제외 area poly를 고르지 않는다.
    RandomStream random(RandomSeed);
    for (int i = 0; i < RandomDraws; ++i) {
        Result<NavLocation> point =
            navMesh.RandomReachablePointInRadius(Vec3d(-300.0, 0.0, 0.0), 600.0, random, &excluded);
        REQUIRE(point);
        CHECK(navMesh.PolyArea(point.Value().polyRef).Value() != Mud);
    }
}

TEST(NavFilter_PathCost) {
    FilterNames names;
    REQUIRE(names.ready);
    // 바닥만: A* 누적 비용(다각형 변 위 node 사이 거리)은 직선 경로 길이 이상이다.
    NavGeometry floorOnly;
    REQUIRE(AddFloor(floorOnly, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0));
    const Box<double> bounds = Bounds(-FloorHalf, -FloorHalf, -200.0, FloorHalf, FloorHalf, 400.0);
    Result<NavMesh> plain = BuildIn(floorOnly, bounds, {}, {}, names.table);
    REQUIRE(plain);
    NavPathResult base = plain.Value().FindPath(Across(nullptr));
    REQUIRE(Succeeded(base));
    CHECK(base.path.cost >= base.path.Length() - 1.0);

    // 온 바닥이 Mud(비용 10)면 같은 다각형 경로의 비용이 10배다.
    NavGeometry mudFloor;
    REQUIRE(AddFloor(mudFloor, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0));
    REQUIRE(mudFloor.AddBoxModifier(Slab(-2000.0, -2000.0, 2000.0, 2000.0), Transform(), Mud));
    Result<NavMesh> mud = BuildIn(mudFloor, bounds, {}, {}, names.table);
    REQUIRE(mud);
    NavPathResult muddy = mud.Value().FindPath(Across(nullptr));
    REQUIRE(Succeeded(muddy));
    CHECK(math::Abs(muddy.path.cost - base.path.cost * MudCost) < base.path.cost * 0.01);

    // 띠 하나를 가로지르면 진입 비용이 한 번 더해진다(Default로 돌아갈 때 0, 끝 구간에는 없다).
    NavPathResult gate = StripFloor(names.table, Gate, true).FindPath(Across(nullptr));
    REQUIRE(Succeeded(gate));
    CHECK(gate.path.cost > base.path.cost + GateEnteringCost - 100.0);
    CHECK(gate.path.cost < base.path.cost + GateEnteringCost + 100.0);

    // 시작·끝이 같은 다각형이면 직선 거리 × 그 area 이동 비용이다(진입 비용 없음).
    NavPathQuery inside = PathQuery({-400.0, 300.0, 0.0}, {-400.0, -300.0, 0.0});
    NavPathResult same = mud.Value().FindPath(inside);
    REQUIRE(Succeeded(same));
    REQUIRE(same.path.points.Size() == 2u);
    if (same.path.points[0].polyRef == same.path.points[1].polyRef) {
        CHECK(math::Abs(same.path.cost - same.path.Length() * MudCost) < 1.0e-3);
    }

    // 부분 경로는 마지막 다각형까지의 누적 비용이다.
    NavPathQuery limited = Across(nullptr);
    limited.costLimit = base.path.cost * 0.5;
    NavPathResult partial = plain.Value().FindPath(limited);
    REQUIRE(Succeeded(partial));
    CHECK(partial.partial);
    CHECK(partial.path.cost > 0.0);
    CHECK(partial.path.cost < base.path.cost);
}

TEST(NavFilter_CheapAreaScalesHeuristic) {
    FilterNames names;
    REQUIRE(names.ready);
    // 가운데 구멍(Null)을 위·아래로 같은 길이에 돌 수 있다. Road(비용 0.5 — heuristic 배율이
    // 0.5배)를 칠한 쪽으로 돈다.
    const Box<double> bounds = Bounds(-FloorHalf, -FloorHalf, -200.0, FloorHalf, FloorHalf, 400.0);
    NavGeometry plainGeometry;
    REQUIRE(AddFloor(plainGeometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0));
    REQUIRE(
        plainGeometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(), NavAreaNull));
    Result<NavMesh> plain = BuildIn(plainGeometry, bounds, {}, {}, names.table);
    REQUIRE(plain);
    NavPathResult base = plain.Value().FindPath(PathQuery({-800.0, 0.0, 0.0}, {800.0, 0.0, 0.0}));
    REQUIRE(Succeeded(base));

    for (int side = 0; side < 2; ++side) {
        const double sign = side == 0 ? 1.0 : -1.0;
        NavGeometry geometry;
        REQUIRE(AddFloor(geometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0));
        REQUIRE(
            geometry.AddBoxModifier(Slab(-300.0, -300.0, 300.0, 300.0), Transform(), NavAreaNull));
        const Box<double> road = side == 0 ? Slab(-2000.0, 100.0, 2000.0, 2000.0)
                                           : Slab(-2000.0, -2000.0, 2000.0, -100.0);
        REQUIRE(geometry.AddBoxModifier(road, Transform(), Road));
        Result<NavMesh> built = BuildIn(geometry, bounds, {}, {}, names.table);
        REQUIRE(built);
        NavPathResult path =
            built.Value().FindPath(PathQuery({-800.0, 0.0, 0.0}, {800.0, 0.0, 0.0}));
        REQUIRE(Succeeded(path));
        double farthest = 0.0;
        for (const NavPathPoint& point : path.path.points) {
            farthest = math::Max(farthest, point.location.y * sign);
        }

        CHECK(farthest > 300.0);
        CHECK(path.path.cost < base.path.cost);
    }
}

} // namespace rocks::test::nav_query_filter_tests_file
