// DetourCrowd Rocks.patch 1·2 시험이다(Docs/Design/Navigation 7.6·7.7절 NV7a2): sliced 검색의
// heuristic 배율·비용 상한, filter 칸(포인터·배율 짝), 단계 함수 분할, 대기·상태 갱신·통로
// 지정·통로 밖 접점, checkPathValidity의 다시 놓기. 값은 UE 식으로 손계산한다. Rocks.patch 6의
// 다시 묶기와 칸 바꿔 쓰기 취소(NV7b2b2b)도 여기서 본다.
#include "../Private/NavDetourFilter.h"
#include "../Private/NavFilterCosts.h"
#include "NavCrowdTestSupport.h"
#include "NavTestGeometry.h"

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaTable.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <float.h>
#include <string.h>

namespace rocks::test::nav_crowd_patch_tests_file {

using nav_crowd_test_support::CrossesGate;
using nav_crowd_test_support::CrowdHolder;
using nav_crowd_test_support::DefaultHeuristicScale;
using nav_crowd_test_support::GateAreas;
using nav_crowd_test_support::GateCorridor;
using nav_crowd_test_support::Project;
using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;
using nav_test_geometry::BuildIn;
using nav_test_geometry::PathQuery;
using nav_test_geometry::Succeeded;

namespace {

constexpr double CorridorHalfWidth = 300.0; // cm
constexpr double ShortLength = 4000.0;      // cm(기본 tile — 짧은 검색 20회로 끝나는 경로)
constexpr double LongLength = 30000.0;      // cm(작은 tile — 대기열이 여러 update에 걸쳐 찾는 경로)
constexpr float LongTileSize = MinNavTileSize; // cm
constexpr double StartX = 500.0;               // cm
constexpr double ShortTargetX = 3500.0;        // cm
constexpr double LongTargetX = 29500.0;        // cm
constexpr double FarX = 20000.0;               // cm(짧은 경로 통로 밖 점)
constexpr double OncomingY = 50.0;             // cm(마주 오는 agent 줄 — LaneY에서)
// 다각형 변·꼭짓점 위에 놓이지 않는 줄이다(y 0은 tile 다각형 변 위라 투영이 이웃 다각형으로 갈리고
// 직선 경로가 꼭짓점에 닿아 모퉁이가 생긴다).
constexpr double LaneY = -137.3;     // cm(시험 점의 줄)
constexpr double OffMeshY = 5000.0;  // cm(navmesh 밖 — agent 배치 범위 68 cm 밖)
constexpr double SideOffset = 100.0; // cm(옆 줄 — 두 반경 68 cm 넘게 떨어진다)
constexpr int MaxAgents = 4;
constexpr int SlotTestAgents = 20;
constexpr int FilterSlots = DT_CROWD_MAX_QUERY_FILTER_TYPE;
constexpr float AgentRadius = 34.0f;            // cm
constexpr float AgentHeight = 144.0f;           // cm
constexpr float AgentMaxSpeed = 600.0f;         // cm/s
constexpr float AgentMaxAcceleration = 2000.0f; // cm/s²
constexpr float CollisionQueryRadii = 12.0f;    // agent 반경 배수(upstream RecastDemo 값)
constexpr float PathOptimizationRadii = 30.0f;
constexpr float SeparationWeight = 2.0f;
constexpr float StepSeconds = 0.1f;
constexpr int CompareSteps = 40;
constexpr int MoveSteps = 5;
constexpr int WaitSteps = 10;
constexpr int MaxSteps = 3000;
// 확인 간격이다. 0.1초 update 다섯 번(0.5초)에 처음 넘는다(경계 값을 피한다).
constexpr float CheckInterval = 0.45f;
constexpr int InvalidSteps = 4;
constexpr double ArriveDistance = 10.0; // cm
constexpr float VelocityTolerance = 0.01f;
constexpr float PositionTolerance = 0.001f;
constexpr int SearchNodes = 4096;
constexpr int MaxPath = 1024;
constexpr int SliceIterations = 1000000;
constexpr float UnitHeuristicScale = 1.0f;
constexpr float OtherHeuristicScale = 2.0f;
// 배율 0.5·상한 20000이면 직선 복도(길이 L = 29000 cm)에서 이웃 합 g + 0.5(L − g)가 상한 안인 g ≤
// (20000 − 0.5L) / 0.5 = 11000 cm까지 찾는다 — 부분 경로 끝은 x ≈ 500 + 11000이다. 기본
// 배율(0.999)이면 시작 heuristic(약 28971)부터 상한을 넘어 이웃이 모두 잘린다.
constexpr float HalfHeuristicScale = 0.5f;
constexpr float PartialCostLimit = 20000.0f;
constexpr double ExpectedPartialX =
    StartX +
    (PartialCostLimit - HalfHeuristicScale * (LongTargetX - StartX)) / (1.0 - HalfHeuristicScale);
constexpr double PartialTolerance = 2.0 * LongTileSize; // cm(다각형 하나 넘게)
// Dijkstra에 가까운 배율이다. 시험 줄(LaneY)의 긴 복도는 기본 배율이면 첫 update(짧은 검색 20회 +
// 대기열 100회) 안에 끝나지만, 이 배율이면 복도 다각형을 거의 다 펼쳐 대기열이 여러 update에
// 걸친다.
constexpr float LowHeuristicScale = 0.01f;
// dtCrowd::init의 통로 상한이다(upstream m_maxPathResult) — 이 길이 이상은 setAgentCorridor가
// 거부한다.
constexpr int CorridorCapacity = 256;

// Detour 질의 객체를 범위 끝에서 푼다.
struct NavQueryHolder {
    dtNavMeshQuery* query = dtAllocNavMeshQuery();

    NavQueryHolder() noexcept = default;

    ~NavQueryHolder() {
        dtFreeNavMeshQuery(query);
    }

    NavQueryHolder(const NavQueryHolder&) = delete;
    NavQueryHolder& operator=(const NavQueryHolder&) = delete;
};

NavMesh Corridor(double length, float tileSize) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -CorridorHalfWidth, length, CorridorHalfWidth, 0.0);
    NavMeshGenerationSettings generation;
    generation.tileSize = tileSize;
    return BuildDefault(geometry,
                        Bounds(0.0, -CorridorHalfWidth, -100.0, length, CorridorHalfWidth, 400.0),
                        generation);
}

dtCrowdAgentParams AgentParams(unsigned short updateFlags) noexcept {
    dtCrowdAgentParams params = nav_crowd_test_support::DefaultAgentParams();
    params.radius = AgentRadius;
    params.height = AgentHeight;
    params.maxAcceleration = AgentMaxAcceleration;
    params.maxSpeed = AgentMaxSpeed;
    params.collisionQueryRange = AgentRadius * CollisionQueryRadii;
    params.pathOptimizationRange = AgentRadius * PathOptimizationRadii;
    params.separationWeight = SeparationWeight;
    params.updateFlags = updateFlags;
    return params;
}

// navmesh 기본 filter와 주어진 배율의 칸으로 agent를 넣고 목표를 건다. 실패하면 −1이다.
int AddScaledAgent(dtCrowd& crowd, const NavMesh::State& state, const Vec3d& from, const Vec3d& to,
                   unsigned short updateFlags, float heuristicScale) noexcept {
    dtPolyRef startRef = 0;
    dtPolyRef targetRef = 0;
    float start[3];
    float target[3];
    if (!Project(crowd, state, state.filter, from, &startRef, start) ||
        !Project(crowd, state, state.filter, to, &targetRef, target)) {
        return -1;
    }

    const dtCrowdAgentParams params = AgentParams(updateFlags);
    const int index = crowd.addAgent(start, &params, &state.filter, heuristicScale);
    if (index < 0 || !crowd.requestMoveTarget(index, targetRef, target)) {
        return -1;
    }

    return index;
}

// 기본 filter 칸(기본 배율)으로 agent를 넣고 목표를 건다. 실패하면 −1이다.
int AddMovingAgent(dtCrowd& crowd, const NavMesh::State& state, const Vec3d& from, const Vec3d& to,
                   unsigned short updateFlags) noexcept {
    return AddScaledAgent(crowd, state, from, to, updateFlags, DefaultHeuristicScale(state));
}

// update의 단계를 같은 차례로 부른다.
void RunSteps(dtCrowd& crowd, float dt) noexcept {
    crowd.updateStepPaths(dt, nullptr);
    crowd.updateStepProximityData(dt, nullptr);
    crowd.updateStepNextMovePoint(dt, nullptr);
    crowd.updateStepSteering(dt, nullptr);
    crowd.updateStepAvoidance(dt, nullptr);
    crowd.updateStepMove(dt, nullptr);
    crowd.updateStepCorridor(dt, nullptr);
    crowd.updateStepOffMeshAnim(dt, nullptr);
}

// 경로 단계만 돌려 목표가 VALID가 될 때까지 찾는다(agent는 움직이지 않는다). VALID가 된 경로 단계
// 번호(1부터)이고, 끝내 안 되면 −1이다.
int PlanUpdates(dtCrowd& crowd, int index) noexcept {
    for (int step = 1; step <= MaxSteps; ++step) {
        (void)crowd.cacheActiveAgents();
        crowd.updateStepPaths(StepSeconds, nullptr);
        if (crowd.getAgent(index)->targetState == DT_CROWDAGENT_TARGET_VALID) {
            return step;
        }
    }

    return -1;
}

// 다각형 꼭짓점의 평균이다(Rocks 좌표).
Vec3d PolyCenter(const NavMesh::State& state, dtPolyRef ref) noexcept {
    const dtMeshTile* tile = nullptr;
    const dtPoly* poly = nullptr;
    state.mesh->getTileAndPolyByRefUnsafe(ref, &tile, &poly);
    float center[3] = {0.0f, 0.0f, 0.0f};
    for (unsigned int v = 0; v < poly->vertCount; ++v) {
        const float* vertex = &tile->verts[poly->verts[v] * 3];
        for (int axis = 0; axis < 3; ++axis) {
            center[axis] += vertex[axis] / static_cast<float>(poly->vertCount);
        }
    }

    return navigation::FromRecastPoint(center, state.origin);
}

// navmesh에서 뺀 tile 데이터의 사본이다(RestoreTile이 navmesh로 넘긴다).
struct RemovedTile {
    unsigned char* data = nullptr;
    int size = 0;

    RemovedTile() noexcept = default;

    ~RemovedTile() {
        dtFree(data);
    }

    RemovedTile(const RemovedTile&) = delete;
    RemovedTile& operator=(const RemovedTile&) = delete;
};

// 다각형이 든 tile을 navmesh에서 뺀다(데이터는 사본으로 남긴다).
bool RemoveTileOf(dtNavMesh& mesh, dtPolyRef ref, RemovedTile& removed) noexcept {
    const dtMeshTile* tile = nullptr;
    const dtPoly* poly = nullptr;
    if (dtStatusFailed(mesh.getTileAndPolyByRef(ref, &tile, &poly))) {
        return false;
    }

    removed.data = static_cast<unsigned char*>(dtAlloc(tile->dataSize, DT_ALLOC_PERM));
    if (removed.data == nullptr) {
        return false;
    }

    memcpy(removed.data, tile->data, static_cast<usize>(tile->dataSize));
    removed.size = tile->dataSize;
    return dtStatusSucceed(mesh.removeTile(mesh.getTileRef(tile), nullptr, nullptr));
}

// 뺀 tile을 되돌린다(새 salt — 다각형 ref는 바뀐다).
bool RestoreTile(dtNavMesh& mesh, RemovedTile& removed) noexcept {
    if (dtStatusFailed(mesh.addTile(removed.data, removed.size, DT_TILE_FREE_DATA, 0, nullptr))) {
        return false;
    }

    removed.data = nullptr;
    return true;
}

bool SameCorridor(const dtCrowdAgent& agent, const Array<NavPolyRef>& corridor) noexcept {
    if (static_cast<usize>(agent.corridor.getPathCount()) != corridor.Size()) {
        return false;
    }

    return memcmp(agent.corridor.getPath(), corridor.Data(), corridor.Size() * sizeof(dtPolyRef)) ==
           0;
}

double HorizontalDistance(const float* a, const float* b) noexcept {
    const double dx = static_cast<double>(a[0]) - b[0];
    const double dz = static_cast<double>(a[2]) - b[2];
    return math::Sqrt(dx * dx + dz * dz);
}

} // namespace

TEST(NavCrowdPatch_StepsInUpdateOrderMatchUpdate) {
    const NavMesh navMesh = Corridor(ShortLength, DefaultNavTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);

    // 마주 오는 agent 둘(회피·분리 켬)을 update로 돌린 crowd와 단계 함수로 돌린 crowd가 같다.
    const unsigned short flags = DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_OBSTACLE_AVOIDANCE |
                                 DT_CROWD_SEPARATION | DT_CROWD_OPTIMIZE_VIS |
                                 DT_CROWD_OPTIMIZE_TOPO;
    const CrowdHolder whole;
    const CrowdHolder stepped;
    REQUIRE(whole.crowd != nullptr && stepped.crowd != nullptr);
    int indices[2][2];
    for (int c = 0; c < 2; ++c) {
        dtCrowd& crowd = c == 0 ? *whole.crowd : *stepped.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        indices[c][0] = AddMovingAgent(crowd, *state, Vec3d(StartX, LaneY, 0.0),
                                       Vec3d(ShortTargetX, LaneY, 0.0), flags);
        indices[c][1] = AddMovingAgent(crowd, *state, Vec3d(ShortTargetX, LaneY + OncomingY, 0.0),
                                       Vec3d(StartX, LaneY + OncomingY, 0.0), flags);
        REQUIRE(indices[c][0] >= 0 && indices[c][1] >= 0);
    }

    int mismatches = 0;
    for (int step = 0; step < CompareSteps; ++step) {
        whole.crowd->update(StepSeconds, nullptr);
        REQUIRE(stepped.crowd->cacheActiveAgents() == 2);
        RunSteps(*stepped.crowd, StepSeconds);
        for (int a = 0; a < 2; ++a) {
            const dtCrowdAgent* x = whole.crowd->getAgent(indices[0][a]);
            const dtCrowdAgent* y = stepped.crowd->getAgent(indices[1][a]);
            if (memcmp(x->npos, y->npos, sizeof(x->npos)) != 0 ||
                memcmp(x->vel, y->vel, sizeof(x->vel)) != 0 || x->targetState != y->targetState) {
                ++mismatches;
            }
        }
    }

    CHECK(mismatches == 0);
    // 실제로 움직였다(빈 비교가 아니다).
    float start[3];
    navigation::ToRecastPoint(Vec3d(StartX, LaneY, 0.0), state->origin, start);
    CHECK(HorizontalDistance(whole.crowd->getAgent(indices[0][0])->npos, start) >
          AgentMaxSpeed * StepSeconds);
}

TEST(NavCrowdPatch_ManagerOrderFirstTick) {
    const NavMesh navMesh = Corridor(ShortLength, DefaultNavTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index = AddMovingAgent(crowd, *state, Vec3d(StartX, LaneY, 0.0),
                                     Vec3d(ShortTargetX, LaneY, 0.0), 0);
    REQUIRE(index >= 0);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    float start[3];
    memcpy(start, agent->npos, sizeof(start));

    // UE 관리자 차례(7.1절 — 이동 단계 없이 속도까지).
    REQUIRE(crowd.cacheActiveAgents() == 1);
    crowd.updateStepCorridor(StepSeconds, nullptr);
    crowd.updateStepPaths(StepSeconds, nullptr);
    crowd.updateStepProximityData(StepSeconds, nullptr);
    crowd.updateStepNextMovePoint(StepSeconds, nullptr);
    crowd.updateStepSteering(StepSeconds, nullptr);
    crowd.updateStepAvoidance(StepSeconds, nullptr);

    // 짧은 검색이 끝나 경로가 바로 VALID이고, 직선 복도라 모퉁이는 끝점 하나다.
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_VALID);
    REQUIRE(agent->ncorners == 1);
    CHECK((agent->cornerFlags[0] & DT_STRAIGHTPATH_END) != 0);
    CHECK(HorizontalDistance(agent->cornerVerts, agent->targetPos) < PositionTolerance);
    // 이동 단계를 부르지 않아 위치·실제 속도는 그대로다.
    CHECK(HorizontalDistance(agent->npos, start) < PositionTolerance);
    CHECK(agent->vel[0] == 0.0f && agent->vel[1] == 0.0f && agent->vel[2] == 0.0f);
    // 원하는 속도 = 목표 쪽 단위 방향 × 최대 속력(끝까지 3000 cm > 감속 반경 68 cm). Rocks +X는
    // Recast −x다(Recast = (−X, Z, −Y)).
    CHECK(agent->desiredSpeed == AgentMaxSpeed);
    CHECK(math::Abs(agent->dvel[0] + AgentMaxSpeed) < VelocityTolerance);
    CHECK(agent->dvel[1] == 0.0f);
    CHECK(math::Abs(agent->dvel[2]) < VelocityTolerance);
    // 회피를 끄면 새 속도 = 원하는 속도다.
    CHECK(memcmp(agent->nvel, agent->dvel, sizeof(agent->dvel)) == 0);
}

TEST(NavCrowdPatch_SetAgentCorridorFollowsWithoutSearch) {
    NavMesh navMesh = Corridor(LongLength, LongTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));

    dtPolyRef startRef = 0;
    dtPolyRef targetRef = 0;
    float start[3];
    float target[3];
    REQUIRE(Project(crowd, *state, state->filter, Vec3d(StartX, LaneY, 0.0), &startRef, start));
    REQUIRE(
        Project(crowd, *state, state->filter, Vec3d(LongTargetX, LaneY, 0.0), &targetRef, target));
    const NavPathResult found =
        navMesh.FindPath(PathQuery(Vec3d(StartX, LaneY, 0.0), Vec3d(LongTargetX, LaneY, 0.0)));
    REQUIRE(Succeeded(found));
    const Array<NavPolyRef>& corridor = found.path.corridor;
    REQUIRE(corridor.Size() > 1);
    REQUIRE(corridor[0] == startRef);
    REQUIRE(corridor[corridor.Size() - 1] == targetRef);
    REQUIRE(corridor.Size() < static_cast<usize>(CorridorCapacity));
    const int count = static_cast<int>(corridor.Size());

    // 목표에 서려면 감속 표지가 필요하다(UE — 없으면 최대 속력으로 목표를 넘나든다, NV7a3b).
    const dtCrowdAgentParams params =
        AgentParams(DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_SLOWDOWN_AT_GOAL);
    const int index = crowd.addAgent(start, &params, &state->filter, DefaultHeuristicScale(*state));
    REQUIRE(index >= 0);
    // 이동 요청 전에는 거부한다.
    CHECK(!crowd.setAgentCorridor(index, corridor.Data(), count));
    REQUIRE(crowd.requestMoveTarget(index, targetRef, target));
    // 끝 다각형이 목표가 아니거나, 통로 상한 이상이거나, 빈 경로·범위 밖 index면 거부한다.
    CHECK(!crowd.setAgentCorridor(index, corridor.Data(), count - 1));
    dtPolyRef tooLong[CorridorCapacity];
    for (dtPolyRef& ref : tooLong) {
        ref = targetRef;
    }
    CHECK(!crowd.setAgentCorridor(index, tooLong, CorridorCapacity));
    CHECK(!crowd.setAgentCorridor(index, corridor.Data(), 0));
    CHECK(!crowd.setAgentCorridor(MaxAgents, corridor.Data(), count));

    REQUIRE(crowd.setAgentCorridor(index, corridor.Data(), count));
    const dtCrowdAgent* agent = crowd.getAgent(index);
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_VALID);
    CHECK(SameCorridor(*agent, corridor));
    // VALID 뒤에는 다시 지정하지 않는다.
    CHECK(!crowd.setAgentCorridor(index, corridor.Data(), count));

    // 대기열 없이(이 길이는 대기열이면 여러 update — NV7a1) 처음부터 VALID로 따라가 닿는다.
    int arriveStep = -1;
    int leftValid = 0;
    for (int step = 0; step < MaxSteps && arriveStep < 0; ++step) {
        crowd.update(StepSeconds, nullptr);
        if (agent->targetState != DT_CROWDAGENT_TARGET_VALID) {
            ++leftValid;
        }

        if (HorizontalDistance(agent->npos, target) <= ArriveDistance) {
            arriveStep = step;
        }
    }

    CHECK(leftValid == 0);
    CHECK(arriveStep >= 0);
}

TEST(NavCrowdPatch_WaitingAgentStandsUntilStateUpdate) {
    const NavMesh navMesh = Corridor(ShortLength, DefaultNavTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index = AddMovingAgent(crowd, *state, Vec3d(StartX, LaneY, 0.0),
                                     Vec3d(ShortTargetX, LaneY, 0.0), 0);
    REQUIRE(index >= 0);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    for (int step = 0; step < MoveSteps; ++step) {
        crowd.update(StepSeconds, nullptr);
    }

    REQUIRE(crowd.setAgentWaiting(index));
    REQUIRE(crowd.resetAgentVelocity(index));
    CHECK(agent->state == DT_CROWDAGENT_STATE_WAITING);
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    CHECK(memcmp(agent->vel, zero, sizeof(zero)) == 0);
    CHECK(memcmp(agent->nvel, zero, sizeof(zero)) == 0);
    CHECK(memcmp(agent->dvel, zero, sizeof(zero)) == 0);
    float held[3];
    memcpy(held, agent->npos, sizeof(held));

    // 대기 중에는 모든 단계가 건너뛴다.
    for (int step = 0; step < WaitSteps; ++step) {
        crowd.update(StepSeconds, nullptr);
    }

    CHECK(agent->state == DT_CROWDAGENT_STATE_WAITING);
    CHECK(memcmp(agent->npos, held, sizeof(held)) == 0);

    // 상태 갱신(다시 찾지 않음)으로 다시 걷는다.
    REQUIRE(crowd.updateAgentState(index, false));
    CHECK(agent->state == DT_CROWDAGENT_STATE_WALKING);
    crowd.update(StepSeconds, nullptr);
    CHECK(HorizontalDistance(agent->npos, held) > 0.0);
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_VALID);
}

TEST(NavCrowdPatch_InvalidAgentPlacedBackAfterCheckInterval) {
    const NavMesh navMesh = Corridor(ShortLength, DefaultNavTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    crowd.setAgentCheckInterval(CheckInterval);

    dtPolyRef startRef = 0;
    dtPolyRef targetRef = 0;
    float start[3];
    float target[3];
    REQUIRE(Project(crowd, *state, state->filter, Vec3d(StartX, LaneY, 0.0), &startRef, start));
    REQUIRE(
        Project(crowd, *state, state->filter, Vec3d(ShortTargetX, LaneY, 0.0), &targetRef, target));

    // navmesh 밖에 넣으면 INVALID다. 그 뒤 위치를 navmesh 위로 옮겨 둔다.
    float off[3];
    navigation::ToRecastPoint(Vec3d(StartX, OffMeshY, 0.0), state->origin, off);
    const dtCrowdAgentParams params = AgentParams(0);
    const int index = crowd.addAgent(off, &params, &state->filter, DefaultHeuristicScale(*state));
    REQUIRE(index >= 0);
    dtCrowdAgent* agent = crowd.getEditableAgent(index);
    REQUIRE(agent->state == DT_CROWDAGENT_STATE_INVALID);
    REQUIRE(crowd.requestMoveTarget(index, targetRef, target));
    memcpy(agent->npos, start, sizeof(start));

    // 시계가 간격(0.45초)을 넘는 다섯 번째 update(0.5초)에 다시 놓고 같은 update에 경로를 찾는다.
    for (int step = 0; step < InvalidSteps; ++step) {
        crowd.update(StepSeconds, nullptr);
        CHECK(agent->state == DT_CROWDAGENT_STATE_INVALID);
    }

    crowd.update(StepSeconds, nullptr);
    CHECK(agent->state == DT_CROWDAGENT_STATE_WALKING);
    CHECK(agent->corridor.getFirstPoly() == startRef);
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_VALID);

    // 다시 찾기 상태 갱신은 INVALID·시계 = 간격이라 다음 update에 바로 다시 놓는다.
    REQUIRE(crowd.updateAgentState(index, true));
    CHECK(agent->state == DT_CROWDAGENT_STATE_INVALID);
    CHECK(agent->targetReplanTime == CheckInterval);
    crowd.update(StepSeconds, nullptr);
    CHECK(agent->state == DT_CROWDAGENT_STATE_WALKING);
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_VALID);
}

TEST(NavCrowdPatch_FilterSlotKeepsDerivedFilterCosts) {
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = GateCorridor(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const Vec3d from(StartX, LaneY, 0.0);
    const Vec3d to(LongTargetX, LaneY, 0.0);
    const NavPathResult found = navMesh.FindPath(PathQuery(from, to));
    REQUIRE(Succeeded(found));
    REQUIRE(found.path.corridor.Size() < static_cast<usize>(CorridorCapacity));
    // filter는 crowd보다 오래 산다(먼저 선언).
    const dtQueryFilter plain;

    // 동기 FindPath(navmesh 기본 filter)는 Gate를 돌아간다(전제).
    REQUIRE(!CrossesGate(*state, found.path.corridor.Data(),
                         static_cast<int>(found.path.corridor.Size())));

    // 그 filter(Gate 진입 비용 — 가상 getCost에만 있다)를 칸에 쥔 crowd가 경로 대기열로 찾은 통로도
    // Gate를 돌아간다. 통로는 짧은 검색의 앞부분에 대기열 결과를 이어 붙인 것이라 FindPath 통로와
    // 다각형 단위로 같지는 않다(upstream·UE 같음).
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index = AddMovingAgent(crowd, *state, from, to, 0);
    REQUIRE(index >= 0);
    // 같은 시작·끝 다각형에서 찾는다(전제).
    REQUIRE(crowd.getAgent(index)->corridor.getFirstPoly() == found.path.corridor[0]);
    REQUIRE(crowd.getAgent(index)->targetRef ==
            found.path.corridor[found.path.corridor.Size() - 1]);
    // 짧은 검색으로 끝나지 않고 대기열에 넘어간다(대기열의 filter 전달을 본다).
    REQUIRE(crowd.cacheActiveAgents() == 1);
    crowd.updateStepPaths(StepSeconds, nullptr);
    CHECK(crowd.getAgent(index)->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    REQUIRE(PlanUpdates(crowd, index) > 0);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    CHECK(!agent->partial);
    CHECK(agent->corridor.getLastPoly() == agent->targetRef);
    CHECK(!CrossesGate(*state, agent->corridor.getPath(), agent->corridor.getPathCount()));

    // 대조: 진입 비용이 없는 기본 Detour filter는 띠를 가로지른다.
    const CrowdHolder plainHolder;
    REQUIRE(plainHolder.crowd != nullptr);
    dtCrowd& plainCrowd = *plainHolder.crowd;
    REQUIRE(plainCrowd.init(MaxAgents, AgentRadius, state->mesh));
    dtPolyRef startRef = 0;
    dtPolyRef targetRef = 0;
    float start[3];
    float target[3];
    REQUIRE(Project(plainCrowd, *state, plain, from, &startRef, start));
    REQUIRE(Project(plainCrowd, *state, plain, to, &targetRef, target));
    const dtCrowdAgentParams params = AgentParams(0);
    const int plainIndex =
        plainCrowd.addAgent(start, &params, &plain, state->generation.heuristicScale);
    REQUIRE(plainIndex >= 0);
    REQUIRE(plainCrowd.requestMoveTarget(plainIndex, targetRef, target));
    REQUIRE(PlanUpdates(plainCrowd, plainIndex) > 0);
    const dtCrowdAgent* plainAgent = plainCrowd.getAgent(plainIndex);
    CHECK(plainAgent->corridor.getLastPoly() == targetRef);
    CHECK(CrossesGate(*state, plainAgent->corridor.getPath(), plainAgent->corridor.getPathCount()));
}

TEST(NavCrowdPatch_FilterSlotsShareAndFill) {
    const NavMesh navMesh = Corridor(ShortLength, DefaultNavTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    // filter는 crowd보다 오래 산다(먼저 선언).
    const dtQueryFilter filters[FilterSlots + 1];
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(SlotTestAgents, AgentRadius, state->mesh));
    dtPolyRef ref = 0;
    float at[3];
    REQUIRE(Project(crowd, *state, state->filter, Vec3d(StartX, LaneY, 0.0), &ref, at));
    const dtCrowdAgentParams params = AgentParams(0);

    // filter 없음·배율 0은 넣지 않는다.
    CHECK(crowd.addAgent(at, &params, nullptr, UnitHeuristicScale) == -1);
    CHECK(crowd.addAgent(at, &params, &state->filter, 0.0f) == -1);

    int indices[FilterSlots];
    for (int i = 0; i < FilterSlots; ++i) {
        indices[i] = crowd.addAgent(at, &params, &filters[i], UnitHeuristicScale);
        REQUIRE(indices[i] >= 0);
        CHECK(crowd.getAgent(indices[i])->params.queryFilterType == i);
        CHECK(crowd.getFilter(i) == &filters[i]);
    }

    // 칸이 가득 차면 새 filter(또는 같은 filter의 다른 배율)는 거부하고, 같은 짝은 칸을 나눠 쓴다.
    CHECK(crowd.addAgent(at, &params, &filters[FilterSlots], UnitHeuristicScale) == -1);
    CHECK(crowd.addAgent(at, &params, &filters[3], OtherHeuristicScale) == -1);
    const int shared = crowd.addAgent(at, &params, &filters[3], UnitHeuristicScale);
    REQUIRE(shared >= 0);
    CHECK(crowd.getAgent(shared)->params.queryFilterType == 3);

    // 매개변수를 바꿔도 칸은 crowd가 정한 그대로다(UE는 0으로 덮는다 — 7.8절).
    dtCrowdAgentParams other = params;
    other.queryFilterType = 9;
    crowd.updateAgentParameters(indices[5], &other);
    CHECK(crowd.getAgent(indices[5])->params.queryFilterType == 5);

    // agent 0만 쓰는 칸 0은 그 agent의 새 filter로 바뀐다.
    REQUIRE(crowd.updateAgentFilter(indices[0], &filters[FilterSlots], UnitHeuristicScale));
    CHECK(crowd.getAgent(indices[0])->params.queryFilterType == 0);
    CHECK(crowd.getFilter(0) == &filters[FilterSlots]);
    // 칸을 다른 agent와 나눠 쓰면 다른 agent가 쓰는 칸뿐이라 거부한다(칸 그대로).
    CHECK(!crowd.updateAgentFilter(shared, &state->filter, UnitHeuristicScale));
    CHECK(crowd.getAgent(shared)->params.queryFilterType == 3);
}

TEST(NavCrowdPatch_RejectsOutOfRangeIndex) {
    const NavMesh navMesh = Corridor(ShortLength, DefaultNavTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index = AddMovingAgent(crowd, *state, Vec3d(StartX, LaneY, 0.0),
                                     Vec3d(ShortTargetX, LaneY, 0.0), 0);
    REQUIRE(index >= 0);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    const float velocity[3] = {1.0f, 0.0f, 0.0f};
    const dtPolyRef path[1] = {agent->targetRef};

    const int outside[2] = {-1, MaxAgents};
    for (const int bad : outside) {
        CHECK(crowd.getAgent(bad) == nullptr);
        CHECK(!crowd.requestMoveTarget(bad, agent->targetRef, agent->targetPos));
        CHECK(!crowd.requestMoveVelocity(bad, velocity));
        CHECK(!crowd.resetMoveTarget(bad));
        CHECK(!crowd.setAgentCorridor(bad, path, 1));
        CHECK(!crowd.setAgentWaiting(bad));
        CHECK(!crowd.setAgentBackOnLink(bad));
        CHECK(!crowd.resetAgentVelocity(bad));
        CHECK(!crowd.updateAgentState(bad, false));
        CHECK(!crowd.updateAgentFilter(bad, &state->filter, UnitHeuristicScale));
        CHECK(!crowd.isOutsideCorridor(bad));
    }

    // off-mesh 연결을 지나는 중이 아니면 link로 되돌리지 않는다.
    CHECK(!crowd.setAgentBackOnLink(index));
}

TEST(NavCrowdPatch_IsOutsideCorridor) {
    const NavMesh navMesh = Corridor(LongLength, LongTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index = AddMovingAgent(crowd, *state, Vec3d(StartX, LaneY, 0.0),
                                     Vec3d(ShortTargetX, LaneY, 0.0), 0);
    REQUIRE(index >= 0);
    REQUIRE(PlanUpdates(crowd, index) > 0);
    CHECK(!crowd.isOutsideCorridor(index));

    // 통로에서 먼 다각형 위로 옮기면 통로 밖이다.
    dtPolyRef farRef = 0;
    float far[3];
    REQUIRE(Project(crowd, *state, state->filter, Vec3d(FarX, LaneY, 0.0), &farRef, far));
    dtCrowdAgent* agent = crowd.getEditableAgent(index);
    memcpy(agent->npos, far, sizeof(far));
    CHECK(crowd.isOutsideCorridor(index));
    // 걷는 중이 아니면 거짓이다.
    REQUIRE(crowd.setAgentWaiting(index));
    CHECK(!crowd.isOutsideCorridor(index));
}

TEST(NavCrowdPatch_SlicedSearchUsesScaleAndCostLimit) {
    const NavMesh navMesh = Corridor(LongLength, LongTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const NavQueryHolder holder;
    REQUIRE(holder.query != nullptr);
    dtNavMeshQuery& query = *holder.query;
    REQUIRE(dtStatusSucceed(query.init(state->mesh, SearchNodes)));

    const float extent[3] = {nav_crowd_test_support::QueryExtentHorizontal,
                             nav_crowd_test_support::QueryExtentVertical,
                             nav_crowd_test_support::QueryExtentHorizontal};
    float from[3];
    float to[3];
    navigation::ToRecastPoint(Vec3d(StartX, LaneY, 0.0), state->origin, from);
    navigation::ToRecastPoint(Vec3d(LongTargetX, LaneY, 0.0), state->origin, to);
    dtPolyRef startRef = 0;
    dtPolyRef endRef = 0;
    float start[3];
    float end[3];
    REQUIRE(dtStatusSucceed(query.findNearestPoly(from, extent, &state->filter, &startRef, start)));
    REQUIRE(dtStatusSucceed(query.findNearestPoly(to, extent, &state->filter, &endRef, end)));
    const float scale = DefaultHeuristicScale(*state);
    dtPathQueue queue;
    REQUIRE(queue.init(MaxPath, SearchNodes, state->mesh));

    // sliced 검색과 경로 대기열은 같은 배율·상한의 findPath 겹쳐 쓰기와 같은 통로를 낸다. 경우:
    // 상한 없음(통로 전체), 배율 0.5·상한 20000(여러 다각형 부분 경로), 기본 배율·같은 상한(시작
    // 다각형뿐).
    struct SearchCase {
        float scale;
        float limit;
    };
    const SearchCase cases[3] = {{HalfHeuristicScale, FLT_MAX},
                                 {HalfHeuristicScale, PartialCostLimit},
                                 {scale, PartialCostLimit}};
    int counts[3] = {0, 0, 0};
    dtPolyRef lasts[3] = {0, 0, 0};
    for (int c = 0; c < 3; ++c) {
        const SearchCase& search = cases[c];
        dtPolyRef whole[MaxPath];
        int wholeCount = 0;
        const dtStatus direct =
            query.findPath(startRef, endRef, start, end, search.scale, search.limit, &state->filter,
                           whole, &wholeCount, MaxPath, nullptr);
        REQUIRE(dtStatusSucceed(direct));
        REQUIRE(dtStatusInProgress(query.initSlicedFindPath(
            startRef, endRef, start, end, search.scale, search.limit, &state->filter)));
        (void)query.updateSlicedFindPath(SliceIterations, nullptr);
        dtPolyRef sliced[MaxPath];
        int slicedCount = 0;
        const dtStatus finished = query.finalizeSlicedFindPath(sliced, &slicedCount, MaxPath);
        REQUIRE(dtStatusSucceed(finished));
        CHECK(slicedCount == wholeCount);
        CHECK(memcmp(sliced, whole, sizeof(dtPolyRef) * static_cast<usize>(wholeCount)) == 0);
        const bool limited = search.limit != FLT_MAX;
        CHECK(dtStatusDetail(finished, DT_PARTIAL_RESULT) == limited);
        CHECK(dtStatusDetail(direct, DT_PARTIAL_RESULT) == limited);

        const dtPathQueueRef request =
            queue.request(startRef, endRef, start, end, search.scale, search.limit, &state->filter);
        REQUIRE(request != DT_PATHQ_INVALID);
        queue.update(SliceIterations);
        REQUIRE(dtStatusSucceed(queue.getRequestStatus(request)));
        dtPolyRef queued[MaxPath];
        int queuedCount = 0;
        const dtStatus taken = queue.getPathResult(request, queued, &queuedCount, MaxPath);
        CHECK(queuedCount == wholeCount);
        CHECK(memcmp(queued, whole, sizeof(dtPolyRef) * static_cast<usize>(wholeCount)) == 0);
        CHECK(dtStatusDetail(taken, DT_PARTIAL_RESULT) == limited);
        counts[c] = slicedCount;
        lasts[c] = sliced[slicedCount - 1];
    }

    CHECK(lasts[0] == endRef);
    // 배율 0.5면 상한 안에서 x ≈ 11500까지 가고, 기본 배율이면 시작 다각형에 머문다(배율이 상한
    // 판정에 쓰인다).
    CHECK(counts[1] > 1);
    CHECK(math::Abs(PolyCenter(*state, lasts[1]).x - ExpectedPartialX) < PartialTolerance);
    CHECK(counts[2] == 1);
    CHECK(lasts[2] == startRef);

    // 배율은 양수, 상한은 음수가 아니어야 한다(NaN 거부).
    const float nan = platform::PlatformMath::QuietNaN<float>();
    CHECK(dtStatusDetail(
        query.initSlicedFindPath(startRef, endRef, start, end, 0.0f, FLT_MAX, &state->filter),
        DT_INVALID_PARAM));
    CHECK(dtStatusDetail(
        query.initSlicedFindPath(startRef, endRef, start, end, nan, FLT_MAX, &state->filter),
        DT_INVALID_PARAM));
    CHECK(dtStatusDetail(
        query.initSlicedFindPath(startRef, endRef, start, end, scale, -1.0f, &state->filter),
        DT_INVALID_PARAM));
}

TEST(NavCrowdPatch_AgentScaleReachesSearch) {
    const NavMesh navMesh = Corridor(LongLength, LongTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);

    // 칸 배율이 짧은 검색·대기열에 닿는다: 기본 배율이면 첫 update에 끝나고, Dijkstra에 가까운
    // 배율이면 대기열이 여러 update에 걸친다. 통로는 둘 다 목표까지다.
    const float scales[2] = {DefaultHeuristicScale(*state), LowHeuristicScale};
    int updates[2] = {-1, -1};
    for (int s = 0; s < 2; ++s) {
        const CrowdHolder holder;
        REQUIRE(holder.crowd != nullptr);
        dtCrowd& crowd = *holder.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        const int index = AddScaledAgent(crowd, *state, Vec3d(StartX, LaneY, 0.0),
                                         Vec3d(LongTargetX, LaneY, 0.0), 0, scales[s]);
        REQUIRE(index >= 0);
        updates[s] = PlanUpdates(crowd, index);
        REQUIRE(updates[s] > 0);
        const dtCrowdAgent* agent = crowd.getAgent(index);
        CHECK(!agent->partial);
        CHECK(agent->corridor.getLastPoly() == agent->targetRef);
    }

    CHECK(updates[0] == 1);
    CHECK(updates[1] > 1);
}

TEST(NavCrowdPatch_QueuedSearchCancelledWithAgentOrFilter) {
    const NavMesh navMesh = Corridor(LongLength, LongTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    // filter는 crowd보다 오래 산다(먼저 선언).
    const dtQueryFilter other;
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const dtPathQueue* queue = crowd.getPathQueue();
    // 작은 배율이라 검색마다 대기열이 여러 update에 걸친다.
    const int index = AddScaledAgent(crowd, *state, Vec3d(StartX, LaneY, 0.0),
                                     Vec3d(LongTargetX, LaneY, 0.0), 0, LowHeuristicScale);
    REQUIRE(index >= 0);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    crowd.update(StepSeconds, nullptr);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    const dtPathQueueRef first = agent->targetPathqRef;
    REQUIRE(dtStatusInProgress(queue->getRequestStatus(first)));

    // 같은 filter·배율이면 요청을 그대로 둔다.
    REQUIRE(crowd.updateAgentFilter(index, &state->filter, LowHeuristicScale));
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    CHECK(agent->targetPathqRef == first);
    CHECK(dtStatusInProgress(queue->getRequestStatus(first)));

    // 다른 filter면 대기열 요청을 취소하고 새 filter로 다시 줄 선다(앞 filter를 풀어도 된다).
    REQUIRE(crowd.updateAgentFilter(index, &other, LowHeuristicScale));
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_QUEUE);
    CHECK(agent->targetPathqRef == DT_PATHQ_INVALID);
    CHECK(dtStatusFailed(queue->getRequestStatus(first)));
    crowd.update(StepSeconds, nullptr);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    const dtPathQueueRef second = agent->targetPathqRef;
    REQUIRE(second != first);
    REQUIRE(dtStatusInProgress(queue->getRequestStatus(second)));

    // 새 이동 요청도 앞 요청을 취소한다.
    REQUIRE(crowd.requestMoveTarget(index, agent->targetRef, agent->targetPos));
    CHECK(dtStatusFailed(queue->getRequestStatus(second)));
    crowd.update(StepSeconds, nullptr);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    const dtPathQueueRef third = agent->targetPathqRef;
    REQUIRE(dtStatusInProgress(queue->getRequestStatus(third)));

    // agent를 빼도 취소한다(활성 agent가 없어 update가 대기열을 돌리지 않아도 남지 않는다).
    crowd.removeAgent(index);
    CHECK(dtStatusFailed(queue->getRequestStatus(third)));
}

TEST(NavCrowdPatch_LostNavMeshRestartsCheckTimer) {
    const NavMesh navMesh = Corridor(ShortLength, DefaultNavTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    crowd.setAgentCheckInterval(CheckInterval);
    const int index = AddMovingAgent(crowd, *state, Vec3d(StartX, LaneY, 0.0),
                                     Vec3d(ShortTargetX, LaneY, 0.0), 0);
    REQUIRE(index >= 0);
    // 서 있게 해(최대 속력 0) tile 안쪽에 머물며 시계만 간격 넘게 쌓는다.
    dtCrowdAgentParams still = AgentParams(0);
    still.maxSpeed = 0.0f;
    crowd.updateAgentParameters(index, &still);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    for (int step = 0; step < WaitSteps; ++step) {
        crowd.update(StepSeconds, nullptr);
    }

    REQUIRE(agent->state == DT_CROWDAGENT_STATE_WALKING);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_VALID);
    REQUIRE(agent->targetReplanTime > CheckInterval);

    // 서 있는 tile을 빼면 navmesh를 잃고 시계는 0부터 다시 센다(upstream은 그대로 둔다).
    RemovedTile removed;
    REQUIRE(RemoveTileOf(*state->mesh, agent->corridor.getFirstPoly(), removed));
    crowd.update(StepSeconds, nullptr);
    CHECK(agent->state == DT_CROWDAGENT_STATE_INVALID);
    CHECK(agent->targetReplanTime == 0.0f);

    // tile을 되돌리면 시계가 간격을 넘는 다섯 번째 update에 다시 놓는다(시계를 남겼다면 첫 update).
    REQUIRE(RestoreTile(*state->mesh, removed));
    for (int step = 0; step < InvalidSteps; ++step) {
        crowd.update(StepSeconds, nullptr);
        CHECK(agent->state == DT_CROWDAGENT_STATE_INVALID);
    }

    crowd.update(StepSeconds, nullptr);
    CHECK(agent->state == DT_CROWDAGENT_STATE_WALKING);
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_VALID);
}

TEST(NavCrowdPatch_AgentWithoutTargetSkipsLocationCheck) {
    const NavMesh navMesh = Corridor(ShortLength, DefaultNavTileSize);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));

    // 목표 없음·속도 요청·목표 이동 agent를 같은 tile에 둔다(서로 부딪치지 않는 간격).
    const double lanes[3] = {LaneY, LaneY + SideOffset, LaneY - SideOffset};
    int indices[3];
    dtPolyRef refs[3];
    for (int a = 0; a < 3; ++a) {
        float at[3];
        REQUIRE(Project(crowd, *state, state->filter, Vec3d(StartX, lanes[a], 0.0), &refs[a], at));
        const dtCrowdAgentParams params = AgentParams(0);
        indices[a] = crowd.addAgent(at, &params, &state->filter, DefaultHeuristicScale(*state));
        REQUIRE(indices[a] >= 0);
    }

    const float zero[3] = {0.0f, 0.0f, 0.0f};
    REQUIRE(crowd.requestMoveVelocity(indices[1], zero));
    dtPolyRef targetRef = 0;
    float target[3];
    REQUIRE(
        Project(crowd, *state, state->filter, Vec3d(ShortTargetX, LaneY, 0.0), &targetRef, target));
    REQUIRE(crowd.requestMoveTarget(indices[2], targetRef, target));
    crowd.update(StepSeconds, nullptr);
    REQUIRE(crowd.getAgent(indices[2])->targetState == DT_CROWDAGENT_TARGET_VALID);

    RemovedTile removed;
    REQUIRE(RemoveTileOf(*state->mesh, refs[0], removed));
    for (int a = 0; a < 3; ++a) {
        REQUIRE(!crowd.getNavMeshQuery()->isValidPolyRef(
            crowd.getAgent(indices[a])->corridor.getFirstPoly(), &state->filter));
    }

    // 목표 없음·속도 요청은 위치 확인 전에 건너뛰어 사라진 다각형으로 걷는다(UE — 7.8절 주의). 목표
    // 이동 agent는 navmesh를 잃는다.
    crowd.update(StepSeconds, nullptr);
    CHECK(crowd.getAgent(indices[0])->state == DT_CROWDAGENT_STATE_WALKING);
    CHECK(crowd.getAgent(indices[1])->state == DT_CROWDAGENT_STATE_WALKING);
    CHECK(crowd.getAgent(indices[2])->state == DT_CROWDAGENT_STATE_INVALID);
}

TEST(NavCrowdPatch_RebindRequeuesSearch) {
    // rebindNavMesh(7.6절 NV7b2b2b — Rocks.patch 6): 찾는 중 agent는 대기로 되돌아가 새 navmesh로
    // 다시 찾고(대기열 handle은 되돌리지 않는다), VALID agent는 그대로다. 같은 배치로 지은 다른
    // navmesh는 다각형 ref가 같다(자리 키우기가 salt를 옮기는 것과 같은 조건).
    const NavMesh navMesh = Corridor(LongLength, LongTileSize);
    const NavMesh grown = Corridor(LongLength, LongTileSize);
    REQUIRE(navMesh.IsValid() && grown.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    const NavMesh::State* grownState = NavMeshInternal::StateOf(grown);
    REQUIRE(state != nullptr && grownState != nullptr);

    // init 전 crowd는 다시 묶지 못한다.
    const CrowdHolder unready;
    REQUIRE(unready.crowd != nullptr);
    CHECK(!unready.crowd->rebindNavMesh(grownState->mesh));

    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const dtPathQueue* queue = crowd.getPathQueue();
    const int searching = AddScaledAgent(crowd, *state, Vec3d(StartX, LaneY, 0.0),
                                         Vec3d(LongTargetX, LaneY, 0.0), 0, LowHeuristicScale);
    const int settled =
        AddMovingAgent(crowd, *state, Vec3d(StartX, LaneY + SideOffset, 0.0),
                       Vec3d(StartX + LongTileSize * 2.0, LaneY + SideOffset, 0.0), 0);
    REQUIRE(searching >= 0 && settled >= 0);
    REQUIRE(crowd.cacheActiveAgents() == 2);
    crowd.updateStepPaths(StepSeconds, nullptr);
    const dtCrowdAgent* agent = crowd.getAgent(searching);
    const dtCrowdAgent* valid = crowd.getAgent(settled);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    REQUIRE(valid->targetState == DT_CROWDAGENT_TARGET_VALID);
    const dtPathQueueRef first = agent->targetPathqRef;
    REQUIRE(dtStatusInProgress(queue->getRequestStatus(first)));
    const int validCount = valid->corridor.getPathCount();
    dtPolyRef validPath[CorridorCapacity];
    memcpy(validPath, valid->corridor.getPath(), sizeof(dtPolyRef) * validCount);

    // null navmesh는 거짓이고 아무것도 바꾸지 않는다.
    CHECK(!crowd.rebindNavMesh(nullptr));
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    CHECK(agent->targetPathqRef == first);
    CHECK(dtStatusInProgress(queue->getRequestStatus(first)));
    CHECK(crowd.getNavMeshQuery()->getAttachedNavMesh() == state->mesh);

    REQUIRE(crowd.rebindNavMesh(grownState->mesh));
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_QUEUE);
    CHECK(agent->targetPathqRef == DT_PATHQ_INVALID);
    CHECK(dtStatusFailed(queue->getRequestStatus(first)));
    CHECK(crowd.getNavMeshQuery()->getAttachedNavMesh() == grownState->mesh);
    CHECK(queue->getNavQuery()->getAttachedNavMesh() == grownState->mesh);
    CHECK(valid->targetState == DT_CROWDAGENT_TARGET_VALID);
    CHECK(valid->corridor.getPathCount() == validCount);
    CHECK(memcmp(valid->corridor.getPath(), validPath, sizeof(dtPolyRef) * validCount) == 0);

    // 다음 update가 다시 줄 세운다(새 handle — 낡은 ref와 겹치지 않는다).
    REQUIRE(crowd.cacheActiveAgents() == 2);
    crowd.updateStepPaths(StepSeconds, nullptr);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    const dtPathQueueRef second = agent->targetPathqRef;
    // handle은 계속 오른다(rebind가 되돌리면 1부터 다시 줘 낡은 ref와 겹칠 수 있다).
    CHECK(second > first);
    CHECK(dtStatusInProgress(queue->getRequestStatus(second)));
    REQUIRE(PlanUpdates(crowd, searching) > 0);
    CHECK(!agent->partial);
    CHECK(agent->corridor.getLastPoly() == agent->targetRef);
}

TEST(NavCrowdPatch_ReusedOwnSlotCancelsQueuedSearch) {
    // 관리자 칸 바꿔 쓰기 차례(7.6절 NV7b2b1 — releaseFilter → 같은 사본에 새 비용 →
    // updateAgentFilter) 는 혼자 쓰던 칸을 같은 번호로 다시 받고, 옛 비용으로 찾던 대기열 요청을
    // 취소해 새 비용으로 다시 찾는다(7.6절 NV7b2b2b).
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = GateCorridor(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    // 칸 사본은 crowd보다 오래 산다(먼저 선언). 옛 비용은 Gate 진입·이동 비용이 기본 area와 같다
    // (Gate를 가로지른다), 새 비용은 Gate를 지나지 않는다.
    navigation::NavFilterCosts open = state->filter.Costs();
    open.SetTravelCost(nav_crowd_test_support::Gate, 1.0f);
    open.SetEnteringCost(nav_crowd_test_support::Gate, 0.0f);
    navigation::NavFilterCosts closed = state->filter.Costs();
    closed.Exclude(nav_crowd_test_support::Gate);
    navigation::NavDetourFilter slotCopy;
    slotCopy.Assign(open);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    dtPolyRef startRef = 0;
    dtPolyRef targetRef = 0;
    float start[3];
    float target[3];
    REQUIRE(Project(crowd, *state, slotCopy, Vec3d(StartX, LaneY, 0.0), &startRef, start));
    REQUIRE(Project(crowd, *state, slotCopy, Vec3d(LongTargetX, LaneY, 0.0), &targetRef, target));
    const dtCrowdAgentParams params = AgentParams(0);
    // 작은 배율이라 검색마다 대기열이 여러 update에 걸친다(Gate가 싸면 기본 배율은 첫 update에
    // 끝난다).
    const int index = crowd.addAgent(start, &params, &slotCopy, LowHeuristicScale);
    REQUIRE(index >= 0);
    const int slot = crowd.getAgent(index)->params.queryFilterType;
    REQUIRE(crowd.getFilter(slot) == &slotCopy);
    REQUIRE(crowd.requestMoveTarget(index, targetRef, target));
    const dtPathQueue* queue = crowd.getPathQueue();
    REQUIRE(crowd.cacheActiveAgents() == 1);
    crowd.updateStepPaths(StepSeconds, nullptr);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    const dtPathQueueRef first = agent->targetPathqRef;
    REQUIRE(dtStatusInProgress(queue->getRequestStatus(first)));

    // 옛 비용으로 끝까지 찾으면 Gate를 가로지른다(대조 — 같은 crowd 다른 agent 없이 앞 단계로
    // 본다).
    REQUIRE(PlanUpdates(crowd, index) > 0);
    REQUIRE(CrossesGate(*state, agent->corridor.getPath(), agent->corridor.getPathCount()));
    REQUIRE(crowd.requestMoveTarget(index, targetRef, target));
    REQUIRE(crowd.cacheActiveAgents() == 1);
    crowd.updateStepPaths(StepSeconds, nullptr);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_PATH);
    const dtPathQueueRef second = agent->targetPathqRef;
    REQUIRE(dtStatusInProgress(queue->getRequestStatus(second)));

    crowd.releaseFilter(slot);
    slotCopy.Assign(closed);
    REQUIRE(crowd.updateAgentFilter(index, &slotCopy, LowHeuristicScale));
    CHECK(agent->params.queryFilterType == slot);
    CHECK(crowd.getFilter(slot) == &slotCopy);
    CHECK(agent->targetState == DT_CROWDAGENT_TARGET_WAITING_FOR_QUEUE);
    CHECK(agent->targetPathqRef == DT_PATHQ_INVALID);
    CHECK(dtStatusFailed(queue->getRequestStatus(second)));
    REQUIRE(PlanUpdates(crowd, index) > 0);
    CHECK(agent->corridor.getLastPoly() == agent->targetRef);
    CHECK(!CrossesGate(*state, agent->corridor.getPath(), agent->corridor.getPathCount()));
}

} // namespace rocks::test::nav_crowd_patch_tests_file
