// DetourCrowd Rocks.patch 3 시험이다(Docs/Design/Navigation 7.6·7.7절 NV7a3a): 회피 질의의 UE
// 매개변수(적응 패턴 차례·범위 배수·사용자 패턴·옆 방향 임계·오른쪽 치우침·벽 표본 버림), crowd의
// 회피 group·범위 배수 확인·initAvoidance, 경계 선분의 높이 한도·끝 무시 표지·진행 방향 정렬.
// 값은 UE 식으로 손계산한다. 회피 질의 시험은 Recast 좌표(y 위)로 직접 부른다.
#include "NavCrowdTestSupport.h"
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Navigation/NavMeshGenerationSettings.h>

#include <DetourCommon.h>
#include <DetourLocalBoundary.h>
#include <DetourObstacleAvoidance.h>

namespace rocks::test::nav_crowd_avoidance_tests_file {

using nav_crowd_test_support::CrowdHolder;
using nav_crowd_test_support::DefaultHeuristicScale;
using nav_crowd_test_support::Project;
using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;

namespace {

constexpr double Pi = 3.14159265358979323846;

// 회피 매개변수다(UE 기본 — dtCrowd::initAvoidance).
constexpr float VelBias = 0.4f;
constexpr float WeightDesVel = 2.0f;
constexpr float WeightCurVel = 0.75f;
constexpr float WeightSide = 0.75f;
constexpr float WeightToi = 2.5f;
constexpr float HorizTime = 2.5f;
constexpr float SideBiasThreshold = 0.01f;
constexpr unsigned char DefaultAdaptiveDivs = 7;
constexpr unsigned char DefaultAdaptiveRings = 2;
constexpr unsigned char DefaultAdaptiveDepth = 5;
// 손계산을 줄이는 적응 패턴이다(4방향 고리 둘 — 표본 9개).
constexpr unsigned char TestDivs = 4;
constexpr unsigned char TestRings = 2;
constexpr int SamplesPerDepth = 1 + TestDivs * TestRings;

constexpr int MaxCircles = 6;
constexpr int MaxSegments = 8;
constexpr int OnePattern = 1;
constexpr int MaxDebugSamples = 64;

constexpr float AgentRadius = 34.0f;    // cm
constexpr float FastSpeed = 600.0f;     // cm/s
constexpr float SlowSpeed = 300.0f;     // cm/s
constexpr float DoubleRange = 2.0f;     // 범위 배수
constexpr float ValueTolerance = 0.01f; // cm/s·벌점(float 계산 — UE는 double)
constexpr float NoHitTimePenalty =
    2.5f / (0.1f + 1.0f); // 장애물 없음: weightToi / (0.1 + horizTime / horizTime)

// 머리 맞댐: 원 장애물이 앞 500 cm에서 마주 온다.
constexpr float OncomingDistance = 500.0f; // cm
// 사용자 패턴 표본 둘(원하는 방향에서 ±45도, 반지름 1)의 결과다: (120, ±127.28) + ... —
// res = dvel × 0.4 = (120, 0), cr = 300 × 0.6 = 180, 표본 = res + 180 × (cos, sin)(±45도).
constexpr float SideSampleX = 120.0f + 127.27922f;
constexpr float SideSampleZ = 127.27922f;
constexpr float LargeRightBias = 2.0f; // weightSide 0.75보다 크다
// 무시 표지 선분: 앞 150 cm 벽은 0.5초에 닿고, 15 cm 벽은 0.05초(0.1초 안)에 닿는다.
constexpr float FarWallX = 150.0f;       // cm
constexpr float NearWallX = 15.0f;       // cm
constexpr float WallHalfLength = 100.0f; // cm
// 0.5초 교차: 2 × 0.5 = 1초 → weightToi / (0.1 + 1 / 2.5) = 5. 무시 표지면 1 × 2 = 2초 →
// 2.5 / (0.1 + 0.8).
constexpr float FarWallPenalty = 5.0f;
constexpr float IgnoredWallPenalty = 2.5f / 0.9f;
// 갇힌 agent: 상자 반 크기(x 4, z 3 cm)라 첫 깊이 표본(속력 ≥ 60)은 모두 0.1초 안에 벽에 닿는다.
constexpr float BoxHalfX = 4.0f; // cm
constexpr float BoxHalfZ = 3.0f; // cm

// crowd 시험: 좁은 복도(반폭 100 — navmesh 가장자리는 반경 34를 뺀 ±66)다.
constexpr double CorridorLength = 4000.0; // cm
constexpr double NarrowHalfWidth = 100.0; // cm
constexpr double AgentX = 2000.0;         // cm
constexpr double AgentY = 13.7;           // cm(다각형 변 위를 피한다)
constexpr double SideOffset = 100.0;      // cm(이웃 agent)
constexpr double EndNearWallY = 56.0;     // cm(가장자리 +66에서 10 cm)
constexpr float BoundaryRange = 100.0f;   // cm(끝 무시 거리는 25)
constexpr float IgnoreDistance = BoundaryRange * 0.25f;
constexpr float IgnoreMargin = 5.0f;     // cm(끝 무시 거리 양쪽 20·30 cm)
constexpr float KeptHeight = 45.0f;      // cm(높이 한도 50 안)
constexpr float DroppedHeight = 55.0f;   // cm(높이 한도 50 밖)
constexpr double TargetAhead = 300.0;    // cm(벽 가까운 목표)
constexpr double StraightAhead = 1500.0; // cm(같은 줄 목표 — 감속 반경 밖)
constexpr float StepSeconds = 0.1f;
constexpr float ScoreTolerance = 0.01f; // cm²(float 정렬 점수)
constexpr int MaxAgents = 4;
constexpr float AgentHeight = 144.0f;         // cm
constexpr float CollisionQueryRange = 408.0f; // cm(반경 × 12)
constexpr unsigned int GroupA = 1;
constexpr unsigned int GroupB = 2;

struct QueryHolder {
    dtObstacleAvoidanceQuery* query = dtAllocObstacleAvoidanceQuery();

    QueryHolder() noexcept = default;

    ~QueryHolder() {
        dtFreeObstacleAvoidanceQuery(query);
    }

    QueryHolder(const QueryHolder&) = delete;
    QueryHolder& operator=(const QueryHolder&) = delete;
};

constexpr int SearchNodes = 2048;

struct NavQueryHolder {
    dtNavMeshQuery* query = dtAllocNavMeshQuery();

    NavQueryHolder() noexcept = default;

    ~NavQueryHolder() {
        dtFreeNavMeshQuery(query);
    }

    NavQueryHolder(const NavQueryHolder&) = delete;
    NavQueryHolder& operator=(const NavQueryHolder&) = delete;
};

struct DebugHolder {
    dtObstacleAvoidanceDebugData* debug = dtAllocObstacleAvoidanceDebugData();

    DebugHolder() noexcept = default;

    ~DebugHolder() {
        dtFreeObstacleAvoidanceDebugData(debug);
    }

    DebugHolder(const DebugHolder&) = delete;
    DebugHolder& operator=(const DebugHolder&) = delete;
};

dtObstacleAvoidanceParams AvoidanceParams(unsigned char patternIdx, unsigned char depth) noexcept {
    dtObstacleAvoidanceParams params{};
    params.velBias = VelBias;
    params.weightDesVel = WeightDesVel;
    params.weightCurVel = WeightCurVel;
    params.weightSide = WeightSide;
    params.weightToi = WeightToi;
    params.horizTime = HorizTime;
    params.sideBiasThreshold = SideBiasThreshold;
    params.weightRightBias = 0.0f;
    params.patternIdx = patternIdx;
    params.adaptiveDivs = TestDivs;
    params.adaptiveRings = TestRings;
    params.adaptiveDepth = depth;
    return params;
}

bool Near(float actual, double expected) noexcept {
    return math::Abs(static_cast<double>(actual) - expected) < ValueTolerance;
}

bool NearXZ(const float* v, double x, double z) noexcept {
    return Near(v[0], x) && Near(v[1], 0.0) && Near(v[2], z);
}

double Length2D(double x, double z) noexcept {
    return math::Sqrt(x * x + z * z);
}

// 장애물 없는 표본 벌점이다: weightDesVel·|v − dvel| / vmax + weightCurVel·|v − vel| / vmax + 시각
// 벌점.
double FreePenalty(double x, double z, double dx, double dz, double vx, double vz,
                   double vmax) noexcept {
    return WeightDesVel * Length2D(x - dx, z - dz) / vmax +
           WeightCurVel * Length2D(x - vx, z - vz) / vmax + NoHitTimePenalty;
}

void AddBox(dtObstacleAvoidanceQuery& query) noexcept {
    const float corners[4][3] = {{-BoxHalfX, 0.0f, -BoxHalfZ},
                                 {BoxHalfX, 0.0f, -BoxHalfZ},
                                 {BoxHalfX, 0.0f, BoxHalfZ},
                                 {-BoxHalfX, 0.0f, BoxHalfZ}};
    for (int i = 0; i < 4; ++i) {
        query.addSegment(corners[i], corners[(i + 1) % 4]);
    }
}

// 마주 오는 원 장애물 하나를 두고 사용자 패턴 0(±45도 표본 둘)으로 표본을 낸다.
void SampleHeadOn(dtObstacleAvoidanceQuery& query, const dtObstacleAvoidanceParams& params,
                  float* nvel) noexcept {
    const float pos[3] = {0.0f, 0.0f, 0.0f};
    const float vel[3] = {SlowSpeed, 0.0f, 0.0f};
    const float other[3] = {OncomingDistance, 0.0f, 0.0f};
    const float otherVel[3] = {-SlowSpeed, 0.0f, 0.0f};
    query.reset();
    query.addCircle(other, AgentRadius, otherVel, otherVel);
    (void)query.sampleVelocity(pos, AgentRadius, SlowSpeed, 1.0f, vel, vel, nvel, &params);
}

NavMesh NarrowCorridor() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -NarrowHalfWidth, CorridorLength, NarrowHalfWidth, 0.0);
    return BuildDefault(
        geometry, Bounds(0.0, -NarrowHalfWidth, -100.0, CorridorLength, NarrowHalfWidth, 400.0),
        NavMeshGenerationSettings{});
}

dtCrowdAgentParams AgentParams() noexcept {
    dtCrowdAgentParams params = nav_crowd_test_support::DefaultAgentParams();
    params.radius = AgentRadius;
    params.height = AgentHeight;
    params.maxAcceleration = 2000.0f;
    params.maxSpeed = FastSpeed;
    params.collisionQueryRange = CollisionQueryRange;
    params.pathOptimizationRange = CollisionQueryRange;
    return params;
}

int AddAgentAt(dtCrowd& crowd, const NavMesh::State& state, const Vec3d& at,
               const dtCrowdAgentParams& params) noexcept {
    dtPolyRef ref = 0;
    float point[3];
    if (!Project(crowd, state, state.filter, at, &ref, point)) {
        return -1;
    }

    return crowd.addAgent(point, &params, &state.filter, DefaultHeuristicScale(state));
}

bool RequestTarget(dtCrowd& crowd, const NavMesh::State& state, int index,
                   const Vec3d& to) noexcept {
    dtPolyRef ref = 0;
    float point[3];
    return Project(crowd, state, state.filter, to, &ref, point) &&
           crowd.requestMoveTarget(index, ref, point);
}

int ProximityNeighbours(dtCrowd& crowd, int index) noexcept {
    (void)crowd.cacheActiveAgents();
    crowd.updateStepProximityData(0.1f, nullptr);
    return crowd.getAgent(index)->nneis;
}

// 진행 방향 쪽(Recast z 부호 side) 선분이 모두 반대쪽보다 앞에 있는가. 첫 선분은 진행 방향 쪽이다.
bool MoveSideFirst(const dtLocalBoundary& boundary, const float* pos, float side) noexcept {
    if (boundary.getSegmentCount() == 0 || (boundary.getSegment(0)[2] - pos[2]) * side <= 0.0f) {
        return false;
    }

    bool otherSide = false;
    for (int i = 0; i < boundary.getSegmentCount(); ++i) {
        const bool moveSide = (boundary.getSegment(i)[2] - pos[2]) * side > 0.0f;
        if (moveSide && otherSide) {
            return false;
        }

        otherSide = otherSide || !moveSide;
    }

    return true;
}

} // namespace

TEST(NavCrowdAvoidance_AdaptiveFirstDepthOrder) {
    // UE 차례: 0, 고리 j마다 각 dang + (j & 1)·da/2 + i·da(반시계). dvel = (0, 600)이면 dang =
    // 90도, res = (0, 240), cr = 360 — 고리 1(반지름 1)은 90·180·270·360도, 고리 2(0.5)는
    // 135도부터.
    QueryHolder holder;
    DebugHolder debugHolder;
    REQUIRE(holder.query != nullptr && debugHolder.debug != nullptr);
    REQUIRE(holder.query->init(MaxCircles, MaxSegments, OnePattern));
    REQUIRE(debugHolder.debug->init(MaxDebugSamples));
    const float pos[3] = {0.0f, 0.0f, 0.0f};
    const float vel[3] = {0.0f, 0.0f, 0.0f};
    const float dvel[3] = {0.0f, 0.0f, FastSpeed};
    const dtObstacleAvoidanceParams params = AvoidanceParams(DT_ADAPTIVE_SAMPLING_PATTERN, 1);
    float nvel[3];

    const int samples = holder.query->sampleVelocity(pos, AgentRadius, FastSpeed, 1.0f, vel, dvel,
                                                     nvel, &params, debugHolder.debug);

    const double half = 180.0 * math::Sqrt(0.5);
    const double expected[SamplesPerDepth][2] = {
        {0.0, 240.0},          {0.0, 600.0},         {-360.0, 240.0},
        {0.0, -120.0},         {360.0, 240.0},       {-half, 240.0 + half},
        {-half, 240.0 - half}, {half, 240.0 - half}, {half, 240.0 + half}};
    CHECK(samples == SamplesPerDepth);
    REQUIRE(debugHolder.debug->getSampleCount() == SamplesPerDepth);
    for (int i = 0; i < SamplesPerDepth; ++i) {
        const float* sample = debugHolder.debug->getSampleVelocity(i);
        CHECK(NearXZ(sample, expected[i][0], expected[i][1]));
        CHECK(Near(debugHolder.debug->getSampleSize(i), 36.0));
        CHECK(
            Near(debugHolder.debug->getSamplePenalty(i),
                 FreePenalty(expected[i][0], expected[i][1], 0.0, FastSpeed, 0.0, 0.0, FastSpeed)));
    }

    // 벌점이 가장 낮은 표본은 원하는 속도 그대로다(0 + 0.75 + 시각 벌점).
    CHECK(NearXZ(nvel, 0.0, FastSpeed));
}

TEST(NavCrowdAvoidance_AdaptiveRangeMultiplierShrinksEachDepth) {
    // 배수 2: 상한·1/vmax는 1200, cr = 600 × 2 × 0.6 = 720. 첫 깊이는 (0, 240)(벌점 0.75)을 고르고
    // res = (0, 240) / 2 = (0, 120), cr = 360. 둘째 깊이는 (0, 480)(벌점 0.5)을 고르고 / 2 = (0,
    // 240). 깊이마다 배수로 나누므로(UE) 원하는 속력 600에 못 미친다.
    QueryHolder holder;
    DebugHolder debugHolder;
    REQUIRE(holder.query != nullptr && debugHolder.debug != nullptr);
    REQUIRE(holder.query->init(MaxCircles, MaxSegments, OnePattern));
    REQUIRE(debugHolder.debug->init(MaxDebugSamples));
    const float pos[3] = {0.0f, 0.0f, 0.0f};
    const float vel[3] = {0.0f, 0.0f, 0.0f};
    const float dvel[3] = {0.0f, 0.0f, FastSpeed};
    const dtObstacleAvoidanceParams params = AvoidanceParams(DT_ADAPTIVE_SAMPLING_PATTERN, 2);
    float nvel[3];

    const int samples = holder.query->sampleVelocity(pos, AgentRadius, FastSpeed, DoubleRange, vel,
                                                     dvel, nvel, &params, debugHolder.debug);

    CHECK(samples == 2 * SamplesPerDepth);
    CHECK(NearXZ(nvel, 0.0, 240.0));
    // 적응 표본의 1/vmax는 배수를 곱한 1200이다: 첫 표본 (0, 240)은 2 × 360/1200 + 0.75 × 240/1200
    // + 시각 벌점(사용자 표본과 다르다).
    const double rangeVmax = static_cast<double>(FastSpeed) * DoubleRange;
    REQUIRE(debugHolder.debug->getSampleCount() == 2 * SamplesPerDepth);
    CHECK(NearXZ(debugHolder.debug->getSampleVelocity(0), 0.0, 240.0));
    CHECK(Near(debugHolder.debug->getSamplePenalty(0),
               FreePenalty(0.0, 240.0, 0.0, FastSpeed, 0.0, 0.0, rangeVmax)));
}

TEST(NavCrowdAvoidance_CustomPatternSampleDividedByRangeMultiplier) {
    // 표본 하나(각 0, 반지름 1): res = (0, 240), cr = 720(배수 2) → (0, 960), 상한 1200 안. 벌점의
    // 1/vmax는 배수 없이 600이다: 2 × 360/600 + 0.75 × 960/600 + 시각 벌점. 결과는 960 / 2.
    QueryHolder holder;
    DebugHolder debugHolder;
    REQUIRE(holder.query != nullptr && debugHolder.debug != nullptr);
    REQUIRE(holder.query->init(MaxCircles, MaxSegments, OnePattern));
    REQUIRE(debugHolder.debug->init(MaxDebugSamples));
    const float angles[1] = {0.0f};
    const float radii[1] = {1.0f};
    REQUIRE(holder.query->setCustomSamplingPattern(0, angles, radii, 1));
    const float pos[3] = {0.0f, 0.0f, 0.0f};
    const float vel[3] = {0.0f, 0.0f, 0.0f};
    const float dvel[3] = {0.0f, 0.0f, FastSpeed};
    const dtObstacleAvoidanceParams params = AvoidanceParams(0, 1);
    float nvel[3];

    const int samples = holder.query->sampleVelocity(pos, AgentRadius, FastSpeed, DoubleRange, vel,
                                                     dvel, nvel, &params, debugHolder.debug);

    CHECK(samples == 1);
    REQUIRE(debugHolder.debug->getSampleCount() == 1);
    CHECK(NearXZ(debugHolder.debug->getSampleVelocity(0), 0.0, 960.0));
    CHECK(Near(debugHolder.debug->getSampleSize(0), 20.0));
    CHECK(Near(debugHolder.debug->getSamplePenalty(0),
               FreePenalty(0.0, 960.0, 0.0, FastSpeed, 0.0, 0.0, FastSpeed)));
    CHECK(NearXZ(nvel, 0.0, 480.0));
}

TEST(NavCrowdAvoidance_CustomPatternRanges) {
    QueryHolder holder;
    REQUIRE(holder.query != nullptr);
    CHECK(!holder.query->init(MaxCircles, MaxSegments, -1));
    REQUIRE(holder.query->init(MaxCircles, MaxSegments, 2));
    CHECK(holder.query->getCustomPatternCount() == 2);

    float angles[DT_MAX_CUSTOM_SAMPLES + 1];
    float radii[DT_MAX_CUSTOM_SAMPLES + 1];
    for (int i = 0; i <= DT_MAX_CUSTOM_SAMPLES; ++i) {
        angles[i] = static_cast<float>(i) * 0.1f;
        radii[i] = 1.0f - static_cast<float>(i) * 0.05f;
    }

    // 표본 16개까지 받는다(UE는 16을 거부한다 — 7.8절 49). 칸 번호·표본 수가 범위 밖이면 거부한다.
    CHECK(holder.query->setCustomSamplingPattern(1, angles, radii, DT_MAX_CUSTOM_SAMPLES));
    CHECK(!holder.query->setCustomSamplingPattern(1, angles, radii, DT_MAX_CUSTOM_SAMPLES + 1));
    CHECK(!holder.query->setCustomSamplingPattern(1, angles, radii, -1));
    CHECK(!holder.query->setCustomSamplingPattern(2, angles, radii, 1));
    CHECK(!holder.query->setCustomSamplingPattern(-1, angles, radii, 1));
    CHECK(holder.query->setCustomSamplingPattern(0, nullptr, nullptr, 0));

    float readAngles[DT_MAX_CUSTOM_SAMPLES];
    float readRadii[DT_MAX_CUSTOM_SAMPLES];
    int count = -1;
    REQUIRE(holder.query->getCustomSamplingPattern(1, readAngles, readRadii, &count));
    CHECK(count == DT_MAX_CUSTOM_SAMPLES);
    for (int i = 0; i < DT_MAX_CUSTOM_SAMPLES; ++i) {
        CHECK(readAngles[i] == angles[i]);
        CHECK(readRadii[i] == radii[i]);
    }

    REQUIRE(holder.query->getCustomSamplingPattern(0, readAngles, readRadii, &count));
    CHECK(count == 0);
    CHECK(!holder.query->getCustomSamplingPattern(2, readAngles, readRadii, &count));
}

TEST(NavCrowdAvoidance_HeadOnSideThresholdAndRightBias) {
    // 마주 오면 dp = (1, 0), 상대 속도 차 (−600, 0)라 옆 판정 넓이가 0이다. 임계 0.01이면 0 < 0.01
    // → np = (−dp.z, dp.x) = (0, 1)이라 +z 표본에 옆 벌점 0.75가 붙어 −z로 비킨다. 임계 −1이면 np =
    // (0, −1)이라 +z로 비킨다. 같은 질의로 번갈아 불러 매개변수 복사가 옆 판정 앞인지도 본다.
    QueryHolder holder;
    REQUIRE(holder.query != nullptr);
    REQUIRE(holder.query->init(MaxCircles, MaxSegments, OnePattern));
    const float angles[2] = {static_cast<float>(Pi / 4.0), static_cast<float>(-Pi / 4.0)};
    const float radii[2] = {1.0f, 1.0f};
    REQUIRE(holder.query->setCustomSamplingPattern(0, angles, radii, 2));
    dtObstacleAvoidanceParams params = AvoidanceParams(0, 1);
    float nvel[3];

    SampleHeadOn(*holder.query, params, nvel);
    CHECK(NearXZ(nvel, SideSampleX, -SideSampleZ));

    params.sideBiasThreshold = -1.0f;
    SampleHeadOn(*holder.query, params, nvel);
    CHECK(NearXZ(nvel, SideSampleX, SideSampleZ));

    params.sideBiasThreshold = SideBiasThreshold;
    SampleHeadOn(*holder.query, params, nvel);
    CHECK(NearXZ(nvel, SideSampleX, -SideSampleZ));

    // 오른쪽 치우침: (−dp.z·vab.x + dp.x·vab.z) = vab.z라 +z 표본에 2가 붙는다 — 옆 벌점 0.75를
    // 넘어 임계 −1에서도 −z로 비킨다.
    params.sideBiasThreshold = -1.0f;
    params.weightRightBias = LargeRightBias;
    SampleHeadOn(*holder.query, params, nvel);
    CHECK(NearXZ(nvel, SideSampleX, -SideSampleZ));
}

TEST(NavCrowdAvoidance_IgnoredSegmentAndTooCloseWall) {
    // 표본 하나(정면): res = (120, 0), cr = 180 → (300, 0) = dvel = vel. 벽 x = 150은 0.5초에
    // 닿는다.
    QueryHolder holder;
    DebugHolder debugHolder;
    REQUIRE(holder.query != nullptr && debugHolder.debug != nullptr);
    REQUIRE(holder.query->init(MaxCircles, MaxSegments, OnePattern));
    REQUIRE(debugHolder.debug->init(MaxDebugSamples));
    const float angles[1] = {0.0f};
    const float radii[1] = {1.0f};
    REQUIRE(holder.query->setCustomSamplingPattern(0, angles, radii, 1));
    const dtObstacleAvoidanceParams params = AvoidanceParams(0, 1);
    const float pos[3] = {0.0f, 0.0f, 0.0f};
    const float vel[3] = {SlowSpeed, 0.0f, 0.0f};
    float nvel[3];

    const float wallX[2] = {FarWallX, NearWallX};
    const int flags[2] = {0, DT_CROWD_BOUNDARY_IGNORE};
    for (const float x : wallX) {
        for (const int flag : flags) {
            const float p[3] = {x, 0.0f, -WallHalfLength};
            const float q[3] = {x, 0.0f, WallHalfLength};
            holder.query->reset();
            holder.query->addSegment(p, q, flag);
            (void)holder.query->sampleVelocity(pos, AgentRadius, SlowSpeed, 1.0f, vel, vel, nvel,
                                               &params, debugHolder.debug);
            if (x == NearWallX) {
                // 0.1초 안에 닿는 표본은 무시 표지여도 버린다 — 표본이 없으면 원하는 속도 그대로다.
                CHECK(debugHolder.debug->getSampleCount() == 0);
                CHECK(NearXZ(nvel, SlowSpeed, 0.0));
                continue;
            }

            // 교차 시각 0.5초 × 2 = 1초. 무시 표지면 0.1초를 넘는 교차를 1초로 두어 × 2 = 2초다.
            REQUIRE(debugHolder.debug->getSampleCount() == 1);
            const double expected = flag == 0 ? FarWallPenalty : IgnoredWallPenalty;
            CHECK(Near(debugHolder.debug->getSamplePenalty(0), expected));
            CHECK(NearXZ(nvel, SlowSpeed, 0.0));
        }
    }
}

TEST(NavCrowdAvoidance_TrappedAgentStops) {
    // 상자 안 agent(벽까지 x 4, z 3 cm): 첫 깊이 표본(res = (120, 0), cr = 180, 속력 ≥ 60)은 모두
    // 0.1초 안에 벽에 닿아 버려지고 그 깊이 결과는 0이다. 둘째 깊이는 0 둘레(cr = 90)라 속력 90·45
    // 표본도 0.1초 안에 닿고 0 표본만 남는다(벌점 2 × 300/300 + 0 + 시각 벌점).
    QueryHolder holder;
    DebugHolder debugHolder;
    REQUIRE(holder.query != nullptr && debugHolder.debug != nullptr);
    REQUIRE(holder.query->init(MaxCircles, MaxSegments, OnePattern));
    REQUIRE(debugHolder.debug->init(MaxDebugSamples));
    const dtObstacleAvoidanceParams params = AvoidanceParams(DT_ADAPTIVE_SAMPLING_PATTERN, 2);
    const float pos[3] = {0.0f, 0.0f, 0.0f};
    const float vel[3] = {0.0f, 0.0f, 0.0f};
    const float dvel[3] = {SlowSpeed, 0.0f, 0.0f};
    float nvel[3];
    holder.query->reset();
    AddBox(*holder.query);

    const int samples = holder.query->sampleVelocity(pos, AgentRadius, SlowSpeed, 1.0f, vel, dvel,
                                                     nvel, &params, debugHolder.debug);

    CHECK(samples == 2 * SamplesPerDepth);
    REQUIRE(debugHolder.debug->getSampleCount() == 1);
    CHECK(NearXZ(debugHolder.debug->getSampleVelocity(0), 0.0, 0.0));
    CHECK(Near(debugHolder.debug->getSamplePenalty(0),
               FreePenalty(0.0, 0.0, SlowSpeed, 0.0, 0.0, 0.0, SlowSpeed)));
    CHECK(NearXZ(nvel, 0.0, 0.0));
}

TEST(NavCrowdAvoidance_CrowdAvoidanceConfiguration) {
    const NavMesh navMesh = NarrowCorridor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));

    // init은 사용자 패턴 칸 하나: 번호 0과 적응은 받고 1은 거부한다.
    dtObstacleAvoidanceParams params = AvoidanceParams(0, 1);
    CHECK(crowd.setObstacleAvoidanceParams(0, &params));
    params.patternIdx = 1;
    CHECK(!crowd.setObstacleAvoidanceParams(0, &params));
    params.patternIdx = DT_ADAPTIVE_SAMPLING_PATTERN;
    params.velBias = 0.9f;
    params.sideBiasThreshold = -1.0f;
    CHECK(crowd.setObstacleAvoidanceParams(0, &params));

    // initAvoidance는 패턴 칸 1개 이상만 받고, 회피 설정을 UE 기본으로 되돌린다.
    CHECK(!crowd.initAvoidance(MaxCircles, MaxSegments, 0));
    REQUIRE(crowd.initAvoidance(MaxCircles, MaxSegments, 3));
    const dtObstacleAvoidanceParams* reset = crowd.getObstacleAvoidanceParams(0);
    REQUIRE(reset != nullptr);
    CHECK(reset->velBias == VelBias);
    CHECK(reset->weightDesVel == WeightDesVel);
    CHECK(reset->weightCurVel == WeightCurVel);
    CHECK(reset->weightSide == WeightSide);
    CHECK(reset->weightToi == WeightToi);
    CHECK(reset->horizTime == HorizTime);
    CHECK(reset->sideBiasThreshold == SideBiasThreshold);
    CHECK(reset->weightRightBias == 0.0f);
    CHECK(reset->patternIdx == DT_ADAPTIVE_SAMPLING_PATTERN);
    CHECK(reset->adaptiveDivs == DefaultAdaptiveDivs);
    CHECK(reset->adaptiveRings == DefaultAdaptiveRings);
    CHECK(reset->adaptiveDepth == DefaultAdaptiveDepth);
    params.patternIdx = 2;
    CHECK(crowd.setObstacleAvoidanceParams(0, &params));
    const float angles[1] = {0.5f};
    const float radii[1] = {0.25f};
    CHECK(crowd.setObstacleAvoidancePattern(2, angles, radii, 1));
    CHECK(!crowd.setObstacleAvoidancePattern(3, angles, radii, 1));
    float readAngle = 0.0f;
    float readRadius = 0.0f;
    int count = 0;
    REQUIRE(crowd.getObstacleAvoidancePattern(2, &readAngle, &readRadius, &count));
    CHECK(count == 1);
    CHECK(readAngle == angles[0]);
    CHECK(readRadius == radii[0]);

    // 범위 배수가 양수가 아니면 agent를 넣지 않고 매개변수를 바꾸지 않는다(UE는 0 나누기).
    dtCrowdAgentParams agentParams = AgentParams();
    const Vec3d at(AgentX, AgentY, 0.0);
    agentParams.avoidanceQueryMultiplier = 0.0f;
    CHECK(AddAgentAt(crowd, *state, at, agentParams) == -1);
    agentParams.avoidanceQueryMultiplier = -1.0f;
    CHECK(AddAgentAt(crowd, *state, at, agentParams) == -1);
    agentParams.avoidanceQueryMultiplier = DoubleRange;
    const int index = AddAgentAt(crowd, *state, at, agentParams);
    REQUIRE(index >= 0);
    agentParams.avoidanceQueryMultiplier = 0.0f;
    CHECK(!crowd.updateAgentParameters(index, &agentParams));
    CHECK(crowd.getAgent(index)->params.avoidanceQueryMultiplier == DoubleRange);

    // 회피 설정 번호도 칸 안이어야 한다(upstream·UE는 설정 배열 밖을 읽는다).
    agentParams.avoidanceQueryMultiplier = DoubleRange;
    agentParams.obstacleAvoidanceType = DT_CROWD_MAX_OBSTAVOIDANCE_PARAMS;
    CHECK(AddAgentAt(crowd, *state, at, agentParams) == -1);
    CHECK(!crowd.updateAgentParameters(index, &agentParams));
    CHECK(crowd.getAgent(index)->params.obstacleAvoidanceType == 0);
    agentParams.obstacleAvoidanceType = DT_CROWD_MAX_OBSTAVOIDANCE_PARAMS - 1;
    CHECK(crowd.updateAgentParameters(index, &agentParams));

    // 실패한 initAvoidance는 옛 질의(패턴 칸 3)와 설정을 남긴다. 시험은 인자 거부 경로다 — 새 질의
    // 할당·init 실패도 바꿔 끼우기 전에 돌아가지만 시험으로 일으킬 수 없다.
    CHECK(!crowd.initAvoidance(-1, MaxSegments, 1));
    CHECK(crowd.setObstacleAvoidanceParams(0, &params));
    CHECK(crowd.getObstacleAvoidanceParams(0)->patternIdx == 2);
    CHECK(crowd.setObstacleAvoidancePattern(2, angles, radii, 1));
}

TEST(NavCrowdAvoidance_GroupsFilterNeighboursPerAgent) {
    // 판정 주체는 이웃을 모으는 agent다: (나의 무시 & 이웃 group) ≠ 0이거나 (나의 피함 & 이웃
    // group) = 0이면 뺀다(무시가 우선).
    const NavMesh navMesh = NarrowCorridor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));

    dtCrowdAgentParams paramsA = AgentParams();
    paramsA.avoidanceGroup = GroupA;
    paramsA.groupsToIgnore = GroupB;
    dtCrowdAgentParams paramsB = AgentParams();
    paramsB.avoidanceGroup = GroupB;
    const int a = AddAgentAt(crowd, *state, Vec3d(AgentX, AgentY, 0.0), paramsA);
    const int b = AddAgentAt(crowd, *state, Vec3d(AgentX + SideOffset, AgentY, 0.0), paramsB);
    REQUIRE(a >= 0);
    REQUIRE(b >= 0);

    // A는 B group을 무시하고, B는 A를 피한다(비대칭).
    CHECK(ProximityNeighbours(crowd, a) == 0);
    CHECK(crowd.getAgent(b)->nneis == 1);

    // 피함에 B group이 없으면 뺀다.
    paramsA.groupsToIgnore = 0;
    paramsA.groupsToAvoid = GroupA;
    REQUIRE(crowd.updateAgentParameters(a, &paramsA));
    CHECK(ProximityNeighbours(crowd, a) == 0);
    paramsA.groupsToAvoid = GroupB;
    REQUIRE(crowd.updateAgentParameters(a, &paramsA));
    CHECK(ProximityNeighbours(crowd, a) == 1);
    CHECK(crowd.getAgent(a)->neis[0].idx == b);

    // 피함과 무시에 모두 있으면 무시가 이긴다.
    paramsA.groupsToIgnore = GroupB;
    REQUIRE(crowd.updateAgentParameters(a, &paramsA));
    CHECK(ProximityNeighbours(crowd, a) == 0);
}

TEST(NavCrowdAvoidance_BoundaryHeightEndFlagAndOrder) {
    // 좁은 복도 가운데 agent(Rocks y 13.7): 두 가장자리(±66)가 범위 100 안이다.
    const NavMesh navMesh = NarrowCorridor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    // 경계 갱신은 쓰기 가능한 질의를 받는다(crowd 질의는 const로만 보인다).
    NavQueryHolder queryHolder;
    REQUIRE(queryHolder.query != nullptr);
    REQUIRE(dtStatusSucceed(queryHolder.query->init(state->mesh, SearchNodes)));
    dtNavMeshQuery* query = queryHolder.query;
    dtPolyRef ref = 0;
    float pos[3];
    REQUIRE(Project(crowd, *state, state->filter, Vec3d(AgentX, AgentY, 0.0), &ref, pos));
    dtPolyRef endRef = 0;
    float endPos[3];
    REQUIRE(
        Project(crowd, *state, state->filter, Vec3d(AgentX, EndNearWallY, 0.0), &endRef, endPos));

    // 진행 방향 쪽 벽이 앞이다(점수 = 거리² × (1 − dot2D) × 0.5 — 옆 벽은 0, 반대 벽은 거리²).
    dtLocalBoundary boundary;
    const float sides[2] = {1.0f, -1.0f};
    for (const float side : sides) {
        const float moveDir[3] = {0.0f, 0.0f, side};
        boundary.update(ref, pos, BoundaryRange, false, endPos, moveDir, query, &state->filter);
        CHECK(MoveSideFirst(boundary, pos, side));
        for (int i = 0; i < boundary.getSegmentCount(); ++i) {
            CHECK(boundary.getSegmentFlags(i) == 0);
        }
    }

    // 끝 무시: endPos와 2차원 거리 < 범위 × 0.25인 선분만 표지가 붙는다. 진행 방향을 endPos 쪽
    // 벽으로 두어 그 벽 선분이 상한 8개 안에 먼저 든다.
    const float forward[3] = {0.0f, 0.0f, endPos[2] < pos[2] ? -1.0f : 1.0f};
    boundary.update(ref, pos, BoundaryRange, true, endPos, forward, query, &state->filter);
    const int count = boundary.getSegmentCount();
    REQUIRE(count > 0);
    int flagged = 0;
    for (int i = 0; i < count; ++i) {
        const float* s = boundary.getSegment(i);
        float t = 0.0f;
        const bool nearEnd =
            dtDistancePtSegSqr2D(endPos, s, s + 3, t) < IgnoreDistance * IgnoreDistance;
        CHECK(boundary.getSegmentFlags(i) == (nearEnd ? DT_CROWD_BOUNDARY_IGNORE : 0));
        flagged += nearEnd ? 1 : 0;
    }

    CHECK(flagged > 0);
    CHECK(flagged < count);

    // 끝 무시 거리 25 cm(범위 × 0.25) 판별: 진행 방향 쪽 첫 선분(agent 옆 — 수직 거리)에서 20 cm
    // 안쪽 endPos는 표지, 30 cm는 표지 없음.
    const float wallZ = boundary.getSegment(0)[2];
    const float inward = wallZ < pos[2] ? 1.0f : -1.0f;
    const float probes[2] = {IgnoreDistance - IgnoreMargin, IgnoreDistance + IgnoreMargin};
    for (const float probe : probes) {
        const float probeEnd[3] = {pos[0], pos[1], wallZ + inward * probe};
        boundary.update(ref, pos, BoundaryRange, true, probeEnd, forward, query, &state->filter);
        REQUIRE(boundary.getSegmentCount() > 0);
        REQUIRE(boundary.getSegment(0)[2] == wallZ);
        CHECK(boundary.getSegmentFlags(0) ==
              (probe < IgnoreDistance ? DT_CROWD_BOUNDARY_IGNORE : 0));
    }

    // 높이 한도: 선분 최근접점 높이와 50 cm 넘게 다르면 뺀다(2차원 거리는 같다).
    const float floorHeight = boundary.getSegment(0)[1];
    float raised[3] = {pos[0], floorHeight + KeptHeight, pos[2]};
    boundary.update(ref, raised, BoundaryRange, false, endPos, forward, query, &state->filter);
    CHECK(boundary.getSegmentCount() == count);
    raised[1] = floorHeight + DroppedHeight;
    boundary.update(ref, raised, BoundaryRange, false, endPos, forward, query, &state->filter);
    CHECK(boundary.getSegmentCount() == 0);
    raised[1] = floorHeight - DroppedHeight;
    boundary.update(ref, raised, BoundaryRange, false, endPos, forward, query, &state->filter);
    CHECK(boundary.getSegmentCount() == 0);
}

TEST(NavCrowdAvoidance_ProximityStepPassesPathEndToBoundary) {
    // 근접 단계가 경계에 넘기는 값: 마지막 모퉁이가 END면 끝 무시, endPos = 마지막 모퉁이(벽에서
    // 10 cm 목표), moveDir = 첫 모퉁이 − 위치. 범위는 agent 이웃 범위(408 — 끝 무시 거리 102)다.
    const NavMesh navMesh = NarrowCorridor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index = AddAgentAt(crowd, *state, Vec3d(AgentX, AgentY, 0.0), AgentParams());
    REQUIRE(index >= 0);
    REQUIRE(RequestTarget(crowd, *state, index, Vec3d(AgentX + TargetAhead, EndNearWallY, 0.0)));

    // 첫 Tick: 경로를 찾고 모퉁이를 구한다(경계는 모퉁이 전에 갱신된다).
    (void)crowd.cacheActiveAgents();
    crowd.updateStepPaths(StepSeconds, nullptr);
    crowd.updateStepProximityData(StepSeconds, nullptr);
    crowd.updateStepNextMovePoint(StepSeconds, nullptr);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_VALID);
    REQUIRE(agent->ncorners > 0);
    REQUIRE((agent->cornerFlags[agent->ncorners - 1] & DT_STRAIGHTPATH_END) != 0);

    // 경계를 비워 다음 근접 단계가 모퉁이로 다시 모으게 한다.
    crowd.getEditableAgent(index)->boundary.reset();
    (void)crowd.cacheActiveAgents();
    crowd.updateStepProximityData(StepSeconds, nullptr);

    const dtLocalBoundary& boundary = agent->boundary;
    const float* endPos = &agent->cornerVerts[(agent->ncorners - 1) * 3];
    float moveDir[3];
    dtVsub(moveDir, agent->cornerVerts, agent->npos);
    dtVnormalize(moveDir);
    const float ignoreDistance = CollisionQueryRange * 0.25f;
    int flagged = 0;
    float previousScore = -1.0f;
    REQUIRE(boundary.getSegmentCount() > 0);
    for (int i = 0; i < boundary.getSegmentCount(); ++i) {
        const float* s = boundary.getSegment(i);
        float t = 0.0f;
        const bool nearEnd =
            dtDistancePtSegSqr2D(endPos, s, s + 3, t) < ignoreDistance * ignoreDistance;
        CHECK(boundary.getSegmentFlags(i) == (nearEnd ? DT_CROWD_BOUNDARY_IGNORE : 0));
        flagged += nearEnd ? 1 : 0;

        // 정렬 점수 = 거리² × (1 − dot2D(최근접점 방향, moveDir)) × 0.5는 차례대로 커진다.
        const float distSqr = dtDistancePtSegSqr2D(agent->npos, s, s + 3, t);
        float closest[3];
        dtVlerp(closest, s, s + 3, t);
        float toSegment[3];
        dtVsub(toSegment, closest, agent->npos);
        dtVnormalize(toSegment);
        const float score = distSqr * (1.0f - dtVdot2D(toSegment, moveDir)) * 0.5f;
        CHECK(score >= previousScore - ScoreTolerance);
        previousScore = score;
    }

    CHECK(flagged > 0);
}

TEST(NavCrowdAvoidance_AvoidanceStepPassesRangeMultiplier) {
    // 회피 단계가 agent 범위 배수를 넘긴다: 사용자 표본 하나(정면)는 res + cr = 0.4 × 600 + 600 × 2
    // × 0.6 = 960이고 배수로 나눠 480 = dvel × 0.8이다(배수 1이면 600 = dvel). 벽은 진행 방향과
    // 나란해 표본에 닿지 않는다.
    const NavMesh navMesh = NarrowCorridor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const float angles[1] = {0.0f};
    const float radii[1] = {1.0f};
    REQUIRE(crowd.setObstacleAvoidancePattern(0, angles, radii, 1));
    const dtObstacleAvoidanceParams avoidance = AvoidanceParams(0, 1);
    REQUIRE(crowd.setObstacleAvoidanceParams(0, &avoidance));
    dtCrowdAgentParams params = AgentParams();
    params.updateFlags = DT_CROWD_OBSTACLE_AVOIDANCE;
    params.avoidanceQueryMultiplier = DoubleRange;
    const int index = AddAgentAt(crowd, *state, Vec3d(AgentX, AgentY, 0.0), params);
    REQUIRE(index >= 0);
    REQUIRE(RequestTarget(crowd, *state, index, Vec3d(AgentX + StraightAhead, AgentY, 0.0)));

    (void)crowd.cacheActiveAgents();
    crowd.updateStepPaths(StepSeconds, nullptr);
    crowd.updateStepProximityData(StepSeconds, nullptr);
    crowd.updateStepNextMovePoint(StepSeconds, nullptr);
    crowd.updateStepSteering(StepSeconds, nullptr);
    crowd.updateStepAvoidance(StepSeconds, nullptr);

    const dtCrowdAgent* agent = crowd.getAgent(index);
    REQUIRE(agent->targetState == DT_CROWDAGENT_TARGET_VALID);
    CHECK(Near(dtVlen(agent->dvel), FastSpeed));
    const double ratio = (VelBias + (1.0 - VelBias) * DoubleRange) / DoubleRange;
    for (int axis = 0; axis < 3; ++axis) {
        CHECK(Near(agent->nvel[axis], agent->dvel[axis] * ratio));
    }
}

} // namespace rocks::test::nav_crowd_avoidance_tests_file
