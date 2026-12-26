// 경로를 모서리에서 띄우기의 시험이다(Docs/Design/Navigation 10.6·10.7절 NV10d): 꺾이는 점이
// 옮겨 가고, 고친 경로가 통로를 벗어나지 않으며, link와 두 끝이 그대로이고, 실패하면 경로가
// 그대로다.
#include "NavTestGeometry.h"

#include <Core/Containers/Array.h>
#include <Core/Math/IntersectionDistance.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/RandomStream.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SystemAllocator.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavOffMeshLink.h>
#include <Navigation/NavigationAllocator.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <World/Navigation/NavPath.h>
#include <World/Navigation/NavPathPoint.h>

namespace rocks::test::nav_path_offset_tests_file {

using namespace nav_test_geometry;

namespace {

constexpr double SampleStep = 10.0;     // cm
constexpr double SampleTolerance = 1.0; // cm
constexpr double ProbeHeight = 250.0;   // cm
constexpr double Same = 1.0e-3;         // cm
constexpr double Offset = 40.0;         // cm
// 띄운 선이 모서리에서 떨어지는 가장 짧은 거리를 띄우는 거리에 견준 비다. 두 문 사이를 곧게 가는
// 선은 띄운 점보다 모서리에 가깝다.
constexpr double LeastClearance = 0.1;
constexpr double TerrainHalf = 2500.0; // cm
constexpr int TerrainBoxes = 60;
constexpr int TerrainPaths = 150;
constexpr uint32 LinkId = 77;
const Vec3d RoomStart(100.0, 150.0, 0.0);
const Vec3d RoomEnd(850.0, 900.0, 0.0);
const Vec3d IslandEnd(850.0, 1700.0, 0.0);
const Vec3d LinkFrom(850.0, 900.0, 0.0);
const Vec3d LinkTo(850.0, 1300.0, 0.0);

// (0, 0)에서 +X로 갔다가 +Y로 꺾는 폭 width의 복도다.
void AddCorner(NavGeometry& geometry, double width) noexcept {
    CHECK(AddFloor(geometry, 0.0, 0.0, 1000.0, width, 0.0));
    CHECK(AddFloor(geometry, 1000.0 - width, width, 1000.0, 1000.0, 0.0));
}

NavMesh BuildRoom(const NavGeometry& geometry,
                  const NavAreaTable& areas = NavAreaTable()) noexcept {
    Result<NavMesh> built = BuildIn(geometry, Bounds(-100.0, -100.0, -200.0, 1100.0, 2000.0, 400.0),
                                    NavAgentSettings{}, NavMeshGenerationSettings{}, areas);
    return built ? Move(built.Value()) : NavMesh();
}

NavMesh Corner(double width = 300.0) noexcept {
    NavGeometry geometry;
    AddCorner(geometry, width);
    return BuildRoom(geometry);
}

NavPath PathOf(NavMesh& navMesh, const Vec3d& start, const Vec3d& end) noexcept {
    NavPathResult found = navMesh.FindPath(PathQuery(start, end));
    CHECK(Succeeded(found));
    return Move(found.path);
}

bool SamePoints(const NavPath& a, const NavPath& b) noexcept {
    if (a.points.Size() != b.points.Size()) {
        return false;
    }

    for (usize i = 0; i < a.points.Size(); ++i) {
        const NavPathPoint& left = a.points[i];
        const NavPathPoint& right = b.points[i];
        if (left.location != right.location || left.polyRef != right.polyRef ||
            left.flags != right.flags || !(left.customLinkId == right.customLinkId)) {
            return false;
        }
    }

    return true;
}

bool OnFloor(NavMesh& navMesh, const Vec3d& point) noexcept {
    const auto found =
        navMesh.ProjectPoint(point, Vec3d(SampleTolerance, SampleTolerance, ProbeHeight));
    return found && math::Abs(found.Value().location.x - point.x) <= SampleTolerance &&
           math::Abs(found.Value().location.y - point.y) <= SampleTolerance;
}

// link로 건너는 선을 빼고 모든 선이 navmesh 위에 있는지다.
bool StaysOnNavMesh(NavMesh& navMesh, const NavPath& path) noexcept {
    for (usize i = 0; i + 1 < path.points.Size(); ++i) {
        if ((path.points[i].flags & NavPathPointOffMeshLink) != 0) {
            continue;
        }

        const Vec3d start = path.points[i].location;
        const Vec3d span = path.points[i + 1].location - start;
        const int samples = 1 + static_cast<int>(span.Length() / SampleStep);
        for (int sample = 0; sample <= samples; ++sample) {
            if (!OnFloor(navMesh, start + span * (static_cast<double>(sample) / samples))) {
                return false;
            }
        }
    }

    return true;
}

double DistanceToPath(const Vec3d& point, const NavPath& path) noexcept {
    double nearest = (path.points[0].location - point).Length();
    for (usize i = 0; i + 1 < path.points.Size(); ++i) {
        const Segment<double> line{path.points[i].location, path.points[i + 1].location};
        if (const auto closest = TryClosestPoint(line, point)) {
            nearest = math::Min(nearest, (closest.Value() - point).Length());
        }
    }

    return nearest;
}

// 고친 경로가 지키는 것이다: 두 끝, 비용, 통로, navmesh 위.
bool KeepsThePromises(NavMesh& navMesh, const NavPath& before, const NavPath& after) noexcept {
    if (before.cost != after.cost || before.corridor.Size() != after.corridor.Size() ||
        after.points.Size() < 2) {
        return false;
    }

    return before.points[0].location == after.points[0].location &&
           before.points.Last().location == after.points.Last().location &&
           after.points[0].flags == before.points[0].flags &&
           after.points.Last().flags == before.points.Last().flags &&
           StaysOnNavMesh(navMesh, after);
}

} // namespace

// --- 모양 ---

TEST(NavPathOffset_MovesOffTheCorner) {
    NavMesh navMesh = Corner();
    REQUIRE(navMesh.IsValid());
    const NavPath before = PathOf(navMesh, RoomStart, RoomEnd);
    REQUIRE(before.points.Size() >= 3);
    NavPath after = PathOf(navMesh, RoomStart, RoomEnd);
    REQUIRE(navMesh.OffsetPathFromCorners(after, Offset));
    CHECK(KeepsThePromises(navMesh, before, after));
    CHECK(after.Length() > before.Length());
    for (usize i = 1; i + 1 < before.points.Size(); ++i) {
        CHECK(DistanceToPath(before.points[i].location, before) < Same);
        CHECK(DistanceToPath(before.points[i].location, after) > Offset * LeastClearance);
    }

    for (usize i = 1; i + 1 < after.points.Size(); ++i) {
        CHECK(navMesh.IsValidPolyRef(after.points[i].polyRef));
        CHECK(after.points[i].flags == 0);
    }
}

// 거리가 멀수록 더 떨어지고, 같은 경로는 늘 같은 결과다.
TEST(NavPathOffset_FollowsTheDistance) {
    NavMesh navMesh = Corner();
    REQUIRE(navMesh.IsValid());
    const NavPath before = PathOf(navMesh, RoomStart, RoomEnd);
    REQUIRE(before.points.Size() >= 3);
    NavPath near = PathOf(navMesh, RoomStart, RoomEnd);
    NavPath again = PathOf(navMesh, RoomStart, RoomEnd);
    NavPath far = PathOf(navMesh, RoomStart, RoomEnd);
    REQUIRE(navMesh.OffsetPathFromCorners(near, Offset / 4.0));
    REQUIRE(navMesh.OffsetPathFromCorners(again, Offset / 4.0));
    REQUIRE(navMesh.OffsetPathFromCorners(far, Offset * 2.0));
    CHECK(SamePoints(near, again));
    const Vec3d corner = before.points[1].location;
    CHECK(DistanceToPath(corner, far) > DistanceToPath(corner, near));
}

// 문이 거리의 두 배보다 좁으면 가운데를 지난다.
TEST(NavPathOffset_NarrowGatesUseTheMiddle) {
    NavMesh navMesh = Corner(140.0);
    REQUIRE(navMesh.IsValid());
    const Vec3d start(100.0, 70.0, 0.0);
    const Vec3d end(930.0, 900.0, 0.0);
    const NavPath before = PathOf(navMesh, start, end);
    REQUIRE(before.points.Size() >= 3);
    NavPath after = PathOf(navMesh, start, end);
    REQUIRE(navMesh.OffsetPathFromCorners(after, 1.0e4));
    CHECK(KeepsThePromises(navMesh, before, after));
    CHECK(!SamePoints(before, after));
}

TEST(NavPathOffset_StraightPathsStay) {
    NavMesh navMesh = Corner();
    REQUIRE(navMesh.IsValid());
    const Vec3d end(500.0, 150.0, 0.0);
    const NavPath before = PathOf(navMesh, RoomStart, end);
    REQUIRE(before.points.Size() == 2);
    NavPath after = PathOf(navMesh, RoomStart, end);
    REQUIRE(navMesh.OffsetPathFromCorners(after, Offset));
    CHECK(SamePoints(before, after));
}

TEST(NavPathOffset_LinkEndsStay) {
    NavGeometry geometry;
    AddCorner(geometry, 300.0);
    REQUIRE(AddFloor(geometry, 700.0, 1200.0, 1000.0, 1800.0, 0.0));
    NavOffMeshLink link;
    link.start = LinkFrom;
    link.end = LinkTo;
    link.userId = LinkId;
    REQUIRE(geometry.AddLink(link));
    NavMesh navMesh = BuildRoom(geometry);
    REQUIRE(navMesh.IsValid());
    const NavPath before = PathOf(navMesh, RoomStart, IslandEnd);
    REQUIRE(!before.partial);
    NavPath after = PathOf(navMesh, RoomStart, IslandEnd);
    REQUIRE(navMesh.OffsetPathFromCorners(after, Offset));
    CHECK(KeepsThePromises(navMesh, before, after));
    CHECK(DistanceToPath(before.points[1].location, after) > Offset * LeastClearance);
    usize links = 0;
    for (usize i = 0; i + 1 < after.points.Size(); ++i) {
        if ((after.points[i].flags & NavPathPointOffMeshLink) == 0) {
            continue;
        }

        ++links;
        CHECK((after.points[i].location - LinkFrom).Length() < ProbeHeight);
        CHECK(after.points[i].customLinkId == NavLinkId{LinkId});
        bool found = false;
        for (usize k = 0; k + 1 < before.points.Size(); ++k) {
            found = found || (before.points[k].location == after.points[i].location &&
                              before.points[k + 1].location == after.points[i + 1].location);
        }

        CHECK(found);
    }

    CHECK(links == 1);
}

// link 바로 앞에서 시작해도 link의 두 끝은 그대로다.
TEST(NavPathOffset_StartsBesideALink) {
    NavGeometry geometry;
    AddCorner(geometry, 300.0);
    REQUIRE(AddFloor(geometry, 700.0, 1200.0, 1000.0, 1800.0, 0.0));
    NavOffMeshLink link;
    link.start = LinkFrom;
    link.end = LinkTo;
    REQUIRE(geometry.AddLink(link));
    NavMesh navMesh = BuildRoom(geometry);
    REQUIRE(navMesh.IsValid());
    // 끝에 정확히 서서 시작한 경로는 link 점의 표지가 없다(Detour findStraightPath).
    const Vec3d start = LinkTo + Vec3d(0.0, 20.0, 0.0);
    const NavPath before = PathOf(navMesh, start, RoomStart);
    REQUIRE(!before.partial);
    NavPath after = PathOf(navMesh, start, RoomStart);
    REQUIRE(navMesh.OffsetPathFromCorners(after, Offset));
    CHECK(KeepsThePromises(navMesh, before, after));
    usize links = 0;
    for (const NavPathPoint& point : after.points) {
        if ((point.flags & NavPathPointOffMeshLink) != 0) {
            ++links;
            CHECK((point.location - LinkTo).Length() < ProbeHeight);
        }
    }

    CHECK(links == 1);
}

// 상자와 비싼 area를 흩뿌린 바닥에서 어느 경로도 navmesh를 벗어나지 않는다.
TEST(NavPathOffset_RandomTerrainStaysOnTheNavMesh) {
    AreaNames names;
    const NavAreaDefinition project[] = {names.Area("Mud", 2.0f)};
    REQUIRE(names.ready);
    const Result<NavAreaTable> areas = NavAreaTable::Create(&names.pool, project);
    REQUIRE(areas);
    RandomStream random(20261226);
    const auto coordinate = [&](double limit) noexcept {
        return static_cast<double>(
            random.NextInt32InRange(static_cast<int32>(-limit), static_cast<int32>(limit)));
    };
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -TerrainHalf, -TerrainHalf, TerrainHalf, TerrainHalf, 0.0));
    for (int i = 0; i < TerrainBoxes; ++i) {
        const double half = 60.0 + coordinate(1.0) * 20.0 + static_cast<double>(i % 5) * 40.0;
        const double x = coordinate(TerrainHalf - 400.0);
        const double y = coordinate(TerrainHalf - 400.0);
        if (i % 4 == 0) {
            const Box<double> patch(Vec3d(-half, -half, -50.0), Vec3d(half, half, 50.0));
            const Transform at(Quatd::Identity(), Vec3d(x, y, 0.0), Vec3d(1.0, 1.0, 1.0));
            REQUIRE(geometry.AddBoxModifier(patch, at, NavFirstProjectArea));
        } else {
            REQUIRE(AddBox(geometry, x, y, half, 0.0, 300.0));
        }
    }

    Result<NavMesh> built = BuildIn(
        geometry, Bounds(-TerrainHalf, -TerrainHalf, -200.0, TerrainHalf, TerrainHalf, 600.0),
        NavAgentSettings{}, NavMeshGenerationSettings{}, areas.Value());
    REQUIRE(built);
    NavMesh& navMesh = built.Value();
    int offset = 0;
    for (int i = 0; i < TerrainPaths; ++i) {
        const Vec3d start(coordinate(TerrainHalf - 200.0), coordinate(TerrainHalf - 200.0), 0.0);
        const Vec3d end(coordinate(TerrainHalf - 200.0), coordinate(TerrainHalf - 200.0), 0.0);
        const NavPathResult found = navMesh.FindPath(PathQuery(start, end));
        if (!Succeeded(found) || found.path.points.Size() < 3) {
            continue;
        }

        SystemAllocator allocator;
        NavPath after(allocator);
        REQUIRE(after.TryCopyFrom(found.path));
        const double distance = 10.0 + static_cast<double>(i % 7) * 25.0;
        REQUIRE(navMesh.OffsetPathFromCorners(after, distance));
        CHECK(KeepsThePromises(navMesh, found.path, after));
        offset += SamePoints(found.path, after) ? 0 : 1;
    }

    // 시험이 뜻을 가질 만큼 꺾인 경로가 있다.
    CHECK(offset > TerrainPaths / 4);
}

// --- 고치지 않는 때 ---

TEST(NavPathOffset_RejectsBadInput) {
    NavMesh navMesh = Corner();
    REQUIRE(navMesh.IsValid());
    const NavPath before = PathOf(navMesh, RoomStart, RoomEnd);
    NavPath path = PathOf(navMesh, RoomStart, RoomEnd);
    const double distances[] = {0.0, -1.0, platform::PlatformMath::QuietNaN<double>(),
                                platform::PlatformMath::Infinity<double>()};
    for (const double distance : distances) {
        const Result<void> offset = navMesh.OffsetPathFromCorners(path, distance);
        CHECK(!offset && offset.Error() == ErrorCode::InvalidArgument);
    }

    const Result<void> empty = NavMesh().OffsetPathFromCorners(path, Offset);
    CHECK(!empty && empty.Error() == ErrorCode::NotReady);

    // 통로가 없는 경로와 이 navmesh에 없는 다각형의 경로다.
    path.corridor.Clear();
    const Result<void> bare = navMesh.OffsetPathFromCorners(path, Offset);
    CHECK(!bare && bare.Error() == ErrorCode::InvalidArgument);
    CHECK(SamePoints(before, path));
}

TEST(NavPathOffset_RejectsAPathOfAnotherNavMesh) {
    NavMesh navMesh = Corner();
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, 0.0, 0.0, 300.0, 300.0, 0.0));
    const NavMesh other = BuildRoom(geometry);
    REQUIRE(navMesh.IsValid() && other.IsValid());
    const NavPath before = PathOf(navMesh, RoomStart, RoomEnd);
    NavPath path = PathOf(navMesh, RoomStart, RoomEnd);
    const Result<void> offset = other.OffsetPathFromCorners(path, Offset);
    CHECK(!offset && offset.Error() == ErrorCode::InvalidArgument);
    CHECK(SamePoints(before, path));
}

TEST(NavPathOffset_LongPathsStay) {
    NavMesh navMesh = Corner();
    REQUIRE(navMesh.IsValid());
    NavPath path = PathOf(navMesh, RoomStart, RoomEnd);
    const NavPathPoint corner = path.points[1];
    while (path.points.Size() <= 100) {
        REQUIRE(path.points.TryInsert(corner, 1));
    }

    NavPath before(NavigationAllocator());
    REQUIRE(before.TryCopyFrom(path));
    REQUIRE(navMesh.OffsetPathFromCorners(path, Offset));
    CHECK(SamePoints(before, path));
}

TEST(NavPathOffset_OutOfMemoryKeepsThePath) {
    NavMesh navMesh = Corner();
    REQUIRE(navMesh.IsValid());
    const NavPath before = PathOf(navMesh, RoomStart, RoomEnd);
    SystemAllocator system;
    NFailAllocator allocator(system);
    NavPath path(allocator);
    REQUIRE(path.TryCopyFrom(before));
    allocator.FailOnAttempt(1);
    const Result<void> offset = navMesh.OffsetPathFromCorners(path, Offset);
    CHECK(!offset && offset.Error() == ErrorCode::OutOfMemory);
    CHECK(SamePoints(before, path));
    allocator.DisableFailure();
    REQUIRE(navMesh.OffsetPathFromCorners(path, Offset));
    CHECK(!SamePoints(before, path));
}

} // namespace rocks::test::nav_path_offset_tests_file
