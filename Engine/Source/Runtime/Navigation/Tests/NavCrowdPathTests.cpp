// DetourCrowd Rocks.patch 4 시험이다(Docs/Design/Navigation 7.6·7.7절 NV7a3b): 통로의 UE 모퉁이
// offset· 이른 도착·가시 목표 거리·off-mesh 남기기, crowd의 가시 최적화 조건·단일 area 가시·감속
// 표지·분리 거름· 실패한 이동 뒤 위치·off-mesh 속도. 값은 UE 식으로 손계산한다.
#include "NavCrowdTestSupport.h"
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavOffMeshLink.h>

#include <DetourCommon.h>
#include <float.h>
#include <math.h>

namespace rocks::test::nav_crowd_path_tests_file {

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

constexpr float AgentRadius = 34.0f;             // cm
constexpr float AgentHeight = 144.0f;            // cm
constexpr float AgentMaxSpeed = 600.0f;          // cm/s
constexpr float AgentMaxAcceleration = 8000.0f;  // cm/s²(한 Tick에 원하는 속도에 닿는다)
constexpr float CollisionQueryRange = 408.0f;    // cm(반경 × 12)
constexpr float PathOptimizationRange = 1020.0f; // cm(반경 × 30)
constexpr float SeparationWeight = 2.0f;
constexpr float StepSeconds = 0.1f;
constexpr int MaxAgents = 4;
constexpr int MaxCorners = DT_CROWDAGENT_MAX_CORNERS;
constexpr int CorridorCapacity = 256;
constexpr int SearchNodes = 2048;
constexpr int MaxSteps = 400;
constexpr float ValueTolerance = 0.01f;
constexpr float LargeTileSize =
    3000.0f;                   // cm(장면 전체가 tile 하나 — 모퉁이 offset은 같은 tile 포털만)
constexpr double LaneY = 13.7; // cm(다각형 변 위를 피한다)

// L 장면: 가로 다리 x 0–1000(y ±100)와 세로 다리 x 800–1000(y 100–900). 시작에서 세로 다리 끝으로
// 가면 안쪽 모퉁이에서 꺾인다.
constexpr double LegHalfWidth = 100.0;        // cm
constexpr double LegLength = 1000.0;          // cm
constexpr double UpLegMinX = 800.0;           // cm
constexpr double UpLegMaxY = 900.0;           // cm
constexpr double LStartX = 100.0;             // cm
constexpr double LTargetX = 900.0;            // cm
constexpr double LTargetY = 700.0;            // cm
constexpr float OffsetDistance = AgentRadius; // cm(배수 1)
constexpr float OffsetPortalFraction = 0.75f;
constexpr float FarRange = 5000.0f; // cm(가시 광선 — 세로 다리 벽까지 닿는 길이)

// 계단 장면: 왼쪽 바닥 x 0–1000(y ±100)과 오른쪽 바닥 x 1000–2000(y −50–250). 시작 (100, 13.7)에서
// (1900, 200)으로 가면 안쪽 모퉁이 (1034, 66) 하나에서 조금 꺾인다(두 구간 dot2D ≈ 0.995 > 0.8).
constexpr double StepLength = 1000.0;                    // cm
constexpr double StepLowerMinY = -50.0;                  // cm
constexpr double StepUpperMaxY = 250.0;                  // cm
constexpr double StepTargetX = 1900.0;                   // cm
constexpr double StepTargetY = 200.0;                    // cm
constexpr float EarlyReachDistance = AgentRadius * 4.0f; // cm(반경 × 4)
constexpr float NearCornerDistance = 100.0f;             // cm(이른 도착 거리 136 안)
// 경계 선분을 모으지 않는 충돌 질의 범위다(cm — Gate 복도 벽은 agent에서 120 cm 넘게 떨어져 있다).
constexpr float NoSegmentQueryRange = 10.0f;
constexpr float CappedOffsetDistance = 100000.0f; // cm(포털 길이 × 0.75 상한에 걸린다)
constexpr float SegmentAngleThreshold = 0.8f;

// off-mesh 장면: 같은 높이 바닥 둘(x 0–1000, 1300–2300) 사이를 link가 잇는다.
constexpr double GapStartX = 1300.0;    // cm
constexpr double GapEndX = 2300.0;      // cm
constexpr double LinkStartX = 950.0;    // cm
constexpr double LinkEndX = 1350.0;     // cm
constexpr double LinkAgentX = 500.0;    // cm
constexpr double LinkTargetX = 2000.0;  // cm
constexpr double ArriveDistance = 10.0; // cm

// 곧은 경로: tile 경계(2000)를 넘어 통로 다각형이 둘 이상이다.
constexpr double StraightStartX = 1300.0;  // cm
constexpr double StraightTargetX = 2300.0; // cm

// 지그재그 통로(작은 tile 300 cm, 바닥 x 0–1200·y ±300): 아래 줄 A에서 위 줄로 올라가 오른쪽으로 간
// 뒤 다시 내려와 Gate 칸(아래 줄 x 900–1200)의 E로 간다. 모퉁이는 (300, 0), (600, 0), E 셋이다.
// A에서 모퉁이 1까지는 아래 줄(기본 area)로 보이고, E까지는 Gate를 지난다.
constexpr double ZigzagLength = 1200.0;   // cm
constexpr double ZigzagHalfWidth = 300.0; // cm
constexpr double ZigzagGateMinX = 900.0;  // cm
constexpr double ZigzagLowY = -150.0;     // cm
constexpr double ZigzagHighY = 150.0;     // cm
constexpr double ZigzagStartX = 150.0;    // cm
constexpr double ZigzagDownX = 750.0;     // cm
constexpr double ZigzagTargetX = 1050.0;  // cm

// 분리: 앞 100 cm·옆 20 cm 이웃.
constexpr double SeparationAgentX = 1000.0; // cm
constexpr double NeighbourAhead = 100.0;    // cm
constexpr double NeighbourSide = 20.0;      // cm
constexpr double FarTargetX = 3000.0;       // cm
constexpr float NoBendFilter = -1.0e9f;     // 어떤 이웃도 꺾지 않는 분리 거름

// 감속: 목표 30 cm 앞(감속 반경 68 안).
constexpr double SlowdownGap = 30.0; // cm
constexpr float SlowdownRadius = AgentRadius * 2.0f;

// Gate 지름길: Gate 앞 300 cm에서 Gate 뒤 300 cm로(거리 1000 cm — 경로 최적화 범위 1020 안이라
// 광선이 목표 다각형까지 닿는다).
constexpr double GateAgentX = 13700.0;  // cm
constexpr double GateTargetX = 14700.0; // cm
constexpr double GateLaneY = -137.3;    // cm(Gate가 덮는 아래 반쪽)
// 이른 도착 배선: Gate 앞 1000 cm에서 Gate 뒤 1100 cm로(모퉁이 (14000, 0)까지 두 구간 dot2D ≈
// 0.99).
constexpr double EarlyGateStartX = 13000.0;  // cm
constexpr double EarlyGateTargetX = 15500.0; // cm

struct NavQueryHolder {
    dtNavMeshQuery* query = dtAllocNavMeshQuery();

    NavQueryHolder() noexcept = default;

    ~NavQueryHolder() {
        dtFreeNavMeshQuery(query);
    }

    NavQueryHolder(const NavQueryHolder&) = delete;
    NavQueryHolder& operator=(const NavQueryHolder&) = delete;
};

NavMesh LScene() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -LegHalfWidth, LegLength, LegHalfWidth, 0.0);
    (void)AddFloor(geometry, UpLegMinX, LegHalfWidth, LegLength, UpLegMaxY, 0.0);
    NavMeshGenerationSettings generation;
    generation.tileSize = LargeTileSize;
    return BuildDefault(geometry, Bounds(0.0, -LegHalfWidth, -100.0, LegLength, UpLegMaxY, 400.0),
                        generation);
}

NavMesh StepScene() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -LegHalfWidth, StepLength, LegHalfWidth, 0.0);
    (void)AddFloor(geometry, StepLength, StepLowerMinY, 2.0 * StepLength, StepUpperMaxY, 0.0);
    NavMeshGenerationSettings generation;
    generation.tileSize = LargeTileSize;
    return BuildDefault(geometry,
                        Bounds(0.0, -LegHalfWidth, -100.0, 2.0 * StepLength, StepUpperMaxY, 400.0),
                        generation);
}

NavMesh WideCorridor(double length) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -300.0, length, 300.0, 0.0);
    return BuildDefault(geometry, Bounds(0.0, -300.0, -100.0, length, 300.0, 400.0));
}

NavMesh LinkScene() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -LegHalfWidth, LegLength, LegHalfWidth, 0.0);
    (void)AddFloor(geometry, GapStartX, -LegHalfWidth, GapEndX, LegHalfWidth, 0.0);
    NavOffMeshLink link;
    link.start = Vec3d(LinkStartX, LaneY, 0.0);
    link.end = Vec3d(LinkEndX, LaneY, 0.0);
    (void)geometry.AddLink(link);
    return BuildDefault(
        geometry, Bounds(-100.0, -LegHalfWidth, -100.0, GapEndX + 100.0, LegHalfWidth, 400.0));
}

NavMesh ZigzagScene(const NavAreaTable& table) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -ZigzagHalfWidth, ZigzagLength, ZigzagHalfWidth, 0.0);
    (void)geometry.AddBoxModifier(
        Box<double>(Vec3d(ZigzagGateMinX, -ZigzagHalfWidth - 100.0, -50.0),
                    Vec3d(ZigzagLength + 100.0, 0.0, 50.0)),
        Transform(), nav_crowd_test_support::Gate);
    NavMeshGenerationSettings generation;
    generation.tileSize = nav_crowd_test_support::GateTileSize;
    Result<NavMesh> built = BuildIn(
        geometry, Bounds(0.0, -ZigzagHalfWidth, -100.0, ZigzagLength, ZigzagHalfWidth, 400.0),
        NavAgentSettings{}, generation, table);
    if (!built) {
        return NavMesh();
    }

    return Move(built.Value());
}

// 점들을 차례로 잇는 경로의 통로를 이어 붙인다(이음 다각형은 한 번). 실패하면 0이다.
int JoinedCorridor(NavMesh& navMesh, const Vec3d* points, int count, dtPolyRef* out,
                   int capacity) noexcept {
    int size = 0;
    for (int leg = 0; leg + 1 < count; ++leg) {
        const NavPathResult found = navMesh.FindPath(PathQuery(points[leg], points[leg + 1]));
        if (!Succeeded(found) || found.partial) {
            return 0;
        }

        for (usize i = 0; i < found.path.corridor.Size(); ++i) {
            const dtPolyRef ref = found.path.corridor[i];
            if (size > 0 && out[size - 1] == ref) {
                continue;
            }

            if (size >= capacity) {
                return 0;
            }

            out[size++] = ref;
        }
    }

    return size;
}

dtCrowdAgentParams AgentParams(unsigned short updateFlags) noexcept {
    dtCrowdAgentParams params = nav_crowd_test_support::DefaultAgentParams();
    params.radius = AgentRadius;
    params.height = AgentHeight;
    params.maxAcceleration = AgentMaxAcceleration;
    params.maxSpeed = AgentMaxSpeed;
    params.collisionQueryRange = CollisionQueryRange;
    params.pathOptimizationRange = PathOptimizationRange;
    params.separationWeight = SeparationWeight;
    params.updateFlags = updateFlags;
    return params;
}

int AddAgentWith(dtCrowd& crowd, const NavMesh::State& state, const Vec3d& at,
                 const dtCrowdAgentParams& params) noexcept {
    dtPolyRef ref = 0;
    float point[3];
    if (!Project(crowd, state, state.filter, at, &ref, point)) {
        return -1;
    }

    return crowd.addAgent(point, &params, &state.filter, DefaultHeuristicScale(state));
}

int AddAgentAt(dtCrowd& crowd, const NavMesh::State& state, const Vec3d& at,
               unsigned short updateFlags) noexcept {
    return AddAgentWith(crowd, state, at, AgentParams(updateFlags));
}

bool RequestTarget(dtCrowd& crowd, const NavMesh::State& state, int index,
                   const Vec3d& to) noexcept {
    dtPolyRef ref = 0;
    float point[3];
    return Project(crowd, state, state.filter, to, &ref, point) &&
           crowd.requestMoveTarget(index, ref, point);
}

// 통로를 FindPath 결과로 채운다(위치는 시작점).
bool LoadCorridor(dtPathCorridor& corridor, NavMesh& navMesh, const NavMesh::State& state,
                  const Vec3d& from, const Vec3d& to, float* start, float* target) noexcept {
    const NavPathResult found = navMesh.FindPath(PathQuery(from, to));
    if (!Succeeded(found) || found.partial || found.path.corridor.Size() >= CorridorCapacity) {
        return false;
    }

    navigation::ToRecastPoint(found.path.points[0].location, state.origin, start);
    navigation::ToRecastPoint(found.path.points[found.path.points.Size() - 1].location,
                              state.origin, target);
    corridor.reset(found.path.corridor[0], start);
    corridor.setCorridor(target, found.path.corridor.Data(),
                         static_cast<int>(found.path.corridor.Size()));
    return true;
}

bool Near(float actual, double expected) noexcept {
    return math::Abs(static_cast<double>(actual) - expected) < ValueTolerance;
}

bool SamePoint(const float* a, const float* b) noexcept {
    return Near(a[0], b[0]) && Near(a[1], b[1]) && Near(a[2], b[2]);
}

bool HasOffMeshPoly(const NavMesh::State& state, const dtPathCorridor& corridor) noexcept {
    for (int i = 0; i < corridor.getPathCount(); ++i) {
        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        state.mesh->getTileAndPolyByRefUnsafe(corridor.getPath()[i], &tile, &poly);
        if (poly->getType() == DT_POLYTYPE_OFFMESH_CONNECTION) {
            return true;
        }
    }

    return false;
}

// UE 관리자 차례(7.1절)의 한 Tick이다. off-mesh를 지나는 agent는 스스로 속도로 움직인다(UE 이동
// component).
void ManagerTick(dtCrowd& crowd, int index) noexcept {
    dtCrowdAgent* agent = crowd.getEditableAgent(index);
    if (agent->state == DT_CROWDAGENT_STATE_OFFMESH) {
        dtVmad(agent->npos, agent->npos, agent->vel, StepSeconds);
    }

    (void)crowd.cacheActiveAgents();
    crowd.updateStepCorridor(StepSeconds, nullptr);
    crowd.updateStepPaths(StepSeconds, nullptr);
    crowd.updateStepProximityData(StepSeconds, nullptr);
    crowd.updateStepNextMovePoint(StepSeconds, nullptr);
    crowd.updateStepSteering(StepSeconds, nullptr);
    crowd.updateStepAvoidance(StepSeconds, nullptr);
    crowd.updateStepMove(StepSeconds, nullptr);
    crowd.updateStepOffMeshVelocity(StepSeconds, nullptr);
}

// 경로를 찾고 모퉁이를 구한다(첫 Tick의 앞 단계들).
void PlanAndFindCorners(dtCrowd& crowd, dtCrowdAgentDebugInfo* debug) noexcept {
    (void)crowd.cacheActiveAgents();
    crowd.updateStepPaths(StepSeconds, nullptr);
    crowd.updateStepProximityData(StepSeconds, nullptr);
    crowd.updateStepNextMovePoint(StepSeconds, debug);
}

} // namespace

TEST(NavCrowdPath_CornerOffsetAlongPortal) {
    // 끝이 아닌 모퉁이는 앞 다각형과의 포털(같은 tile)을 따라 다른 끝 쪽으로 min(offset, 0.75 L)
    // 옮긴다.
    NavMesh navMesh = LScene();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(holder.query != nullptr);
    REQUIRE(dtStatusSucceed(holder.query->init(state->mesh, SearchNodes)));
    dtPathCorridor corridor;
    REQUIRE(corridor.init(CorridorCapacity));
    float start[3];
    float target[3];
    REQUIRE(LoadCorridor(corridor, navMesh, *state, Vec3d(LStartX, LaneY, 0.0),
                         Vec3d(LTargetX, LTargetY, 0.0), start, target));

    float plain[MaxCorners * 3];
    unsigned char plainFlags[MaxCorners];
    dtPolyRef plainPolys[MaxCorners];
    const int plainCount = corridor.findCorners(plain, plainFlags, plainPolys, MaxCorners,
                                                holder.query, &state->filter, 0.0f, 0.0f, false);
    float offset[MaxCorners * 3];
    unsigned char offsetFlags[MaxCorners];
    dtPolyRef offsetPolys[MaxCorners];
    const int offsetCount =
        corridor.findCorners(offset, offsetFlags, offsetPolys, MaxCorners, holder.query,
                             &state->filter, OffsetDistance, 0.0f, false);
    float capped[MaxCorners * 3];
    unsigned char cappedFlags[MaxCorners];
    dtPolyRef cappedPolys[MaxCorners];
    const int cappedCount =
        corridor.findCorners(capped, cappedFlags, cappedPolys, MaxCorners, holder.query,
                             &state->filter, CappedOffsetDistance, 0.0f, false);
    REQUIRE(plainCount >= 2);
    REQUIRE(offsetCount == plainCount);
    REQUIRE(cappedCount == plainCount);

    int moved = 0;
    for (int i = 0; i < plainCount - 1; ++i) {
        int from = 0;
        while (from < corridor.getPathCount() && corridor.getPath()[from] != plainPolys[i]) {
            ++from;
        }

        REQUIRE(from > 0);
        REQUIRE(from < corridor.getPathCount());
        float left[3];
        float right[3];
        unsigned char fromType = 0;
        unsigned char toType = 0;
        REQUIRE(dtStatusSucceed(holder.query->getPortalPoints(corridor.getPath()[from - 1],
                                                              corridor.getPath()[from], left, right,
                                                              fromType, toType)));
        const float* corner = &plain[i * 3];
        const float* other = dtVequal(corner, left) ? right : left;
        const float length = dtVdist(left, right);
        const float step = dtMin(OffsetDistance, length * OffsetPortalFraction) / length;
        float expected[3];
        float dir[3];
        dtVsub(dir, other, corner);
        dtVmad(expected, corner, dir, step);
        CHECK(SamePoint(&offset[i * 3], expected));
        // 아주 큰 offset은 포털 길이 × 0.75에서 멈춘다.
        float cappedExpected[3];
        dtVmad(cappedExpected, corner, dir, OffsetPortalFraction);
        CHECK(SamePoint(&capped[i * 3], cappedExpected));
        moved += dtVdist(&offset[i * 3], corner) > ValueTolerance ? 1 : 0;
    }

    // 안쪽 모퉁이가 실제로 옮겨졌고, 끝 모퉁이는 그대로다.
    CHECK(moved > 0);
    CHECK(SamePoint(&offset[(plainCount - 1) * 3], &plain[(plainCount - 1) * 3]));
}

TEST(NavCrowdPath_EarlyReachSkipsToRememberedCorner) {
    NavMesh navMesh = StepScene();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(holder.query != nullptr);
    REQUIRE(dtStatusSucceed(holder.query->init(state->mesh, SearchNodes)));
    float corners[MaxCorners * 3];
    unsigned char flags[MaxCorners];
    dtPolyRef polys[MaxCorners];

    const bool allows[2] = {true, false};
    for (const bool allow : allows) {
        dtPathCorridor corridor;
        REQUIRE(corridor.init(CorridorCapacity));
        float start[3];
        float target[3];
        REQUIRE(LoadCorridor(corridor, navMesh, *state, Vec3d(LStartX, LaneY, 0.0),
                             Vec3d(StepTargetX, StepTargetY, 0.0), start, target));
        CHECK(!corridor.getEarlyReachTest());
        corridor.setEarlyReachTest(true);

        // 첫 호출: 모퉁이 하나 + 끝. 두 구간이 거의 곧아 둘째 모퉁이(끝)를 기억한다.
        REQUIRE(corridor.findCorners(corners, flags, polys, MaxCorners, holder.query,
                                     &state->filter, 0.0f, EarlyReachDistance, allow) == 2);
        CHECK(corridor.getSegmentAngle() > SegmentAngleThreshold);
        CHECK(!corridor.hasNextFixedCorner());
        CHECK(SamePoint(corridor.getNextFixedCorner(), &corners[3]));
        float corner[3];
        dtVcopy(corner, corners);

        // 모퉁이 100 cm 앞(이른 도착 거리 136 안)으로 옮기면 다음 호출에서 건너뛸 준비를 한다.
        float toCorner[3];
        dtVsub(toCorner, corner, corridor.getPos());
        toCorner[1] = 0.0f;
        dtVnormalize(toCorner);
        float near[3];
        dtVmad(near, corner, toCorner, -NearCornerDistance);
        REQUIRE(corridor.movePosition(near, holder.query, &state->filter));
        REQUIRE(corridor.findCorners(corners, flags, polys, MaxCorners, holder.query,
                                     &state->filter, 0.0f, EarlyReachDistance, allow) == 2);
        CHECK(corridor.hasNextFixedCorner() == allow);

        // 다음 호출: 경계 선분이 없을 때(allow)만 기억한 모퉁이(끝)로 건너뛴다.
        const int count = corridor.findCorners(corners, flags, polys, MaxCorners, holder.query,
                                               &state->filter, 0.0f, EarlyReachDistance, allow);
        if (allow) {
            REQUIRE(count == 1);
            CHECK((flags[0] & DT_STRAIGHTPATH_END) != 0);
        } else {
            REQUIRE(count == 2);
            CHECK(SamePoint(corners, corner));
        }

        // setCorridor·reset은 기억만 지우고 켜짐은 둔다(UE).
        corridor.setCorridor(target, corridor.getPath(), corridor.getPathCount());
        CHECK(corridor.getEarlyReachTest());
        CHECK(!corridor.hasNextFixedCorner());
        CHECK(corridor.findCorners(corners, flags, polys, MaxCorners, holder.query, &state->filter,
                                   0.0f, EarlyReachDistance, allow) == 2);
        CHECK(corridor.hasNextFixedCorner() == allow);
        corridor.reset(corridor.getFirstPoly(), corridor.getPos());
        CHECK(corridor.getEarlyReachTest());
        CHECK(!corridor.hasNextFixedCorner());
    }
}

TEST(NavCrowdPath_EarlyReachOnlyForSetAgentCorridor) {
    NavMesh navMesh = StepScene();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const NavPathResult found = navMesh.FindPath(
        PathQuery(Vec3d(LStartX, LaneY, 0.0), Vec3d(StepTargetX, StepTargetY, 0.0)));
    REQUIRE(Succeeded(found));
    const int count = static_cast<int>(found.path.corridor.Size());

    const bool options[2] = {true, false};
    for (const bool option : options) {
        const CrowdHolder holder;
        REQUIRE(holder.crowd != nullptr);
        dtCrowd& crowd = *holder.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        crowd.setEarlyReachTestOptimization(option);
        const int byCorridor = AddAgentAt(crowd, *state, Vec3d(LStartX, LaneY, 0.0), 0);
        const int bySearch = AddAgentAt(crowd, *state, Vec3d(LStartX, LaneY, 0.0), 0);
        REQUIRE(byCorridor >= 0 && bySearch >= 0);
        const Vec3d goal(StepTargetX, StepTargetY, 0.0);
        REQUIRE(RequestTarget(crowd, *state, byCorridor, goal));
        REQUIRE(RequestTarget(crowd, *state, bySearch, goal));
        REQUIRE(crowd.setAgentCorridor(byCorridor, found.path.corridor.Data(), count));
        PlanAndFindCorners(crowd, nullptr);
        REQUIRE(crowd.getAgent(bySearch)->targetState == DT_CROWDAGENT_TARGET_VALID);
        CHECK(crowd.getAgent(byCorridor)->corridor.getEarlyReachTest() == option);

        // 같은 slot에 새로 넣은 agent는 앞 agent의 켜짐을 물려받지 않는다(UE는 남는다).
        crowd.removeAgent(byCorridor);
        REQUIRE(AddAgentAt(crowd, *state, Vec3d(LStartX, LaneY, 0.0), 0) == byCorridor);
        CHECK(!crowd.getAgent(byCorridor)->corridor.getEarlyReachTest());
    }
}

TEST(NavCrowdPath_EarlyReachNeedsStraightSegments) {
    // L 모퉁이는 두 구간이 거의 직각이라(dot2D < 0.8) 모퉁이 가까이에서도 건너뛰지 않는다.
    NavMesh navMesh = LScene();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(holder.query != nullptr);
    REQUIRE(dtStatusSucceed(holder.query->init(state->mesh, SearchNodes)));
    dtPathCorridor corridor;
    REQUIRE(corridor.init(CorridorCapacity));
    float start[3];
    float target[3];
    REQUIRE(LoadCorridor(corridor, navMesh, *state, Vec3d(LStartX, LaneY, 0.0),
                         Vec3d(LTargetX, LTargetY, 0.0), start, target));
    corridor.setEarlyReachTest(true);
    float corners[MaxCorners * 3];
    unsigned char flags[MaxCorners];
    dtPolyRef polys[MaxCorners];
    const int count = corridor.findCorners(corners, flags, polys, MaxCorners, holder.query,
                                           &state->filter, 0.0f, EarlyReachDistance, true);
    REQUIRE(count >= 2);
    CHECK(corridor.getSegmentAngle() < SegmentAngleThreshold);
    float corner[3];
    dtVcopy(corner, corners);
    float toCorner[3];
    dtVsub(toCorner, corner, corridor.getPos());
    toCorner[1] = 0.0f;
    dtVnormalize(toCorner);
    float near[3];
    dtVmad(near, corner, toCorner, -NearCornerDistance);
    REQUIRE(corridor.movePosition(near, holder.query, &state->filter));
    for (int call = 0; call < 2; ++call) {
        REQUIRE(corridor.findCorners(corners, flags, polys, MaxCorners, holder.query,
                                     &state->filter, 0.0f, EarlyReachDistance, true) == count);
        CHECK(!corridor.hasNextFixedCorner());
        CHECK(SamePoint(corners, corner));
    }
}

TEST(NavCrowdPath_EarlyReachInCrowdNeedsNoSegments) {
    // crowd 배선: 이른 도착 거리는 반경 × 4(136)이고 경계 선분이 없을 때만 허용된다. Gate를 위로
    // 돌아가는 모퉁이(Gate 다각형 꼭짓점 — 벽에서 266 cm)는 두 구간이 거의 곧다. 충돌 질의 범위가
    // 짧으면(선분 0) 모퉁이 136 안에 처음 들어온 Tick에 건너뛸 준비를 하고, 범위가 넓으면(벽 선분)
    // 끝까지 하지 않는다. offset 배수 0으로 모퉁이를 꼭짓점에 둔다.
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = GateCorridor(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const Vec3d from(EarlyGateStartX, GateLaneY, 0.0);
    const Vec3d to(EarlyGateTargetX, GateLaneY, 0.0);
    const NavPathResult found = navMesh.FindPath(PathQuery(from, to));
    REQUIRE(Succeeded(found));
    REQUIRE(found.path.corridor.Size() < static_cast<usize>(CorridorCapacity));
    REQUIRE(!CrossesGate(*state, found.path.corridor.Data(),
                         static_cast<int>(found.path.corridor.Size())));
    const int count = static_cast<int>(found.path.corridor.Size());
    const float ranges[2] = {NoSegmentQueryRange, CollisionQueryRange};
    for (const float range : ranges) {
        const CrowdHolder holder;
        REQUIRE(holder.crowd != nullptr);
        dtCrowd& crowd = *holder.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        crowd.setEarlyReachTestOptimization(true);
        REQUIRE(crowd.setPathOffsetRadiusMultiplier(0.0f));
        dtCrowdAgentParams params = AgentParams(DT_CROWD_SLOWDOWN_AT_GOAL);
        params.collisionQueryRange = range;
        const int index = AddAgentWith(crowd, *state, from, params);
        REQUIRE(index >= 0);
        REQUIRE(RequestTarget(crowd, *state, index, to));
        REQUIRE(crowd.setAgentCorridor(index, found.path.corridor.Data(), count));
        const dtCrowdAgent* agent = crowd.getAgent(index);

        // 각 Tick의 모퉁이는 그 Tick 통로 위치에서 구한 것이다(이동은 다음 Tick 통로 단계에 반영).
        float previousDistance = FLT_MAX;
        float firstDistance = -1.0f;
        float beforeDistance = -1.0f;
        int segmentTicks = 0;
        for (int step = 0; step < MaxSteps && firstDistance < 0.0f; ++step) {
            ManagerTick(crowd, index);
            if (agent->ncorners < 2) {
                break;
            }

            segmentTicks += agent->boundary.getSegmentCount() > 0 ? 1 : 0;
            const float distance = dtVdist(agent->corridor.getPos(), agent->cornerVerts);
            if (agent->corridor.hasNextFixedCorner()) {
                firstDistance = distance;
                beforeDistance = previousDistance;
            }

            previousDistance = distance;
        }

        if (range == NoSegmentQueryRange) {
            CHECK(segmentTicks == 0);
            REQUIRE(firstDistance >= 0.0f);
            CHECK(firstDistance < EarlyReachDistance);
            CHECK(beforeDistance >= EarlyReachDistance);
        } else {
            CHECK(segmentTicks > 0);
            CHECK(firstDistance < 0.0f);
        }
    }
}

TEST(NavCrowdPath_VisibilityGoalStopsPastNext) {
    // 가시 목표는 next 0.01 뒤까지다(UE). L 모퉁이 너머로 범위까지 늘이면(upstream) 세로 다리 벽에
    // 막히지만, 모퉁이 바로 뒤까지는 보인다.
    NavMesh navMesh = LScene();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(holder.query != nullptr);
    REQUIRE(dtStatusSucceed(holder.query->init(state->mesh, SearchNodes)));
    dtPathCorridor corridor;
    REQUIRE(corridor.init(CorridorCapacity));
    float start[3];
    float target[3];
    REQUIRE(LoadCorridor(corridor, navMesh, *state, Vec3d(LStartX, LaneY, 0.0),
                         Vec3d(LTargetX, LTargetY, 0.0), start, target));
    float corners[MaxCorners * 3];
    unsigned char flags[MaxCorners];
    dtPolyRef polys[MaxCorners];
    REQUIRE(corridor.findCorners(corners, flags, polys, MaxCorners, holder.query, &state->filter,
                                 0.0f, 0.0f, false) >= 2);

    // 전제: 모퉁이 너머 범위 끝까지의 광선은 벽에 막힌다(upstream 목표).
    float delta[3];
    dtVsub(delta, corners, start);
    const float dist = dtVdist2D(start, corners);
    float farGoal[3];
    dtVmad(farGoal, start, delta, FarRange / dist);
    float hit = 0.0f;
    float normal[3];
    dtPolyRef visited[32];
    int visitedCount = 0;
    REQUIRE(dtStatusSucceed(holder.query->raycast(corridor.getFirstPoly(), start, farGoal,
                                                  &state->filter, &hit, normal, visited,
                                                  &visitedCount, 32)));
    REQUIRE(hit < 0.99f);

    CHECK(corridor.optimizePathVisibility(corners, FarRange, holder.query, &state->filter));
    // 0.01 안의 next는 참이다.
    CHECK(
        corridor.optimizePathVisibility(corridor.getPos(), FarRange, holder.query, &state->filter));
}

TEST(NavCrowdPath_VisibilityFromLastCornerAndSingleArea) {
    // Gate를 돌아가는 통로(Gate 진입 비용 filter로 찾음, 모퉁이 셋)를 setAgentCorridor로 준다. 가시
    // 최적화는 마지막 모퉁이(목표)부터 본다: agent filter의 광선은 Gate(비용만 있고 통과)를 지나
    // 지름길을 내고, 단일 area 가시면 광선이 첫 다각형 area(기본)만 지나 Gate에 막힌다. MULTI는
    // 모퉁이 1까지 내려가지만(Gate 뒤라 막힘) 모퉁이 0은 보지 않는다 — 모퉁이 0은 단일 area로도
    // 보인다.
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = GateCorridor(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const Vec3d from(GateAgentX, GateLaneY, 0.0);
    const Vec3d to(GateTargetX, GateLaneY, 0.0);
    const NavPathResult found = navMesh.FindPath(PathQuery(from, to));
    REQUIRE(Succeeded(found));
    REQUIRE(!CrossesGate(*state, found.path.corridor.Data(),
                         static_cast<int>(found.path.corridor.Size())));
    const int count = static_cast<int>(found.path.corridor.Size());

    struct Case {
        bool singleArea;
        unsigned short extra;
        bool crossesGate;
        bool optimized;
    };
    const Case cases[3] = {{false, 0, true, true},
                           {true, 0, false, false},
                           {true, DT_CROWD_OPTIMIZE_VIS_MULTI, false, false}};
    for (const Case& c : cases) {
        const CrowdHolder holder;
        REQUIRE(holder.crowd != nullptr);
        dtCrowd& crowd = *holder.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        crowd.setSingleAreaVisibilityOptimization(c.singleArea);
        const int index = AddAgentAt(crowd, *state, from, DT_CROWD_OPTIMIZE_VIS | c.extra);
        REQUIRE(index >= 0);
        REQUIRE(RequestTarget(crowd, *state, index, to));
        REQUIRE(crowd.setAgentCorridor(index, found.path.corridor.Data(), count));
        dtCrowdAgentDebugInfo debug{};
        debug.idx = index;

        PlanAndFindCorners(crowd, &debug);

        const dtCrowdAgent* agent = crowd.getAgent(index);
        REQUIRE(agent->ncorners > 2);
        CHECK(CrossesGate(*state, agent->corridor.getPath(), agent->corridor.getPathCount()) ==
              c.crossesGate);
        const float zero[3] = {0.0f, 0.0f, 0.0f};
        CHECK(!SamePoint(debug.optEnd, zero) == c.optimized);
        if (c.crossesGate) {
            // 마지막 모퉁이(목표)로 줄였다.
            CHECK(SamePoint(debug.optEnd, &agent->cornerVerts[(agent->ncorners - 1) * 3]));
        }

        if (c.extra != 0) {
            // 전제: 같은 통로에서 단일 area 광선은 모퉁이 1에 막히고 모퉁이 0에는 닿는다.
            NavQueryHolder query;
            REQUIRE(query.query != nullptr);
            REQUIRE(dtStatusSucceed(query.query->init(state->mesh, SearchNodes)));
            unsigned char area = 0;
            REQUIRE(
                dtStatusSucceed(state->mesh->getPolyArea(agent->corridor.getFirstPoly(), &area)));
            dtCrowdSingleAreaFilter single;
            single.setArea(area);
            const float* corners = agent->cornerVerts;
            for (int i = 0; i < 2; ++i) {
                dtPathCorridor copy;
                REQUIRE(copy.init(CorridorCapacity));
                copy.reset(agent->corridor.getFirstPoly(), agent->corridor.getPos());
                copy.setCorridor(agent->corridor.getTarget(), agent->corridor.getPath(),
                                 agent->corridor.getPathCount());
                CHECK(copy.optimizePathVisibility(&corners[i * 3], PathOptimizationRange,
                                                  query.query, &single) == (i == 0));
            }
        }
    }
}

TEST(NavCrowdPath_VisibilityNeedsTwoCorners) {
    // 곧은 경로(모퉁이 하나)는 가시 최적화를 하지 않는다(UE — upstream은 모퉁이 0을 본다).
    NavMesh navMesh = WideCorridor(FarTargetX + 500.0);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index =
        AddAgentAt(crowd, *state, Vec3d(StraightStartX, LaneY, 0.0), DT_CROWD_OPTIMIZE_VIS);
    REQUIRE(index >= 0);
    REQUIRE(RequestTarget(crowd, *state, index, Vec3d(StraightTargetX, LaneY, 0.0)));
    dtCrowdAgentDebugInfo debug{};
    debug.idx = index;
    dtVset(debug.optEnd, 1.0f, 1.0f, 1.0f);

    PlanAndFindCorners(crowd, &debug);

    // 통로가 다각형 둘 이상이라 모퉁이 0을 보면(upstream) 줄일 수 있다.
    REQUIRE(crowd.getAgent(index)->corridor.getPathCount() > 1);
    REQUIRE(crowd.getAgent(index)->ncorners == 1);
    const float zero[3] = {0.0f, 0.0f, 0.0f};
    CHECK(SamePoint(debug.optEnd, zero));
}

TEST(NavCrowdPath_VisibilityMultiStopsAtVisibleCorner) {
    // 지그재그 통로(모퉁이 셋). agent filter는 목표까지 보여 목표로 줄인다. 단일 area면 목표 광선이
    // Gate에 막혀, 마지막만 보면 줄이지 못하고 MULTI면 모퉁이 1(아래 줄로 보인다)로 줄인다.
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = ZigzagScene(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const Vec3d points[5] = {
        Vec3d(ZigzagStartX, ZigzagLowY, 0.0), Vec3d(ZigzagStartX, ZigzagHighY, 0.0),
        Vec3d(ZigzagDownX, ZigzagHighY, 0.0), Vec3d(ZigzagDownX, ZigzagLowY, 0.0),
        Vec3d(ZigzagTargetX, ZigzagLowY, 0.0)};
    dtPolyRef path[CorridorCapacity];
    const int count = JoinedCorridor(navMesh, points, 5, path, CorridorCapacity);
    REQUIRE(count > 0);
    REQUIRE(CrossesGate(*state, path, count));

    struct Case {
        bool singleArea;
        unsigned short extra;
        int optimizedCorner; // -1이면 줄이지 않는다
    };
    const Case cases[3] = {{false, 0, 2}, {true, 0, -1}, {true, DT_CROWD_OPTIMIZE_VIS_MULTI, 1}};
    for (const Case& c : cases) {
        const CrowdHolder holder;
        REQUIRE(holder.crowd != nullptr);
        dtCrowd& crowd = *holder.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        crowd.setSingleAreaVisibilityOptimization(c.singleArea);
        const int index = AddAgentAt(crowd, *state, points[0], DT_CROWD_OPTIMIZE_VIS | c.extra);
        REQUIRE(index >= 0);
        REQUIRE(RequestTarget(crowd, *state, index, points[4]));
        REQUIRE(crowd.setAgentCorridor(index, path, count));
        dtCrowdAgentDebugInfo debug{};
        debug.idx = index;

        PlanAndFindCorners(crowd, &debug);

        const dtCrowdAgent* agent = crowd.getAgent(index);
        REQUIRE(agent->ncorners == 3);
        if (c.optimizedCorner < 0) {
            const float zero[3] = {0.0f, 0.0f, 0.0f};
            CHECK(SamePoint(debug.optEnd, zero));
        } else {
            CHECK(SamePoint(debug.optEnd, &agent->cornerVerts[c.optimizedCorner * 3]));
        }
    }
}

TEST(NavCrowdPath_SlowdownOnlyWithFlag) {
    // 감속 표지가 있으면 목표까지 거리 d(감속 반경 2r = 68 안)에서 속력 600 × d / 68, 없으면
    // 600이다.
    NavMesh navMesh = WideCorridor(FarTargetX);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const unsigned short flagSets[2] = {0, DT_CROWD_SLOWDOWN_AT_GOAL};
    for (const unsigned short flags : flagSets) {
        const CrowdHolder holder;
        REQUIRE(holder.crowd != nullptr);
        dtCrowd& crowd = *holder.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        const int index = AddAgentAt(crowd, *state, Vec3d(SeparationAgentX, LaneY, 0.0), flags);
        REQUIRE(index >= 0);
        REQUIRE(
            RequestTarget(crowd, *state, index, Vec3d(SeparationAgentX + SlowdownGap, LaneY, 0.0)));
        PlanAndFindCorners(crowd, nullptr);
        crowd.updateStepSteering(StepSeconds, nullptr);

        const dtCrowdAgent* agent = crowd.getAgent(index);
        REQUIRE(agent->ncorners == 1);
        const double gap = dtVdist2D(agent->npos, agent->cornerVerts);
        REQUIRE(gap < SlowdownRadius);
        const double expected = flags == 0 ? AgentMaxSpeed : AgentMaxSpeed * gap / SlowdownRadius;
        CHECK(Near(dtVlen(agent->dvel), expected));
    }
}

TEST(NavCrowdPath_SeparationFilterBendsNeighbourAhead) {
    // 앞 이웃 B(앞 100, 옆 20): diff = A − B, dot(diff, dvel) ≈ −60000 < 거름 −1이라 diff를 dvel
    // 수직 (길이 = 거리, B 반대쪽)으로 꺾는다. 거름을 아주 낮추면 꺾지 않는다. 결과 dvel = 원하는
    // 속도 + diff × 무게 / 거리, 무게 = 2 × (1 − (거리 / 408)²), 길이가 600을 넘으면 (600² /
    // 길이²)배(upstream).
    NavMesh navMesh = WideCorridor(FarTargetX + 500.0);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const float filters[2] = {-1.0f, NoBendFilter};
    for (const float filter : filters) {
        const CrowdHolder holder;
        REQUIRE(holder.crowd != nullptr);
        dtCrowd& crowd = *holder.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        REQUIRE(crowd.setSeparationFilter(filter));
        const int a =
            AddAgentAt(crowd, *state, Vec3d(SeparationAgentX, LaneY, 0.0), DT_CROWD_SEPARATION);
        const int b = AddAgentAt(
            crowd, *state, Vec3d(SeparationAgentX + NeighbourAhead, LaneY + NeighbourSide, 0.0), 0);
        REQUIRE(a >= 0 && b >= 0);
        REQUIRE(RequestTarget(crowd, *state, a, Vec3d(FarTargetX, LaneY, 0.0)));
        PlanAndFindCorners(crowd, nullptr);
        crowd.updateStepSteering(StepSeconds, nullptr);

        const dtCrowdAgent* agent = crowd.getAgent(a);
        const dtCrowdAgent* neighbour = crowd.getAgent(b);
        REQUIRE(agent->nneis == 1);
        REQUIRE(agent->ncorners == 1);
        // 원하는 속도(감속 없음)와 diff.
        double desired[3] = {agent->cornerVerts[0] - agent->npos[0], 0.0,
                             agent->cornerVerts[2] - agent->npos[2]};
        const double desiredLength = math::Sqrt(desired[0] * desired[0] + desired[2] * desired[2]);
        desired[0] *= AgentMaxSpeed / desiredLength;
        desired[2] *= AgentMaxSpeed / desiredLength;
        double diff[3] = {agent->npos[0] - neighbour->npos[0], 0.0,
                          agent->npos[2] - neighbour->npos[2]};
        const double dist = math::Sqrt(diff[0] * diff[0] + diff[2] * diff[2]);
        const double weight =
            SeparationWeight * (1.0 - (dist / CollisionQueryRange) * (dist / CollisionQueryRange));
        const bool bend = diff[0] * desired[0] + diff[2] * desired[2] < filter;
        CHECK(bend == (filter == -1.0f));
        if (bend) {
            // cross(dvel, diff).y = dvel.z·diff.x − dvel.x·diff.z > 0이면 +cross(up, dvel) =
            // (dvel.z, 0, −dvel.x).
            const double side = desired[2] * diff[0] - desired[0] * diff[2];
            const double sign = side > 0.0 ? 1.0 : -1.0;
            diff[0] = sign * desired[2] / AgentMaxSpeed * dist;
            diff[2] = sign * -desired[0] / AgentMaxSpeed * dist;
            // B 반대쪽이다.
            CHECK((agent->npos[2] - neighbour->npos[2]) * diff[2] > 0.0);
        }

        double expected[3] = {desired[0] + diff[0] * weight / dist, 0.0,
                              desired[2] + diff[2] * weight / dist};
        const double speedSqr = expected[0] * expected[0] + expected[2] * expected[2];
        const double desiredSqr = static_cast<double>(AgentMaxSpeed) * AgentMaxSpeed;
        if (speedSqr > desiredSqr) {
            expected[0] *= desiredSqr / speedSqr;
            expected[2] *= desiredSqr / speedSqr;
        }

        CHECK(Near(agent->dvel[0], expected[0]));
        CHECK(Near(agent->dvel[2], expected[2]));
    }
}

TEST(NavCrowdPath_FailedMoveKeepsAgentPosition) {
    // 통로 이동(moveAlongSurface)이 실패하면 agent 위치를 통로 위치로 덮지 않는다(UE). 통로 첫
    // 다각형을 무효 ref로 두어 실패시킨다.
    NavMesh navMesh = WideCorridor(FarTargetX);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index = AddAgentAt(crowd, *state, Vec3d(SeparationAgentX, LaneY, 0.0), 0);
    REQUIRE(index >= 0);
    dtCrowdAgent* agent = crowd.getEditableAgent(index);
    float corridorPos[3];
    dtVcopy(corridorPos, agent->npos);
    agent->corridor.reset(0, corridorPos);
    float moved[3];
    dtVcopy(moved, agent->npos);
    moved[0] += 50.0f;
    dtVcopy(agent->npos, moved);

    (void)crowd.cacheActiveAgents();
    crowd.updateStepCorridor(StepSeconds, nullptr);

    CHECK(SamePoint(agent->npos, moved));
}

TEST(NavCrowdPath_OffMeshVelocityAndKeptLink) {
    // UE 관리자 차례로 link를 지난다. OFFMESH 동안 속도 = 수평 방향 × 최대 속력, dvel 0. 남기기면
    // link가 끝날 때까지 통로에 있고, 기본(자름)이면 시작할 때 빠진다. 끝은 지나침(또는 5 cm
    // 안)·높이 차 72 안.
    NavMesh navMesh = LinkScene();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const bool keeps[2] = {true, false};
    for (const bool keep : keeps) {
        const CrowdHolder holder;
        REQUIRE(holder.crowd != nullptr);
        dtCrowd& crowd = *holder.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        crowd.setPruneStartedOffmeshConnections(!keep);
        const int index = AddAgentAt(crowd, *state, Vec3d(LinkAgentX, LaneY, 0.0),
                                     DT_CROWD_ANTICIPATE_TURNS | DT_CROWD_SLOWDOWN_AT_GOAL);
        REQUIRE(index >= 0);
        float target[3];
        dtPolyRef targetRef = 0;
        REQUIRE(Project(crowd, *state, state->filter, Vec3d(LinkTargetX, LaneY, 0.0), &targetRef,
                        target));
        REQUIRE(crowd.requestMoveTarget(index, targetRef, target));
        const dtCrowdAgent* agent = crowd.getAgent(index);

        int offMeshTicks = 0;
        int keptTicks = 0;
        int wrongVelocity = 0;
        bool linkAfterEnd = false;
        bool ended = false;
        int arrived = -1;
        for (int step = 0; step < MaxSteps && arrived < 0; ++step) {
            const bool wasOffMesh = agent->state == DT_CROWDAGENT_STATE_OFFMESH;
            ManagerTick(crowd, index);
            if (agent->state == DT_CROWDAGENT_STATE_OFFMESH) {
                ++offMeshTicks;
                keptTicks += HasOffMeshPoly(*state, agent->corridor) ? 1 : 0;
                const float horizontal = dtVlen(agent->nvel);
                wrongVelocity += Near(horizontal, AgentMaxSpeed) && agent->nvel[1] == 0.0f &&
                                         dtVlen(agent->dvel) == 0.0f &&
                                         SamePoint(agent->vel, agent->nvel)
                                     ? 0
                                     : 1;
            } else if (wasOffMesh) {
                ended = true;
            }

            if (ended && HasOffMeshPoly(*state, agent->corridor)) {
                linkAfterEnd = true;
            }

            if (dtVdist2D(agent->npos, target) <= ArriveDistance) {
                arrived = step;
            }
        }

        CHECK(offMeshTicks > 0);
        CHECK(wrongVelocity == 0);
        CHECK(keptTicks == (keep ? offMeshTicks : 0));
        CHECK(ended);
        CHECK(!linkAfterEnd);
        CHECK(arrived >= 0);
    }
}

TEST(NavCrowdPath_PruneOffmeshConnectionEdges) {
    // 연결 다각형까지(포함) 앞을 자른다. 첫 칸이어도 자르고(UE는 그대로), 마지막 칸·없는 ref면
    // 그대로다.
    constexpr dtPolyRef A = 11;
    constexpr dtPolyRef B = 12;
    constexpr dtPolyRef C = 13;
    constexpr dtPolyRef Missing = 99;
    const float pos[3] = {0.0f, 0.0f, 0.0f};
    const dtPolyRef path[3] = {A, B, C};
    struct Case {
        dtPolyRef link;
        int count;
        dtPolyRef first;
    };
    const Case cases[4] = {{B, 1, C}, {A, 2, B}, {C, 3, A}, {Missing, 3, A}};
    for (const Case& c : cases) {
        dtPathCorridor corridor;
        REQUIRE(corridor.init(CorridorCapacity));
        corridor.reset(A, pos);
        corridor.setCorridor(pos, path, 3);
        corridor.pruneOffmeshConnection(c.link);
        CHECK(corridor.getPathCount() == c.count);
        CHECK(corridor.getFirstPoly() == c.first);
        CHECK(corridor.getLastPoly() == C);
    }
}

TEST(NavCrowdPath_CrowdOptionsRejectBadValues) {
    NavMesh navMesh = WideCorridor(FarTargetX);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    CHECK(crowd.setSeparationFilter(0.5f));
    CHECK(!crowd.setSeparationFilter(NAN));
    CHECK(!crowd.setSeparationFilter(INFINITY));
    CHECK(crowd.setPathOffsetRadiusMultiplier(0.0f));
    CHECK(crowd.setPathOffsetRadiusMultiplier(2.0f));
    CHECK(!crowd.setPathOffsetRadiusMultiplier(-0.5f));
    CHECK(!crowd.setPathOffsetRadiusMultiplier(NAN));
    CHECK(!crowd.setPathOffsetRadiusMultiplier(INFINITY));
}

} // namespace rocks::test::nav_crowd_path_tests_file
