// 경로 탐색의 단계와 가장 가까운 벽의 시험이다(Docs/Design/Navigation 10.3.1·10.3.2·10.7절 NV10a).
#include "NavTestGeometry.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Navigation/NavAgentSettings.h>
#include <Navigation/NavMesh.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavSearchStep.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <World/Navigation/NavQueryFilter.h>

namespace rocks::test::nav_search_step_tests_file {

using nav_test_geometry::AddBox;
using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;
using nav_test_geometry::BuildIn;
using nav_test_geometry::PathQuery;
using nav_test_geometry::Succeeded;

namespace {

constexpr double Half = 2000.0;     // cm(바닥 반 크기 — tile 열여섯)
constexpr double BoxHalf = 300.0;   // cm(가운데 상자 반 크기)
constexpr double BoxHeight = 200.0; // cm
// 바닥 가장자리에서 깎이는 폭의 범위(cm)다. agent 반경 34와 cell 19의 반올림이다.
constexpr double MinErosion = 34.0;
constexpr double MaxErosion = 34.0 + 2.0 * 19.0;
constexpr double CostTolerance = 0.5;
constexpr int32 LastStep = NumericLimits<int32>::Max();
const Vec3d West(-1500.0, 0.0, 0.0);
const Vec3d East(1500.0, 0.0, 0.0);
constexpr uint8 Mud = NavFirstProjectArea;

// 가운데에 상자가 선 넓은 바닥이다.
NavMesh WideFloorWithBox(const NavMeshGenerationSettings& generation = {}) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, -Half, -Half, Half, Half, 0.0);
    (void)AddBox(geometry, 0.0, 0.0, BoxHalf, 0.0, BoxHeight);
    return BuildDefault(geometry, Bounds(-Half, -Half, -100.0, Half, Half, 400.0), generation);
}

// 부모를 따라가면 시작 node에 닿고, 표시한 길이 best에서 거슬러 간 길과 같은지다.
bool ParentsReachStart(const NavSearchStep& step) noexcept {
    for (const NavSearchNode& node : step.nodes) {
        const NavSearchNode* at = &node;
        usize steps = 0;
        while (at->parent >= 0) {
            if (static_cast<usize>(at->parent) >= step.nodes.Size() ||
                ++steps > step.nodes.Size()) {
                return false;
            }

            at = &step.nodes[static_cast<usize>(at->parent)];
        }

        if (at != &step.nodes[0]) {
            return false;
        }
    }

    usize marked = 0;
    for (const NavSearchNode& node : step.nodes) {
        marked += node.bestPath ? 1u : 0u;
    }

    usize walked = 0;
    for (int32 index = step.best; index >= 0;
         index = step.nodes[static_cast<usize>(index)].parent) {
        if (!step.nodes[static_cast<usize>(index)].bestPath) {
            return false;
        }

        ++walked;
    }

    return walked == marked && walked > 0;
}

// 가장 좋은 길이 corridor와 같은 차례의 같은 다각형인지다.
bool BestPathIs(const NavSearchStep& step, Span<const NavPolyRef> corridor) noexcept {
    int32 index = step.best;
    for (usize left = corridor.Size(); left > 0; --left) {
        if (index < 0 || step.nodes[static_cast<usize>(index)].poly != corridor[left - 1]) {
            return false;
        }

        index = step.nodes[static_cast<usize>(index)].parent;
    }

    return index < 0;
}

bool SameNode(const NavSearchNode& a, const NavSearchNode& b) noexcept {
    return a.cost == b.cost && a.totalCost == b.totalCost && a.parent == b.parent &&
           a.open == b.open && a.position == b.position;
}

} // namespace

// 단계 0은 시작 node 하나다. 마지막 단계는 끝 다각형이 열려 있고, 길이 FindPath의 통로와 같다.
TEST(NavSearchStep_FirstAndLast) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    const NavPathQuery query = PathQuery(West, East);
    const NavPathResult path = navMesh.FindPath(query);
    REQUIRE(Succeeded(path) && !path.partial);
    REQUIRE(path.path.corridor.Size() > 2);
    SystemAllocator allocator;
    NavSearchStep step(allocator);
    REQUIRE(navMesh.InspectSearch(query, 0, step));
    REQUIRE(step.stepCount > 2 && step.step == 0);
    REQUIRE(step.nodes.Size() == 1);
    CHECK(step.best == 0);
    const NavSearchNode& start = step.nodes[0];
    CHECK(start.poly == path.path.corridor[0]);
    CHECK(start.parent == -1 && start.open && start.bestPath && start.changed && !start.link);
    CHECK(start.cost == 0.0 && start.totalCost > 0.0);
    CHECK((start.position - path.path.points[0].location).Length() < 1.0);
    REQUIRE(start.vertexCount >= 3);
    // 시작점이 다각형의 상자 안이다.
    Vec3d low = step.VerticesOf(start)[0];
    Vec3d high = low;
    for (const Vec3d& vertex : step.VerticesOf(start)) {
        low = Vec3d(math::Min(low.x, vertex.x), math::Min(low.y, vertex.y), 0.0);
        high = Vec3d(math::Max(high.x, vertex.x), math::Max(high.y, vertex.y), 0.0);
    }

    CHECK(low.x <= West.x && West.x <= high.x && low.y <= West.y && West.y <= high.y);

    const uint32 count = step.stepCount;
    REQUIRE(navMesh.InspectSearch(query, LastStep, step));
    CHECK(step.stepCount == count && step.step == count - 1);
    CHECK(ParentsReachStart(step));
    CHECK(BestPathIs(step, path.path.corridor.View()));
    REQUIRE(step.best >= 0);
    const NavSearchNode& end = step.nodes[static_cast<usize>(step.best)];
    CHECK(end.open);
    CHECK(math::Abs(end.cost - path.path.cost) < CostTolerance);

    // 음수면 단계의 수만 센다.
    REQUIRE(navMesh.InspectSearch(query, -1, step));
    CHECK(step.stepCount == count);
    CHECK(step.nodes.IsEmpty() && step.vertices.IsEmpty() && step.best == -1);
}

// tile 경계와 장애물을 어떻게 지나도 단계 보기는 FindPath가 한 탐색이다.
TEST(NavSearchStep_MatchesFindPathAcrossTiles) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    NavSearchStep step(allocator);
    constexpr double Coordinates[] = {-1700.0, -900.0, -350.0, 400.0, 950.0, 1650.0};
    int compared = 0;
    for (const double startY : Coordinates) {
        for (const double endY : Coordinates) {
            // 시작과 끝이 상자의 양쪽이다.
            const NavPathQuery query =
                PathQuery(Vec3d(-1600.0, startY, 0.0), Vec3d(1450.0, endY, 0.0));
            const NavPathResult path = navMesh.FindPath(query);
            REQUIRE(Succeeded(path) && !path.partial);
            REQUIRE(navMesh.InspectSearch(query, LastStep, step));
            REQUIRE(step.best >= 0);
            CHECK(BestPathIs(step, path.path.corridor.View()));
            CHECK(math::Abs(step.nodes[static_cast<usize>(step.best)].cost - path.path.cost) <
                  CostTolerance);
            ++compared;
        }
    }

    CHECK(compared == 36);
}

// 단계마다 가장 싼 열린 node 하나가 닫힌다. changed는 앞 단계를 따로 꺼내 견준 것과 같다.
TEST(NavSearchStep_EachStepClosesTheCheapestNode) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    const NavPathQuery query = PathQuery(West, East);
    SystemAllocator allocator;
    NavSearchStep before(allocator);
    REQUIRE(navMesh.InspectSearch(query, 0, before));
    const uint32 count = before.stepCount;
    for (uint32 at = 1; at < count; ++at) {
        NavSearchStep now(allocator);
        REQUIRE(navMesh.InspectSearch(query, static_cast<int32>(at), now));
        REQUIRE(now.step == at && now.nodes.Size() >= before.nodes.Size());
        CHECK(ParentsReachStart(now));
        double cheapest = NumericLimits<double>::Max();
        for (const NavSearchNode& node : before.nodes) {
            cheapest = node.open ? math::Min(cheapest, node.totalCost) : cheapest;
        }

        usize closed = 0;
        for (usize i = 0; i < now.nodes.Size(); ++i) {
            const NavSearchNode& node = now.nodes[i];
            if (i >= before.nodes.Size()) {
                CHECK(node.open && node.changed);
                continue;
            }

            REQUIRE(node.poly == before.nodes[i].poly);
            CHECK(node.changed == !SameNode(node, before.nodes[i]));
            if (before.nodes[i].open && !node.open) {
                ++closed;
                CHECK(node.totalCost == cheapest);
            }
        }

        CHECK(closed == 1);
        before = Move(now);
    }
}

// 끝점이 navmesh 밖이면 끝 다각형 없이 가장 가까이 간 데까지 찾는다. FindPath와 같은 통로다.
TEST(NavSearchStep_EndOffNavMesh) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    NavPathQuery query = PathQuery(West, Vec3d(5000.0, 700.0, 0.0));
    SystemAllocator allocator;
    NavSearchStep step(allocator);
    REQUIRE(navMesh.InspectSearch(query, 0, step));
    CHECK(step.stepCount == 0 && step.nodes.IsEmpty());

    query.requireNavigableEndLocation = false;
    const NavPathResult path = navMesh.FindPath(query);
    REQUIRE(Succeeded(path) && path.partial);
    REQUIRE(navMesh.InspectSearch(query, LastStep, step));
    REQUIRE(step.stepCount > 2);
    CHECK(BestPathIs(step, path.path.corridor.View()));
}

TEST(NavSearchStep_NothingToSearch) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    NavSearchStep step(allocator);
    // 앞에 담았던 것이 남지 않는다.
    REQUIRE(navMesh.InspectSearch(PathQuery(West, East), 1, step));
    REQUIRE(!step.nodes.IsEmpty());
    REQUIRE(navMesh.InspectSearch(PathQuery(Vec3d(9000.0, 0.0, 0.0), East), 0, step));
    CHECK(step.stepCount == 0 && step.nodes.IsEmpty() && step.vertices.IsEmpty());

    // 두 끝이 한 다각형이다.
    REQUIRE(navMesh.InspectSearch(PathQuery(West, West + Vec3d(1.0, 0.0, 0.0)), 0, step));
    CHECK(step.stepCount == 0 && step.nodes.IsEmpty());
}

// 비용 상한을 넘는 다각형은 담지 않는다. 길은 FindPath의 부분 경로다.
TEST(NavSearchStep_CostLimit) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    NavPathQuery query = PathQuery(West, East);
    SystemAllocator allocator;
    NavSearchStep step(allocator);
    REQUIRE(navMesh.InspectSearch(query, LastStep, step));
    const usize unlimited = step.nodes.Size();
    // 곧은 거리보다는 길고 상자를 돌아가는 비용보다는 짧다.
    query.costLimit = (East - West).Length() * 1.01;
    const NavPathResult path = navMesh.FindPath(query);
    REQUIRE(Succeeded(path) && path.partial);
    REQUIRE(navMesh.InspectSearch(query, LastStep, step));
    REQUIRE(step.stepCount > 0);
    CHECK(step.nodes.Size() < unlimited);
    CHECK(ParentsReachStart(step));
    CHECK(BestPathIs(step, path.path.corridor.View()));
    for (const NavSearchNode& node : step.nodes) {
        CHECK(node.totalCost > 0.0 && node.totalCost <= query.costLimit + CostTolerance);
    }
}

TEST(NavSearchStep_RunsOutOfNodes) {
    NavMeshGenerationSettings generation;
    generation.maxSearchNodes = MinNavSearchNodes;
    NavMesh navMesh = WideFloorWithBox(generation);
    REQUIRE(navMesh.IsValid());
    const NavPathQuery query = PathQuery(West, East);
    const NavPathResult path = navMesh.FindPath(query);
    REQUIRE(Succeeded(path) && path.outOfNodes);
    SystemAllocator allocator;
    NavSearchStep step(allocator);
    REQUIRE(navMesh.InspectSearch(query, LastStep, step));
    REQUIRE(step.stepCount > 0);
    CHECK(step.nodes.Size() <= MinNavSearchNodes);
    CHECK(BestPathIs(step, path.path.corridor.View()));
}

// off-mesh link 다각형은 두 끝점이다.
TEST(NavSearchStep_LinkNode) {
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -900.0, -300.0, -100.0, 300.0, 0.0));
    REQUIRE(AddFloor(geometry, 200.0, -300.0, 900.0, 300.0, 0.0));
    NavOffMeshLink link;
    link.start = Vec3d(-200.0, 0.0, 0.0);
    link.end = Vec3d(300.0, 0.0, 0.0);
    REQUIRE(geometry.AddLink(link));
    NavMesh navMesh = BuildDefault(geometry, Bounds(-1000.0, -400.0, -100.0, 1000.0, 400.0, 300.0));
    REQUIRE(navMesh.IsValid());
    const NavPathQuery query = PathQuery(Vec3d(-800.0, 0.0, 0.0), Vec3d(800.0, 0.0, 0.0));
    const NavPathResult path = navMesh.FindPath(query);
    REQUIRE(Succeeded(path) && !path.partial);
    SystemAllocator allocator;
    NavSearchStep step(allocator);
    REQUIRE(navMesh.InspectSearch(query, LastStep, step));
    CHECK(BestPathIs(step, path.path.corridor.View()));
    usize links = 0;
    for (const NavSearchNode& node : step.nodes) {
        if (!node.link) {
            CHECK(node.vertexCount >= 3);
            continue;
        }

        ++links;
        CHECK(node.bestPath);
        REQUIRE(node.vertexCount == 2);
        const Span<const Vec3d> ends = step.VerticesOf(node);
        CHECK(math::Abs(ends[0].x - link.start.x) < 1.0);
        CHECK(math::Abs(ends[1].x - link.end.x) < 1.0);
    }

    CHECK(links == 1);
}

TEST(NavSearchStep_Errors) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    SystemAllocator allocator;
    NavSearchStep step(allocator);
    REQUIRE(navMesh.InspectSearch(PathQuery(West, East), 1, step));
    NavPathQuery query = PathQuery(West, East);
    query.costLimit = -1.0;
    CHECK(navMesh.InspectSearch(query, 0, step).Error() == ErrorCode::InvalidArgument);
    CHECK(step.stepCount == 0 && step.nodes.IsEmpty());

    query = PathQuery(West, Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0));
    CHECK(navMesh.InspectSearch(query, 0, step).Error() == ErrorCode::InvalidArgument);
    query = PathQuery(West, East);
    query.queryExtent = Vec3d(-1.0, 50.0, 50.0);
    CHECK(navMesh.InspectSearch(query, 0, step).Error() == ErrorCode::InvalidArgument);

    NavMesh empty;
    CHECK(empty.InspectSearch(PathQuery(West, East), 0, step).Error() == ErrorCode::NotReady);
}

// 할당에 실패하면 out이 비고, 다음 질의는 그대로 된다.
TEST(NavSearchStep_AllocationFailure) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    const NavPathQuery query = PathQuery(West, East);
    const NavPathResult path = navMesh.FindPath(query);
    REQUIRE(Succeeded(path));
    SystemAllocator system;
    constexpr uint64 MaxAttempts = 64;
    uint64 failures = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        test::NFailAllocator failing(system);
        failing.FailOnAttempt(attempt);
        NavSearchStep step(failing);
        const Result<void> found = navMesh.InspectSearch(query, LastStep, step);
        if (found) {
            break;
        }

        ++failures;
        CHECK(found.Error() == ErrorCode::OutOfMemory);
        CHECK(step.stepCount == 0 && step.nodes.IsEmpty() && step.vertices.IsEmpty());
    }

    CHECK(failures >= 2 && failures < MaxAttempts);
    const NavPathResult again = navMesh.FindPath(query);
    REQUIRE(Succeeded(again));
    CHECK(again.path.cost == path.path.cost);
    CHECK(again.path.points.Size() == path.path.points.Size());
}

// 가까운 변까지의 거리와 자리다. tile의 경계는 벽이 아니다.
TEST(NavWall_NearestEdge) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    // 바닥의 동쪽 가장자리가 가장 가깝다. 사이에 tile 경계(988)가 있다.
    const Vec3d origin(1300.0, 1000.0, 0.0);
    const Result<NavWall> edge = navMesh.FindNearestWall(origin);
    REQUIRE(edge);
    const double toEdge = Half - origin.x;
    CHECK(edge.Value().distance >= toEdge - MaxErosion);
    CHECK(edge.Value().distance <= toEdge - MinErosion);
    CHECK(math::Abs(edge.Value().location.x - (origin.x + edge.Value().distance)) < 1.0);
    CHECK(math::Abs(edge.Value().location.y - origin.y) < 1.0);

    // 상자의 서쪽 벽이다.
    const Result<NavWall> box = navMesh.FindNearestWall(Vec3d(-600.0, 0.0, 0.0));
    REQUIRE(box);
    CHECK(box.Value().distance >= 600.0 - BoxHalf - MaxErosion);
    CHECK(box.Value().distance <= 600.0 - BoxHalf - MinErosion);

    // 반경 안에 있으면 같은 답이고, 없으면 NotFound다.
    const Result<NavWall> near = navMesh.FindNearestWall(origin, toEdge);
    REQUIRE(near);
    CHECK(near.Value().location == edge.Value().location);
    CHECK(near.Value().distance == edge.Value().distance);
    CHECK(navMesh.FindNearestWall(origin, 100.0).Error() == ErrorCode::NotFound);
}

// filter가 지나지 못하는 area의 경계는 벽이다.
TEST(NavWall_FilteredAreaIsAWall) {
    nav_test_geometry::AreaNames names;
    const NavAreaDefinition project[] = {names.Area("Mud", 2.0f)};
    Result<NavAreaTable> table = NavAreaTable::Create(&names.pool, project);
    REQUIRE(names.ready && table);
    NavGeometry geometry;
    REQUIRE(AddFloor(geometry, -Half, -Half, Half, Half, 0.0));
    REQUIRE(geometry.AddBoxModifier(
        Box<double>(Vec3d(-100.0, -Half - 100.0, -50.0), Vec3d(100.0, Half + 100.0, 50.0)),
        Transform(), Mud));
    Result<NavMesh> built = BuildIn(geometry, Bounds(-Half, -Half, -100.0, Half, Half, 400.0),
                                    NavAgentSettings{}, NavMeshGenerationSettings{}, table.Value());
    REQUIRE(built);
    NavMesh& navMesh = built.Value();
    const Vec3d origin(-500.0, 100.0, 0.0);
    const Result<NavWall> open = navMesh.FindNearestWall(origin);
    REQUIRE(open);
    CHECK(open.Value().distance > 1000.0);

    NavQueryFilter filter(names.allocator);
    NavFilterArea mud;
    mud.area = names.Intern("Mud");
    mud.excluded = true;
    REQUIRE(filter.areas.TryPushBack(mud));
    const Result<NavWall> blocked = navMesh.FindNearestWall(origin, {}, &filter);
    REQUIRE(blocked);
    // area 상자는 agent 반경(34)만큼 커지고 cell(19) 단위로 칠해진다.
    CHECK(blocked.Value().distance <= 400.0 - MinErosion + 19.0);
    CHECK(blocked.Value().distance >= 400.0 - MaxErosion);
    CHECK(blocked.Value().location.x < 0.0 && blocked.Value().location.x > origin.x);
}

TEST(NavWall_Errors) {
    NavMesh navMesh = WideFloorWithBox();
    REQUIRE(navMesh.IsValid());
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(navMesh.FindNearestWall(Vec3d(nan, 0.0, 0.0)).Error() == ErrorCode::InvalidArgument);
    CHECK(navMesh.FindNearestWall(West, -1.0).Error() == ErrorCode::InvalidArgument);
    CHECK(navMesh.FindNearestWall(West, nan).Error() == ErrorCode::InvalidArgument);
    CHECK(navMesh.FindNearestWall(Vec3d(9000.0, 0.0, 0.0)).Error() == ErrorCode::NotFound);
    NavMesh empty;
    CHECK(empty.FindNearestWall(West).Error() == ErrorCode::NotReady);
}

} // namespace rocks::test::nav_search_step_tests_file
