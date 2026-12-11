// upstream DetourCrowd 반입 시험이다(Docs/Design/Navigation 7.6·7.7절 NV7a1): Rocks가 지은 navmesh
// 위에서 patch 없는 dtCrowd가 돈다(DT_POLYREF64·가상 filter·Detour 할당 hook 아래에서). 바닥 위
// agent 하나가 requestMoveTarget으로 목표에 닿고, 긴 경로는 첫 Tick의 짧은 검색으로 끝나지 않아
// 경로 대기열(sliced)이 여러 Tick에 걸쳐 찾는다.
#include "../Private/NavCoordinates.h"
#include "../Private/NavMeshState.h"
#include "NavTestGeometry.h"

#include <Navigation/NavMeshGenerationSettings.h>

#include <DetourCrowd.h>

namespace rocks::test::nav_crowd_upstream_tests_file {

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
// crowd 질의의 투영 범위다(cm — Recast 반 크기).
constexpr float QueryExtentHorizontal = 50.0f;
constexpr float QueryExtentVertical = 250.0f;
// dtCrowd::init이 정하는 통로 경로 상한이다(upstream m_maxPathResult). 이보다 짧아야 잘린 경로가
// 아니다.
constexpr int UpstreamMaxPathResult = 256;
// 경로가 이 번째 update보다 늦게 완성돼야 대기열이 여러 update에 걸쳐 찾은 것이다(첫 update는 짧은
// 검색과 대기열 갱신 한 번, 두 번째는 대기열 갱신 한 번).
constexpr int MinValidUpdate = 3;

NavMesh LongCorridor() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -CorridorHalfWidth, CorridorLength, CorridorHalfWidth, 0.0);
    NavMeshGenerationSettings generation;
    generation.tileSize = CorridorTileSize;
    return BuildDefault(
        geometry, Bounds(0.0, -CorridorHalfWidth, -100.0, CorridorLength, CorridorHalfWidth, 400.0),
        generation);
}

// dtCrowd를 범위 끝에서 푼다.
struct CrowdHolder {
    dtCrowd* crowd = nullptr;

    CrowdHolder() noexcept : crowd(dtAllocCrowd()) {
    }

    ~CrowdHolder() {
        dtFreeCrowd(crowd);
    }

    CrowdHolder(const CrowdHolder&) = delete;
    CrowdHolder& operator=(const CrowdHolder&) = delete;
};

// 점을 navmesh에 투영한다(Recast 좌표).
bool Project(const dtCrowd& crowd, const float* point, dtPolyRef* ref, float* nearest) noexcept {
    const float extent[3] = {QueryExtentHorizontal, QueryExtentVertical, QueryExtentHorizontal};
    const dtStatus status =
        crowd.getNavMeshQuery()->findNearestPoly(point, extent, crowd.getFilter(0), ref, nearest);
    return dtStatusSucceed(status) && *ref != 0;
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

    float start[3];
    float target[3];
    navigation::ToRecastPoint(Vec3d(StartX, 0.0, 0.0), state->origin, start);
    navigation::ToRecastPoint(Vec3d(TargetX, 0.0, 0.0), state->origin, target);
    dtPolyRef startRef = 0;
    dtPolyRef targetRef = 0;
    float startOnMesh[3];
    float targetOnMesh[3];
    REQUIRE(Project(crowd, start, &startRef, startOnMesh));
    REQUIRE(Project(crowd, target, &targetRef, targetOnMesh));

    dtCrowdAgentParams params{};
    params.radius = AgentRadius;
    params.height = AgentHeight;
    params.maxAcceleration = AgentMaxAcceleration;
    params.maxSpeed = AgentMaxSpeed;
    params.collisionQueryRange = AgentRadius * CollisionQueryRadii;
    params.pathOptimizationRange = AgentRadius * PathOptimizationRadii;
    params.updateFlags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OPTIMIZE_VIS | DT_CROWD_OPTIMIZE_TOPO;
    const int index = crowd.addAgent(startOnMesh, &params);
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
    CHECK(validUpdate >= MinValidUpdate);
    CHECK(arriveUpdate > validUpdate);
}

} // namespace rocks::test::nav_crowd_upstream_tests_file
