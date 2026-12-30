// DetourCrowd 반입 시험이다(Docs/Design/Navigation 7.6·7.7절 NV7a1): Rocks가 지은 navmesh 위에서
// dtCrowd가 돈다(DT_POLYREF64·가상 filter·Detour 할당 hook 아래에서). 바닥 위 agent 하나가
// requestMoveTarget으로 목표에 닿고, 긴 경로는 첫 Tick의 짧은 검색으로 끝나지 않아 경로 대기열
// (sliced)이 여러 Tick에 걸쳐 찾는다. NV7a2부터 agent는 navmesh 기본 filter 칸으로 들어간다.
#include "NavCrowdTestSupport.h"
#include "NavTestGeometry.h"

#include <Navigation/NavMeshGenerationSettings.h>

namespace rocks::test::nav_crowd_upstream_tests_file {

using nav_crowd_test_support::CrowdHolder;
using nav_crowd_test_support::DefaultHeuristicScale;
using nav_crowd_test_support::Project;
using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;

namespace {

// 긴 복도다: 작은 tile을 길게 늘어놓아 A* 노드 확장이 첫 update의 짧은 검색(20회)과 대기열 갱신
// (update마다 100회) 두 번으로 끝나지 않는다(측정: 네 번째 update에서 경로 완성).
constexpr double CorridorLength = 60000.0;         // cm
constexpr double CorridorHalfWidth = 300.0;        // cm
constexpr float CorridorTileSize = MinNavTileSize; // cm
constexpr double StartX = 500.0;                   // cm
constexpr double TargetX = 59500.0;                // cm
constexpr int MaxAgents = 4;
constexpr float AgentRadius = 34.0f;            // cm
constexpr float AgentHeight = 144.0f;           // cm
constexpr float AgentMaxSpeed = 600.0f;         // cm/s
constexpr float AgentMaxAcceleration = 2000.0f; // cm/s²
// 이웃 찾기·경로 다듬기 범위다(agent 반경 배수 — upstream RecastDemo 값).
constexpr float CollisionQueryRadii = 12.0f;
constexpr float PathOptimizationRadii = 30.0f;
constexpr float StepSeconds = 0.1f;
// 목표까지 가는 데 넉넉한 Tick 수다(거리 59000 / 초속 600 = 99초 = 990 Tick).
constexpr int MaxSteps = 3000;
// 목표에 닿았다고 보는 수평 거리다(cm).
constexpr double ArriveDistance = 10.0;
// dtCrowd::init이 정하는 통로 경로 상한이다(upstream m_maxPathResult). 이보다 짧아야 잘린 경로가
// 아니다.
constexpr int UpstreamMaxPathResult = 256;
// patch 전 upstream(NV7a1)에서 잰 궤적 golden이다. 경로는 네 번째 update에 완성되고(대기열이 여러
// update에 걸쳐 찾는다 — 첫 update는 짧은 검색과 대기열 갱신 한 번), agent는 985번째 update에
// 닿는다. Rocks.patch 뒤에도 같아야 한다(7.7절 — 분할·filter 칸이 결과를 바꾸지 않는다).
constexpr int UpstreamValidUpdate = 4;
constexpr int UpstreamArriveUpdate = 985;

NavMesh LongCorridor() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -CorridorHalfWidth, CorridorLength, CorridorHalfWidth, 0.0);
    NavMeshGenerationSettings generation;
    generation.tileSize = CorridorTileSize;
    return BuildDefault(
        geometry, Bounds(0.0, -CorridorHalfWidth, -100.0, CorridorLength, CorridorHalfWidth, 400.0),
        generation);
}

} // namespace

TEST(NavCrowdUpstream_AgentReachesFarTargetThroughPathQueue) {
    const NavMesh navMesh = LongCorridor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);

    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    // upstream 동작 재현(NV7a3b — 7.6절): 모퉁이 offset 없음, 감속 표지 켬. 가시 최적화 조건(모퉁이
    // > 1, 마지막부터)은 재현하지 않는다 — 곧은 복도라 golden에 영향이 없다.
    REQUIRE(crowd.setPathOffsetRadiusMultiplier(0.0f));

    dtPolyRef startRef = 0;
    dtPolyRef targetRef = 0;
    float startOnMesh[3];
    float targetOnMesh[3];
    REQUIRE(Project(crowd, *state, state->filter, Vec3d(StartX, 0.0, 0.0), &startRef, startOnMesh));
    REQUIRE(
        Project(crowd, *state, state->filter, Vec3d(TargetX, 0.0, 0.0), &targetRef, targetOnMesh));

    dtCrowdAgentParams params = nav_crowd_test_support::DefaultAgentParams();
    params.radius = AgentRadius;
    params.height = AgentHeight;
    params.maxAcceleration = AgentMaxAcceleration;
    params.maxSpeed = AgentMaxSpeed;
    params.collisionQueryRange = AgentRadius * CollisionQueryRadii;
    params.pathOptimizationRange = AgentRadius * PathOptimizationRadii;
    params.updateFlags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS |
                         DT_CROWD_OPTIMIZE_TOPO | DT_CROWD_SLOWDOWN_AT_GOAL;
    const int index =
        crowd.addAgent(startOnMesh, &params, &state->filter, DefaultHeuristicScale(*state));
    REQUIRE(index >= 0);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    REQUIRE(agent != nullptr);
    REQUIRE(agent->state == DT_CROWDAGENT_STATE_WALKING);
    REQUIRE(crowd.requestMoveTarget(index, targetRef, targetOnMesh));

    // 첫 update: 짧은 검색이 끝나지 않아 경로를 대기열에 맡기고, 같은 update의 대기열 갱신으로도
    // 끝나지 않는다(upstream updateMoveRequest 순서).
    crowd.update(StepSeconds, nullptr);
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);

    int validUpdate = -1;
    int arriveUpdate = -1;
    for (int update = 2; update <= MaxSteps && arriveUpdate < 0; ++update) {
        crowd.update(StepSeconds, nullptr);
        REQUIRE(agent->targetState != DT_CROWDAGENT_TARGET_FAILED);
        if (validUpdate < 0 && agent->targetState == DT_CROWDAGENT_TARGET_VALID) {
            validUpdate = update;
            // 대기열이 처음부터 목표까지 찾은 경로다(부분 경로도, 상한에 잘린 경로도 아니다).
            CHECK(!agent->partial);
            CHECK(agent->corridor.getLastPoly() == targetRef);
            CHECK(agent->corridor.getPathCount() < UpstreamMaxPathResult);
        }

        const Vec3d at = navigation::FromRecastPoint(agent->npos, state->origin);
        const Vec3d goal = navigation::FromRecastPoint(targetOnMesh, state->origin);
        const double dx = at.x - goal.x;
        const double dy = at.y - goal.y;
        if (dx * dx + dy * dy <= ArriveDistance * ArriveDistance) {
            arriveUpdate = update;
        }
    }

    // 대기열이 여러 update에 걸쳐 경로를 냈고, agent가 목표에 닿았다.
    CHECK(validUpdate == UpstreamValidUpdate);
    CHECK(arriveUpdate == UpstreamArriveUpdate);
}

} // namespace rocks::test::nav_crowd_upstream_tests_file
