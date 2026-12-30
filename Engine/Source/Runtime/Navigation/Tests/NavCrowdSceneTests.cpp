// crowd 관리자 장면 시험이다(Docs/Design/Navigation 7.6절 NV7b2b2b — 공개 접점과 subsystem으로): 벽
// 틈 장면의 구간 통로·Resume, 작은 tile 장면의 가시 최적화 간격·움직이는 목표 모퉁이 덮기, Dynamic
// tile 바뀜 다시 찾기, link 지나기. 공용 fixture·시험 agent는 NavCrowdWorldTestSupport.h에 있다.
#include "NavCrowdWorldTestSupport.h"

#include <Navigation/NavLink.generated.h>
#include <Navigation/NavLink.h>
#include <Navigation/NavLinkComponent.generated.h>
#include <Navigation/NavLinkComponent.h>
#include <Navigation/NavLinkProxy.generated.h>
#include <Navigation/NavLinkProxy.h>
#include <World/Navigation/NavLocation.h>
#include <World/Navigation/NavPath.h>

namespace rocks::test::nav_crowd_world_test_support {

namespace {

// 벽 장면: 기본 바닥 가운데 벽(x ±50·y ±600·높이 200)이 위·아래 틈(y 600..1000, −1000..−600)을
// 남긴다. 시험 줄(y −137.3)에서 아래 끝까지 463, 위 끝까지 737이라 직접 찾으면 아래 틈으로 간다.
const Vec3d SceneWallLocation(0.0, 0.0, 100.0);
const Vec3d SceneWallHalf(50.0, 600.0, 100.0);
constexpr double SceneWallEndY = 600.0;
// 벽 양쪽 시작·목표 x다.
constexpr double SceneSideX = 500.0;
// 위 틈 가운데 점이다.
const Vec3d SceneUpperGap(0.0, 800.0, 0.0);
// Resume 시험이 agent를 옮기는 벽 오른쪽 x다(목표가 바로 보인다).
constexpr double SceneMovedX = 300.0;
// 다음 점이 기대 점과 같다고 보는 수평 거리다(cm — float 변환).
constexpr double SceneCornerTolerance = 1.0;
// 다음 점이 옛 통로 모퉁이라고 보는 목표와의 최소 수평 거리다(cm).
constexpr double SceneFarCorner = 300.0;
// 길 찾기를 끝내는 Tick 수다(대기열 포함).
constexpr uint32 ScenePlanTicks = 5;

// 작은 tile 장면(tileSize 300 — 실제 폭은 셀 19 cm 배수로 버린 285 cm, NavMeshBuilder; 평평한
// 바닥은 tile 하나가 다각형 하나)이다. 가시 최적화 간격 0과 1000초.
constexpr const char* SceneSmallTileLayer = R"({ "Navigation": {
    "supportedAgents": [ { "name": "Default", "generation": { "tileSize": 300 } } ] } })";
constexpr const char* SceneEveryTickVisibilityLayer = R"({ "Navigation": {
    "supportedAgents": [ { "name": "Default", "generation": { "tileSize": 300 } } ],
    "crowd": { "pathOptimizationInterval": 0 } } })";
constexpr const char* SceneRareVisibilityLayer = R"({ "Navigation": {
    "supportedAgents": [ { "name": "Default", "generation": { "tileSize": 300 } } ],
    "crowd": { "pathOptimizationInterval": 1000 } } })";
// 옆으로 돌아가는 통로: 시작·목표 x ±600, 옆 점은 시험 줄에서 y +600.
constexpr double SceneDetourX = 600.0;
constexpr double SceneDetourSide = 600.0;
// 가시 최적화 시험의 범위(cm — 목표까지 닿는다)와 두 간격의 옆 벗어남 차이 하한이다.
constexpr float SceneVisibilityRange = 3000.0f;
constexpr double SceneVisibilityMargin = 150.0;
// 첫 가시 최적화 차례를 쓰는 Tick 수다(목표가 없어 통로를 바꾸지 않는다).
constexpr uint32 SceneIdleTicks = 3;
// 움직이는 목표 시험: 시작 x, 목표 후보를 찾는 x 걸음·상한, goal의 y 차이다.
constexpr double SceneGoalStartX = -600.0;
constexpr double SceneGoalStep = 25.0;
constexpr double SceneGoalReach = 1500.0;
constexpr double SceneGoalOffsetY = 60.0;
constexpr usize SceneShortCorridor = 4;
constexpr usize SceneLongCorridor = 5;
// 옆 벗어남·goal 거리 판정에 쓰는 배율이다(기대 거리의 절반을 넘으면 그쪽으로 갔다고 본다).
constexpr double SceneHalfDistanceScale = 0.5;

// Dynamic 장면: 걷는 경로 위 상자(바닥 범위 x ±100·시험 줄 ±100)다.
// 확인 간격은 아주 길다(다시 찾기가 간격을 기다리지 않고 매 Tick 경로 확인에서 일어남을 가른다).
constexpr const char* SceneDynamicLayer = R"({ "Navigation": { "runtimeGeneration": "Dynamic",
    "crowd": { "navmeshCheckInterval": 1000 } } })";
constexpr double SceneObstacleHalf = 100.0;
const Vec3d SceneObstacleLocation(0.0, AgentY, 100.0);
// 상자를 놓은 뒤 tile 다시 짓기가 navmesh에 반영되기를 기다리는 Tick 상한이다(반영은 판으로 본다).
constexpr uint32 SceneRebuildTicks = 60;

// link 장면: 틈(x ±150)으로 나뉜 두 바닥(x 150..1050, y ±500)과 틈을 건너는 link(x ±250).
constexpr double SceneLinkFloorCenterX = 600.0;
const Vec3d SceneLinkFloorHalf(450.0, 500.0, SlabHalfZ);
constexpr double SceneLinkX = 250.0;
constexpr double SceneLinkZ = 10.0;
constexpr double SceneLinkStartX = -SceneSideX - 200.0;
constexpr double SceneLinkTargetX = SceneSideX + 200.0;

// 벽 장면을 짓는다(Initialize·바닥·벽·BeginPlay).
bool SceneStartWall(CrowdFixture& fixture) noexcept {
    return fixture.world->Initialize().IsOk() && fixture.AddFloorAndVolume() &&
           !fixture.AddBox(SceneWallLocation, SceneWallHalf).IsNull() &&
           fixture.world->BeginPlay().IsOk();
}

NavPathResult SceneFindPath(NavigationWorldSubsystem& navigation, const Vec3d& start,
                            const Vec3d& end) noexcept {
    NavPathQuery query;
    query.start = start;
    query.end = end;
    return navigation.FindPath(query);
}

// first 끝 다각형에서 second가 이어지는 경로다(이음 다각형과 점은 한 번). 잇지 못하면 거짓이다.
bool SceneJoinPaths(const NavPath& first, const NavPath& second, NavPath& out) noexcept {
    if (first.corridor.IsEmpty() || second.corridor.IsEmpty() || first.points.IsEmpty() ||
        second.points.IsEmpty() || first.corridor.Last() != second.corridor[0]) {
        return false;
    }

    out.agentIndex = first.agentIndex;
    out.navMeshBuildSerial = first.navMeshBuildSerial;
    out.navMeshVersion = first.navMeshVersion;
    for (const NavPathPoint& point : first.points) {
        if (!out.points.TryPushBack(point)) {
            return false;
        }
    }

    for (usize i = 1; i < second.points.Size(); ++i) {
        if (!out.points.TryPushBack(second.points[i])) {
            return false;
        }
    }

    for (const NavPolyRef poly : first.corridor) {
        if (!out.corridor.TryPushBack(poly)) {
            return false;
        }
    }

    for (usize i = 1; i < second.corridor.Size(); ++i) {
        if (!out.corridor.TryPushBack(second.corridor[i])) {
            return false;
        }
    }

    return true;
}

// start → via → end 경로다(via 다각형을 지난다).
bool SceneDetourPath(NavigationWorldSubsystem& navigation, const Vec3d& start, const Vec3d& via,
                     const Vec3d& end, NavPath& out) noexcept {
    const NavPathResult first = SceneFindPath(navigation, start, via);
    const NavPathResult second = SceneFindPath(navigation, via, end);
    return first.result == NavQueryResult::Success && second.result == NavQueryResult::Success &&
           SceneJoinPaths(first.path, second.path, out);
}

// 경로 점의 y 범위다.
void ScenePathYRange(const NavPath& path, double& minY, double& maxY) noexcept {
    minY = path.points[0].location.y;
    maxY = minY;
    for (const NavPathPoint& point : path.points) {
        minY = point.location.y < minY ? point.location.y : minY;
        maxY = point.location.y > maxY ? point.location.y : maxY;
    }
}

// agent가 point 근처에 멈출 때까지 Tick하며 지난 y 범위를 모은다(상한 WalkTicks). 닿았으면 참이다.
bool SceneWalk(CrowdFixture& fixture, const TestAgent& agent, const Vec3d& point, double& minY,
               double& maxY) noexcept {
    minY = agent.location.y;
    maxY = minY;
    for (uint32 i = 0; i < WalkTicks; ++i) {
        if (!fixture.Tick()) {
            return false;
        }

        minY = agent.location.y < minY ? agent.location.y : minY;
        maxY = agent.location.y > maxY ? agent.location.y : maxY;
        if (PlaneDistance(agent.location, point) < ArriveTolerance &&
            PlaneSpeed(agent.lastVelocity) < StopSpeed) {
            return true;
        }
    }

    return false;
}

// 장애물 회피·끝 감속만 켠다(topology·가시 최적화가 통로를 바꾸지 않는다).
NavCrowdUpdateFlags SceneFollowOnlyFlags() noexcept {
    return NavCrowdUpdateFlags::ObstacleAvoidance | NavCrowdUpdateFlags::SlowdownAtGoal;
}

// 작은 tile 바닥에서 옆 점을 지나는 통로를 SetAgentMovePath로 따라 걷고 가장 큰 y를 돌려준다
// (가시 최적화 간격만 layer로 다르다). 실패하면 거짓이다.
bool SceneWalkDetour(StringView layer, double& maxY) noexcept {
    CrowdFixture fixture{layer};
    if (!fixture.registered || !fixture.Start()) {
        return false;
    }

    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    if (navigation == nullptr || crowd == nullptr) {
        return false;
    }

    TestAgent agent(At(-SceneDetourX));
    agent.moves = true;
    agent.params.updateFlags =
        NavCrowdUpdateFlags::OptimizeVisibility | NavCrowdUpdateFlags::SlowdownAtGoal;
    agent.params.pathOptimizationRange = SceneVisibilityRange;
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    if (!TickTimes(fixture, SceneIdleTicks)) {
        return false;
    }

    NavPath path(fixture.allocator);
    const Vec3d target = At(SceneDetourX);
    if (!SceneDetourPath(*navigation, agent.location, At(0.0) + Vec3d(0.0, SceneDetourSide, 0.0),
                         target, path) ||
        !crowd->SetAgentMovePath(id, path, 0, static_cast<int32>(path.corridor.Size()) - 1,
                                 target)) {
        return false;
    }

    double minY = 0.0;
    const bool arrived = SceneWalk(fixture, agent, target, minY, maxY);
    return fixture.world->Shutdown().IsOk() && arrived;
}

// start에서 x로 걸음씩 나아가며 같은 줄 점까지 FindPath 통로가 count인 첫 점을 찾는다.
bool SceneTargetWithCorridor(NavigationWorldSubsystem& navigation, const Vec3d& start, usize count,
                             Vec3d& out) noexcept {
    for (double dx = SceneGoalStep; dx <= SceneGoalReach; dx += SceneGoalStep) {
        const Vec3d candidate = start + Vec3d(dx, 0.0, 0.0);
        const NavPathResult found = SceneFindPath(navigation, start, candidate);
        if (found.result == NavQueryResult::Success && found.path.corridor.Size() == count) {
            out = candidate;
            return true;
        }
    }

    return false;
}

// 작은 tile 바닥에서 통로 count인 목표를 걸고 goal(목표 옆)을 따라가게 한 첫 Tick의 다음 점을 본다.
bool SceneMovingGoalCorner(usize count, Vec3d& target, Vec3d& goal, Vec3d& corner) noexcept {
    CrowdFixture fixture{StringView(SceneSmallTileLayer)};
    if (!fixture.registered || !fixture.Start()) {
        return false;
    }

    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    if (navigation == nullptr || crowd == nullptr) {
        return false;
    }

    const Vec3d start = At(SceneGoalStartX);
    if (!SceneTargetWithCorridor(*navigation, start, count, target)) {
        return false;
    }

    TestAgent agent(start);
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    if (!fixture.Tick() || !crowd->SetAgentMoveTarget(id, target)) {
        return false;
    }

    agent.tracksGoal = true;
    goal = target + Vec3d(0.0, SceneGoalOffsetY, 0.0);
    agent.goal = goal;
    if (!fixture.Tick()) {
        return false;
    }

    corner = agent.lastCorner;
    return agent.goalUpdates == 1u && fixture.world->Shutdown().IsOk();
}

NavLink SceneGapLink() noexcept {
    NavLink link;
    link.left = Vec3d(-SceneLinkX, AgentY, SceneLinkZ);
    link.right = Vec3d(SceneLinkX, AgentY, SceneLinkZ);
    // 떨어짐 투영이 없어 물리 장면 없이 점 높이 그대로다.
    link.maxFallDownLength = 0.0;
    return link;
}

// link 장면을 짓는다(Initialize·두 바닥·경계·link proxy·BeginPlay).
bool SceneStartLink(CrowdFixture& fixture) noexcept {
    if (!fixture.world->Initialize().IsOk() ||
        fixture.AddBox(Vec3d(-SceneLinkFloorCenterX, 0.0, -SlabHalfZ), SceneLinkFloorHalf)
            .IsNull() ||
        fixture.AddBox(Vec3d(SceneLinkFloorCenterX, 0.0, -SlabHalfZ), SceneLinkFloorHalf)
            .IsNull() ||
        !fixture.AddVolume()) {
        return false;
    }

    auto proxy = fixture.world->SpawnActor<NavLinkProxy>();
    if (!proxy) {
        return false;
    }

    auto component = fixture.world->With<NavLinkProxy>(
        proxy.Value(), [](NavLinkProxy& value) noexcept { return value.LinkComponentHandle(); });
    if (!component || component.Value().IsNull()) {
        return false;
    }

    const NavLink links[] = {SceneGapLink()};
    auto set = fixture.world->With<NavLinkComponent>(
        component.Value(), [&](NavLinkComponent& value) noexcept {
            return value.SetLinks(Span<const NavLink>(links)).IsOk();
        });
    return set && set.Value() && fixture.world->BeginPlay().IsOk();
}

// 통로에서 poly의 자리다(없으면 통로 길이).
usize SceneCorridorIndex(const NavPath& path, NavPolyRef poly) noexcept {
    for (usize index = 0; index < path.corridor.Size(); ++index) {
        if (path.corridor[index] == poly) {
            return index;
        }
    }

    return path.corridor.Size();
}

} // namespace

// SetAgentMovePath는 받은 구간 통로를 따른다: 위 틈 점을 지나 이은 통로면 위 틈으로 가 목표에 닿고,
// 같은 시작의 SetAgentMoveTarget은 가까운 아래 틈으로 간다(7.6절 NV7b2b2b).
TEST(NavCrowdScene_MovePathFollowsGivenCorridor) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(SceneStartWall(fixture));
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(navigation != nullptr && crowd != nullptr);
    const Vec3d start = At(-SceneSideX);
    const Vec3d target = At(SceneSideX);
    double minY = 0.0;
    double maxY = 0.0;
    // 전제: 직접 찾은 경로는 아래 틈으로 간다.
    const NavPathResult direct = SceneFindPath(*navigation, start, target);
    REQUIRE(direct.result == NavQueryResult::Success);
    ScenePathYRange(direct.path, minY, maxY);
    REQUIRE(minY < -SceneWallEndY);
    REQUIRE(maxY < SceneWallEndY);
    NavPath upper(fixture.allocator);
    REQUIRE(SceneDetourPath(*navigation, start, SceneUpperGap, target, upper));

    TestAgent follower(start);
    follower.moves = true;
    follower.params.updateFlags = SceneFollowOnlyFlags();
    const NavCrowdAgentId followerId = crowd->RegisterAgent(follower);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMovePath(followerId, upper, 0,
                                    static_cast<int32>(upper.corridor.Size()) - 1, target));
    CHECK(SceneWalk(fixture, follower, target, minY, maxY));
    CHECK(maxY > SceneWallEndY);
    CHECK(minY > -SceneWallEndY);
    REQUIRE(crowd->UnregisterAgent(followerId));

    TestAgent seeker(start);
    seeker.moves = true;
    seeker.params.updateFlags = SceneFollowOnlyFlags();
    const NavCrowdAgentId seekerId = crowd->RegisterAgent(seeker);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMoveTarget(seekerId, target));
    CHECK(SceneWalk(fixture, seeker, target, minY, maxY));
    CHECK(minY < -SceneWallEndY);
    CHECK(maxY < SceneWallEndY);
    REQUIRE(fixture.world->Shutdown());
}

// ResumeAgent(false)는 옛 통로를 이어(다음 점이 아래 틈 모퉁이), ResumeAgent(true)는 지금 위치에
// 다시 놓고 다시 찾는다(다음 점이 바로 보이는 목표 — 7.6절 NV7b2b2b, UE updateAgentState(repath)).
TEST(NavCrowdScene_ResumeReplanPlacesAgain) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(SceneStartWall(fixture));
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(navigation != nullptr && crowd != nullptr);
    const Vec3d target = At(SceneSideX);
    TestAgent agent(At(-SceneSideX));
    agent.params.updateFlags = SceneFollowOnlyFlags();
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMoveTarget(id, target));
    REQUIRE(TickTimes(fixture, ScenePlanTicks));
    REQUIRE(agent.lastCorner.y < -SceneWallEndY);

    REQUIRE(crowd->PauseAgent(id));
    REQUIRE(fixture.Tick());
    // Pause 중에는 속도가 0이다(resetAgentVelocity). Resume(false)가 WALKING으로 돌리면 옛 통로
    // 모퉁이로 다시 가속한다(모퉁이만 보면 Pause 전 값이 남아 가려내지 못한다).
    REQUIRE(PlaneSpeed(agent.lastVelocity) < StopSpeed);
    agent.location = At(SceneMovedX);
    REQUIRE(crowd->ResumeAgent(id, false));
    REQUIRE(fixture.Tick());
    CHECK(PlaneSpeed(agent.lastVelocity) > StopSpeed);
    CHECK(agent.lastCorner.y < -SceneWallEndY);
    CHECK(PlaneDistance(agent.lastCorner, target) > SceneFarCorner);

    const Result<NavLocation> moved = navigation->ProjectPoint(agent.location);
    REQUIRE(moved.IsOk());
    REQUIRE(crowd->PauseAgent(id));
    REQUIRE(fixture.Tick());
    const uint32 polyChanges = agent.polyChanges;
    REQUIRE(crowd->ResumeAgent(id, true));
    REQUIRE(fixture.Tick());
    CHECK(PlaneDistance(agent.lastCorner, target) < SceneCornerTolerance);
    CHECK(agent.lastNearEnd);
    CHECK(agent.polyChanges > polyChanges);
    CHECK(agent.currentPoly == moved.Value().polyRef);
    REQUIRE(fixture.world->Shutdown());
}

// 가시 최적화 간격(PrepareAgentStep): 간격 0이면 매 Tick 가시 최적화로 옆 통로를 곧게 줄이고,
// 간격이 크면 첫 차례 뒤 끄므로 받은 옆 통로를 따른다(7.6절 NV7b2b2b).
TEST(NavCrowdScene_VisibilityOptimizationInterval) {
    double everyTickMaxY = 0.0;
    double rareMaxY = 0.0;
    REQUIRE(SceneWalkDetour(StringView(SceneEveryTickVisibilityLayer), everyTickMaxY));
    REQUIRE(SceneWalkDetour(StringView(SceneRareVisibilityLayer), rareMaxY));
    CHECK(rareMaxY - AgentY > SceneDetourSide * SceneHalfDistanceScale);
    CHECK(everyTickMaxY + SceneVisibilityMargin < rareMaxY);
}

// 움직이는 목표 모퉁이 덮기 경계(NavCrowdMovingGoalMaxCorridor 5): 통로 4면 다음 점이 goal이고,
// 통로 5면 통로 끝(요청 목표)이다(7.6절 NV7b2b2b, UE PostMovePointUpdate).
TEST(NavCrowdScene_MovingGoalCornerCorridorBoundary) {
    Vec3d target;
    Vec3d goal;
    Vec3d corner;
    REQUIRE(SceneMovingGoalCorner(SceneShortCorridor, target, goal, corner));
    CHECK(PlaneDistance(corner, goal) < SceneCornerTolerance);

    REQUIRE(SceneMovingGoalCorner(SceneLongCorridor, target, goal, corner));
    CHECK(PlaneDistance(corner, target) < SceneCornerTolerance);
    CHECK(PlaneDistance(corner, goal) > SceneGoalOffsetY * SceneHalfDistanceScale);
}

// 걷는 경로 위에 상자를 놓으면(Dynamic tile 다시 짓기) 통로 다각형이 무효가 되어 다음 경로 확인에서
// 다시 찾고 상자를 돌아 닿는다. crowd는 다시 만들지 않는다(7.6절 NV7b2b2b — UE checkPathValidity).
TEST(NavCrowdScene_TileChangeReplans) {
    CrowdFixture fixture{StringView(SceneDynamicLayer)};
    REQUIRE(fixture.registered);
    REQUIRE(fixture.Start());
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(navigation != nullptr && crowd != nullptr);
    TestAgent walker(At(-FarX));
    walker.moves = true;
    walker.params.updateFlags = SceneFollowOnlyFlags();
    const NavCrowdAgentId id = crowd->RegisterAgent(walker);
    REQUIRE(fixture.Tick());
    REQUIRE(walker.resets == 1u);
    REQUIRE(crowd->SetAgentMoveTarget(id, At(FarX)));
    REQUIRE(fixture.Tick());
    // 통로를 받은 agent를 세운 채 상자를 놓고 다시 짓기가 반영될 때까지 기다린다(빌드 속도와
    // 무관하게 같은 자리에서 다시 걷는다).
    REQUIRE(crowd->PauseAgent(id));
    const uint64 version = navigation->AgentNavMesh(0).Version();
    REQUIRE(!fixture
                 .AddBox(SceneObstacleLocation,
                         Vec3d(SceneObstacleHalf, SceneObstacleHalf, SceneObstacleHalf))
                 .IsNull());
    // 판이 오르고 상자가 걸친 tile이 모두 반영될 때까지(대기·실행 tile 0) 기다린다. worker가 tile을
    // 나눠 반영해도 결정적이다.
    auto rebuilt = [&]() noexcept {
        return navigation->AgentNavMesh(0).Version() > version &&
               navigation->PendingTileCount() + navigation->RunningTileJobCount() == 0;
    };
    for (uint32 i = 0; i < SceneRebuildTicks && !rebuilt(); ++i) {
        REQUIRE(fixture.Tick());
    }

    REQUIRE(rebuilt());
    REQUIRE(walker.location.x < -SceneObstacleHalf);
    REQUIRE(crowd->ResumeAgent(id, false));
    bool entered = false;
    bool arrived = false;
    for (uint32 i = 0; i < WalkTicks && !arrived; ++i) {
        REQUIRE(fixture.Tick());
        entered = entered || (math::Abs(walker.location.x) < SceneObstacleHalf &&
                              math::Abs(walker.location.y - AgentY) < SceneObstacleHalf);
        arrived = PlaneDistance(walker.location, At(FarX)) < ArriveTolerance &&
                  PlaneSpeed(walker.lastVelocity) < StopSpeed;
    }

    CHECK(arrived);
    CHECK(!entered);
    CHECK(walker.resets == 1u);
    REQUIRE(fixture.world->Shutdown());
}

// link를 지나는 Tick은 traversingLink 참·다음 점 = link 끝·경로 끝 가까움 거짓이고 현재 다각형이
// link 다각형이다. link 앞에서 다음 점이 link 시작이면 경로 끝 가까움 거짓, 건넌 뒤 마지막 직선에서
// 참이다(7.6절 NV7b2b2b, UE ApplyVelocity·UpdateAgentPaths).
TEST(NavCrowdScene_LinkTraversal) {
    CrowdFixture fixture;
    REQUIRE(fixture.registered);
    REQUIRE(SceneStartLink(fixture));
    NavigationWorldSubsystem* navigation = fixture.Navigation();
    NavCrowd* crowd = fixture.Crowd();
    REQUIRE(navigation != nullptr && crowd != nullptr);
    const Vec3d start = At(SceneLinkStartX);
    const Vec3d target = At(SceneLinkTargetX);
    const Vec3d linkStart = At(-SceneLinkX);
    const Vec3d linkEnd = At(SceneLinkX);
    const NavPathResult found = SceneFindPath(*navigation, start, target);
    REQUIRE(found.result == NavQueryResult::Success);
    REQUIRE(!found.path.partial);

    TestAgent agent(start);
    agent.moves = true;
    agent.params.updateFlags = SceneFollowOnlyFlags();
    const NavCrowdAgentId id = crowd->RegisterAgent(agent);
    REQUIRE(fixture.Tick());
    REQUIRE(crowd->SetAgentMoveTarget(id, target));
    uint32 approachTicks = 0;
    uint32 linkTicks = 0;
    uint32 finalTicks = 0;
    NavPolyRef linkPoly = InvalidNavPolyRef;
    bool arrived = false;
    for (uint32 i = 0; i < WalkTicks && !arrived; ++i) {
        REQUIRE(fixture.Tick());
        if (agent.lastLink) {
            ++linkTicks;
            CHECK(PlaneDistance(agent.lastCorner, linkEnd) < SceneCornerTolerance);
            CHECK(!agent.lastNearEnd);
            if (linkPoly == InvalidNavPolyRef) {
                linkPoly = agent.currentPoly;
            }

            CHECK(agent.currentPoly == linkPoly);
        } else if (linkTicks == 0 &&
                   PlaneDistance(agent.lastCorner, linkStart) < SceneCornerTolerance) {
            ++approachTicks;
            CHECK(!agent.lastNearEnd);
        } else if (linkTicks > 0 &&
                   PlaneDistance(agent.lastCorner, target) < SceneCornerTolerance) {
            ++finalTicks;
            CHECK(agent.lastNearEnd);
        }

        arrived = PlaneDistance(agent.location, target) < ArriveTolerance &&
                  PlaneSpeed(agent.lastVelocity) < StopSpeed;
    }

    CHECK(arrived);
    CHECK(approachTicks > 0u);
    CHECK(linkTicks > 0u);
    CHECK(finalTicks > 0u);
    CHECK(linkPoly != InvalidNavPolyRef);
    // link 다각형(off-mesh)은 link 양 끝 바닥 다각형과 다르고 통로에서 그 둘 사이에 있다(바닥
    // 다각형도 통로에 들므로 "통로에 있다"만으로는 가려내지 못한다).
    const Result<NavLocation> startFloor = navigation->ProjectPoint(linkStart);
    const Result<NavLocation> endFloor = navigation->ProjectPoint(linkEnd);
    REQUIRE(startFloor.IsOk() && endFloor.IsOk());
    CHECK(linkPoly != startFloor.Value().polyRef);
    CHECK(linkPoly != endFloor.Value().polyRef);
    const usize startIndex = SceneCorridorIndex(found.path, startFloor.Value().polyRef);
    const usize linkIndex = SceneCorridorIndex(found.path, linkPoly);
    const usize endIndex = SceneCorridorIndex(found.path, endFloor.Value().polyRef);
    CHECK(startIndex < linkIndex);
    CHECK(linkIndex < endIndex);
    CHECK(endIndex < found.path.corridor.Size());
    REQUIRE(fixture.world->Shutdown());
}

} // namespace rocks::test::nav_crowd_world_test_support
