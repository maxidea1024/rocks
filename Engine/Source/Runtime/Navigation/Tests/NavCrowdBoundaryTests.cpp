// DetourCrowd Rocks.patch 5 시험이다(Docs/Design/Navigation 7.6·7.7절 NV7a4): Detour core 벽 수집
// (findWallsInNeighbourhood), 공유 경계(dtSharedBoundary)의 반경·재사용·청소·키, 경계 공유 update,
// crowd 근접 단계 배선, 칸 바꿔 쓰기 뒤 옛 벽 없음(NV7b2b2b). 값은 UE 규칙으로 손계산한다.
#include "../Private/NavDetourFilter.h"
#include "../Private/NavFilterCosts.h"
#include "NavCrowdTestSupport.h"
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Navigation/NavMeshGenerationSettings.h>
#include <Navigation/NavOffMeshLink.h>

#include <DetourAlloc.h>
#include <DetourCommon.h>
#include <DetourNavMeshBuilder.h>

namespace rocks::test::nav_crowd_boundary_tests_file {

using nav_crowd_test_support::CrowdHolder;
using nav_crowd_test_support::DefaultHeuristicScale;
using nav_crowd_test_support::Gate;
using nav_crowd_test_support::GateAreas;
using nav_crowd_test_support::Project;
using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;
using nav_test_geometry::BuildIn;

namespace {

constexpr float AgentRadius = 34.0f;            // cm
constexpr float AgentHeight = 144.0f;           // cm
constexpr float AgentMaxSpeed = 600.0f;         // cm/s
constexpr float AgentMaxAcceleration = 8000.0f; // cm/s²
constexpr float CollisionQueryRange = 408.0f;   // cm(반경 × 12)
constexpr float StepSeconds = 0.1f;
constexpr int MaxAgents = 4;
constexpr int SearchNodes = 2048;
constexpr int MaxWalls = 64;
constexpr int MaxPolys = 64;
constexpr float PositionTolerance = 1.0f; // cm(복셀 경계)
constexpr float ValueTolerance = 0.01f;

// 막힘 장면(작은 tile 300 cm): 바닥 x 0–1200·y ±300, 아래 줄 x 900–1200 상자가 Gate area다. 단일
// 기본 area filter면 Gate 다각형은 막힌 이웃이라 기본 다각형과 나누는 변이 벽이 된다.
constexpr double BlockLength = 1200.0;   // cm
constexpr double BlockHalfWidth = 300.0; // cm
constexpr double BlockGateX = 900.0;     // cm(Gate 상자 — area 경계는 복셀·tile 경계를 따른다)
constexpr double BlockCenterX = 750.0;   // cm
constexpr double BlockCenterY = -150.0;  // cm
constexpr float WideRadius = 400.0f;     // cm
constexpr float NarrowRadius = 100.0f;   // cm

// 넓은 바닥(기본 tile 1000 cm): x 0–3000·y ±300. tile 경계 1000 가까이의 중심은 다각형 둘을 모은다.
constexpr double WideLength = 3000.0; // cm
constexpr double LaneY = 13.7;        // cm(다각형 변 위를 피한다)
constexpr double NearTileX = 950.0;   // cm(다각형 경계 가까이 — 자료에 다각형이 여럿)
constexpr double FarX = 2800.0;       // cm
constexpr float CacheRange = 100.0f;  // cm(공유 반경 150)
constexpr float SharedRadius = CacheRange * 1.5f;
constexpr float CenterReuse = SharedRadius * 0.5f; // cm(재사용 중심 거리 상한 75)
constexpr float CenterStep = 0.5f;                 // cm(경계 넘김)
constexpr float RangeWithinTolerance = 133.0f;     // cm(공유 반경 199.5 — 차 49.5 < 50)
constexpr float RangeOverTolerance = 134.0f;       // cm(공유 반경 201 — 차 51)
constexpr double NeighbourGap = 40.0;              // cm(두 agent 사이)

// off-mesh 장면: 바닥 x 0–1000과 1300–2300을 link가 잇는다.
constexpr double LinkFloorEnd = 1000.0;   // cm
constexpr double LinkFloorStart = 1300.0; // cm
constexpr double LinkCenterX = 900.0;     // cm

// 공유 경계 청소: 0.5초에 첫 청소(다음 청소 2.5초), 그 뒤 1.5·1.0초.
constexpr float FirstTick = 0.5f;
constexpr float SecondTick = 1.5f;
constexpr float ThirdTick = 1.0f;
constexpr float HalfTick = 0.5f;

// 손으로 지은 두 tile navmesh(Detour 좌표): 왼쪽 tile은 사각형 하나, 오른쪽 tile은 z로 나뉜 사각형
// 둘이다. Recast 빌드는 tile 경계 변을 양쪽에서 맞춰 나누므로, 경계 link가 변 일부만 덮는 배치는
// 직접 짓는다.
constexpr float HandCell = 10.0f;                        // cm
constexpr unsigned short HandTileCells = 10;             // tile 한 변 cell 수
constexpr unsigned short HandSplitCell = 4;              // 오른쪽 tile을 나누는 z cell
constexpr float HandTileSize = HandCell * HandTileCells; // cm
constexpr float HandSplitZ = HandCell * HandSplitCell;   // cm
constexpr int HandVertsPerPoly = 6;
constexpr int HandMaxTiles = 4;
constexpr int HandMaxPolysPerTile = 4;
constexpr unsigned short HandNoVertex = 0xffff;   // Recast 다각형의 빈 정점 칸
constexpr unsigned short HandBorderEdge = 0x800f; // Recast 경계 변(이웃 없음)
constexpr unsigned short HandPortalMinX = 0x8000; // Recast tile 경계 변 x−
constexpr unsigned short HandPortalMaxX = 0x8002; // Recast tile 경계 변 x+
constexpr unsigned short HandPolyFlags = 1;
constexpr float HandAgentHeight = 100.0f; // cm
constexpr float HandAgentClimb = 10.0f;   // cm
constexpr float HandRadius = 300.0f;      // cm(두 tile 전체)

struct NavQueryHolder {
    dtNavMeshQuery* query = dtAllocNavMeshQuery();

    NavQueryHolder() noexcept = default;

    ~NavQueryHolder() {
        dtFreeNavMeshQuery(query);
    }

    NavQueryHolder(const NavQueryHolder&) = delete;
    NavQueryHolder& operator=(const NavQueryHolder&) = delete;
};

// 지정한 다각형 하나를 더 막는 filter다.
class ExcludingFilter : public dtQueryFilter {
public:
    dtPolyRef excluded = 0;

    bool passFilter(const dtPolyRef ref, const dtMeshTile* tile,
                    const dtPoly* poly) const override {
        return ref != excluded && dtQueryFilter::passFilter(ref, tile, poly);
    }
};

NavMesh BlockScene(const NavAreaTable& table) noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -BlockHalfWidth, BlockLength, BlockHalfWidth, 0.0);
    (void)geometry.AddBoxModifier(Box<double>(Vec3d(BlockGateX, -BlockHalfWidth - 100.0, -50.0),
                                              Vec3d(BlockLength + 100.0, 0.0, 50.0)),
                                  Transform(), Gate);
    NavMeshGenerationSettings generation;
    generation.tileSize = nav_crowd_test_support::GateTileSize;
    Result<NavMesh> built =
        BuildIn(geometry, Bounds(0.0, -BlockHalfWidth, -100.0, BlockLength, BlockHalfWidth, 400.0),
                NavAgentSettings{}, generation, table);
    if (!built) {
        return NavMesh();
    }

    return Move(built.Value());
}

NavMesh WideFloor() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -BlockHalfWidth, WideLength, BlockHalfWidth, 0.0);
    return BuildDefault(geometry,
                        Bounds(0.0, -BlockHalfWidth, -100.0, WideLength, BlockHalfWidth, 400.0));
}

NavMesh LinkScene() noexcept {
    NavGeometry geometry;
    (void)AddFloor(geometry, 0.0, -100.0, LinkFloorEnd, 100.0, 0.0);
    (void)AddFloor(geometry, LinkFloorStart, -100.0, LinkFloorStart + 1000.0, 100.0, 0.0);
    NavOffMeshLink link;
    link.start = Vec3d(LinkFloorEnd - 50.0, LaneY, 0.0);
    link.end = Vec3d(LinkFloorStart + 50.0, LaneY, 0.0);
    (void)geometry.AddLink(link);
    return BuildDefault(geometry,
                        Bounds(-100.0, -100.0, -100.0, LinkFloorStart + 1100.0, 100.0, 400.0));
}

bool InitQuery(NavQueryHolder& holder, const NavMesh::State& state) noexcept {
    return holder.query != nullptr && dtStatusSucceed(holder.query->init(state.mesh, SearchNodes));
}

// navmesh 기본 filter로 Rocks 점을 투영한다.
bool ProjectPoint(const dtNavMeshQuery& query, const NavMesh::State& state, const Vec3d& point,
                  dtPolyRef* ref, float* nearest) noexcept {
    float recast[3];
    navigation::ToRecastPoint(point, state.origin, recast);
    const float extent[3] = {nav_crowd_test_support::QueryExtentHorizontal,
                             nav_crowd_test_support::QueryExtentVertical,
                             nav_crowd_test_support::QueryExtentHorizontal};
    return dtStatusSucceed(query.findNearestPoly(recast, extent, &state.filter, ref, nearest)) &&
           *ref != 0;
}

unsigned char AreaOf(const NavMesh::State& state, dtPolyRef ref) noexcept {
    unsigned char area = 0;
    (void)state.mesh->getPolyArea(ref, &area);
    return area;
}

Vec3d ToRocks(const NavMesh::State& state, const float* point) noexcept {
    return navigation::FromRecastPoint(point, state.origin);
}

// 점이 다각형 변 위(2차원)에 있는가.
bool OnPolyBoundary(const dtMeshTile* tile, const dtPoly* poly, const float* point) noexcept {
    for (unsigned int j = 0; j < poly->vertCount; ++j) {
        const float* va = &tile->verts[poly->verts[j] * 3];
        const float* vb = &tile->verts[poly->verts[(j + 1) % poly->vertCount] * 3];
        float tseg = 0.0f;
        if (dtDistancePtSegSqr2D(point, va, vb, tseg) < PositionTolerance * PositionTolerance) {
            return true;
        }
    }

    return false;
}

bool OnPolyBoundary(const NavMesh::State& state, dtPolyRef ref, const float* point) noexcept {
    const dtMeshTile* tile = nullptr;
    const dtPoly* poly = nullptr;
    state.mesh->getTileAndPolyByRefUnsafe(ref, &tile, &poly);
    return OnPolyBoundary(tile, poly, point);
}

// 선분이 기본 area 다각형과 Gate 다각형이 함께 쓰는 변 위에 있는가(두 끝점이 양쪽 다각형 변 위).
bool OnGateLine(const NavMesh::State& state, const float* a, const float* b) noexcept {
    bool onGate = false;
    bool onDefault = false;
    const dtNavMesh* mesh = state.mesh;
    for (int t = 0; t < mesh->getMaxTiles(); ++t) {
        const dtMeshTile* tile = mesh->getTile(t);
        if (tile == nullptr || tile->header == nullptr) {
            continue;
        }

        for (int i = 0; i < tile->header->polyCount; ++i) {
            const dtPoly* poly = &tile->polys[i];
            if (poly->getType() != DT_POLYTYPE_GROUND || !OnPolyBoundary(tile, poly, a) ||
                !OnPolyBoundary(tile, poly, b)) {
                continue;
            }

            onGate = onGate || poly->getArea() == Gate;
            onDefault = onDefault || poly->getArea() == NavAreaDefault;
        }
    }

    return onGate && onDefault;
}

struct HandMesh {
    dtNavMesh* mesh = dtAllocNavMesh();

    HandMesh() noexcept = default;

    ~HandMesh() {
        dtFreeNavMesh(mesh);
    }

    HandMesh(const HandMesh&) = delete;
    HandMesh& operator=(const HandMesh&) = delete;
};

// cell 단위 Recast 다각형 자료로 tile (tileX, 0)을 더한다.
bool AddHandTile(dtNavMesh& mesh, int tileX, const unsigned short* verts, int vertCount,
                 const unsigned short* polys, int polyCount) noexcept {
    const unsigned short flags[HandMaxPolysPerTile] = {HandPolyFlags, HandPolyFlags, HandPolyFlags,
                                                       HandPolyFlags};
    const unsigned char areasOfPolys[HandMaxPolysPerTile] = {NavAreaDefault, NavAreaDefault,
                                                             NavAreaDefault, NavAreaDefault};
    dtNavMeshCreateParams params{};
    params.verts = verts;
    params.vertCount = vertCount;
    params.polys = polys;
    params.polyFlags = flags;
    params.polyAreas = areasOfPolys;
    params.polyCount = polyCount;
    params.nvp = HandVertsPerPoly;
    params.tileX = tileX;
    params.bmin[0] = static_cast<float>(tileX) * HandTileSize;
    params.bmax[0] = params.bmin[0] + HandTileSize;
    params.bmax[1] = HandCell;
    params.bmax[2] = HandTileSize;
    params.walkableHeight = HandAgentHeight;
    params.walkableClimb = HandAgentClimb;
    params.cs = HandCell;
    params.ch = HandCell;
    params.buildBvTree = true;
    unsigned char* data = nullptr;
    int dataSize = 0;
    if (!dtCreateNavMeshData(&params, &data, &dataSize)) {
        return false;
    }

    if (dtStatusFailed(mesh.addTile(data, dataSize, DT_TILE_FREE_DATA, 0, nullptr))) {
        dtFree(data);
        return false;
    }

    return true;
}

// 왼쪽 tile(x 0–100)은 사각형 하나, 오른쪽 tile(x 100–200)은 z 0–40·40–100 사각형 둘이다.
bool BuildHandMesh(dtNavMesh& mesh) noexcept {
    dtNavMeshParams params{};
    params.tileWidth = HandTileSize;
    params.tileHeight = HandTileSize;
    params.maxTiles = HandMaxTiles;
    params.maxPolys = HandMaxPolysPerTile;
    if (dtStatusFailed(mesh.init(&params))) {
        return false;
    }

    constexpr unsigned short N = HandTileCells;
    constexpr unsigned short S = HandSplitCell;
    const unsigned short leftVerts[] = {0, 0, N, N, 0, N, N, 0, 0, 0, 0, 0};
    const unsigned short leftPolys[] = {0,
                                        1,
                                        2,
                                        3,
                                        HandNoVertex,
                                        HandNoVertex,
                                        HandBorderEdge,
                                        HandPortalMaxX,
                                        HandBorderEdge,
                                        HandBorderEdge,
                                        HandNoVertex,
                                        HandNoVertex};
    const unsigned short rightVerts[] = {0, 0, N, N, 0, N, N, 0, S, 0, 0, S, N, 0, 0, 0, 0, 0};
    const unsigned short rightPolys[] = {0,
                                         1,
                                         2,
                                         3,
                                         HandNoVertex,
                                         HandNoVertex,
                                         HandBorderEdge,
                                         HandBorderEdge,
                                         1,
                                         HandPortalMinX,
                                         HandNoVertex,
                                         HandNoVertex,
                                         3,
                                         2,
                                         4,
                                         5,
                                         HandNoVertex,
                                         HandNoVertex,
                                         0,
                                         HandBorderEdge,
                                         HandBorderEdge,
                                         HandPortalMinX,
                                         HandNoVertex,
                                         HandNoVertex};
    return AddHandTile(mesh, 0, leftVerts, 4, leftPolys, 1) &&
           AddHandTile(mesh, 1, rightVerts, 6, rightPolys, 2);
}

struct Walls {
    dtPolyRef neis[MaxPolys];
    int neiCount = 0;
    float segments[MaxWalls * 6];
    dtPolyRef refs[MaxWalls * 2];
    int count = 0;
    dtStatus status = 0;
};

Walls FindWalls(const dtNavMeshQuery& query, dtPolyRef start, const float* center, float radius,
                const dtQueryFilter& filter, int maxNei = MaxPolys,
                int maxWalls = MaxWalls) noexcept {
    Walls walls;
    walls.status =
        query.findWallsInNeighbourhood(start, center, radius, &filter, walls.neis, &walls.neiCount,
                                       maxNei, walls.segments, walls.refs, &walls.count, maxWalls);
    return walls;
}

dtCrowdAgentParams AgentParams() noexcept {
    dtCrowdAgentParams params = nav_crowd_test_support::DefaultAgentParams();
    params.radius = AgentRadius;
    params.height = AgentHeight;
    params.maxAcceleration = AgentMaxAcceleration;
    params.maxSpeed = AgentMaxSpeed;
    params.collisionQueryRange = CollisionQueryRange;
    params.pathOptimizationRange = CollisionQueryRange;
    return params;
}

int AddAgentAt(dtCrowd& crowd, const NavMesh::State& state, const Vec3d& at) noexcept {
    dtPolyRef ref = 0;
    float point[3];
    if (!Project(crowd, state, state.filter, at, &ref, point)) {
        return -1;
    }

    const dtCrowdAgentParams params = AgentParams();
    return crowd.addAgent(point, &params, &state.filter, DefaultHeuristicScale(state));
}

int UsedSlots(const dtSharedBoundary& shared) noexcept {
    int used = 0;
    for (int i = 0; i < shared.getCapacity(); ++i) {
        used += shared.hasSample(i) ? 1 : 0;
    }

    return used;
}

// 공유 경계 안에 막힌 이웃이 neighbour인 벽이 있는가.
bool HasNeighbourEdge(const dtSharedBoundaryData& data, dtPolyRef neighbour) noexcept {
    for (int i = 0; i < data.nedges; ++i) {
        if (data.edges[i].p1 == neighbour) {
            return true;
        }
    }

    return false;
}

// 경계에 기본·Gate 다각형 사이 선분이 있는가.
bool BoundaryHasGateLine(const NavMesh::State& state, const dtLocalBoundary& boundary) noexcept {
    for (int i = 0; i < boundary.getSegmentCount(); ++i) {
        const float* segment = boundary.getSegment(i);
        if (OnGateLine(state, segment, segment + 3)) {
            return true;
        }
    }

    return false;
}

} // namespace

TEST(NavCrowdBoundary_WallsAtExcludedNeighbourAndHardEdges) {
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = BlockScene(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(InitQuery(holder, *state));
    dtPolyRef start = 0;
    float center[3];
    REQUIRE(ProjectPoint(*holder.query, *state, Vec3d(BlockCenterX, BlockCenterY, 0.0), &start,
                         center));
    REQUIRE(AreaOf(*state, start) == NavAreaDefault);

    // 기본 area만 지나는 filter: Gate 다각형은 들어가지 않고, 그 변(x 900의 겹친 구간)이 (현재,
    // Gate) 벽이다.
    dtCrowdSingleAreaFilter single;
    single.setArea(NavAreaDefault);
    const Walls blocked = FindWalls(*holder.query, start, center, WideRadius, single);
    REQUIRE(dtStatusSucceed(blocked.status));
    CHECK(!dtStatusDetail(blocked.status, DT_BUFFER_TOO_SMALL));
    CHECK(blocked.neis[0] == start);
    for (int i = 0; i < blocked.neiCount; ++i) {
        CHECK(AreaOf(*state, blocked.neis[i]) == NavAreaDefault);
    }

    int gateWalls = 0;
    int hardWalls = 0;
    for (int i = 0; i < blocked.count; ++i) {
        const float* a = &blocked.segments[i * 6];
        const float* b = a + 3;
        float tseg = 0.0f;
        CHECK(dtDistancePtSegSqr2D(center, a, b, tseg) <= WideRadius * WideRadius);
        const dtPolyRef p1 = blocked.refs[i * 2 + 1];
        if (p1 != 0) {
            CHECK(AreaOf(*state, p1) == Gate);
            CHECK(AreaOf(*state, blocked.refs[i * 2]) == NavAreaDefault);
            // 겹친 구간: 두 끝점이 두 다각형 변 위에 있다.
            CHECK(OnPolyBoundary(*state, blocked.refs[i * 2], a));
            CHECK(OnPolyBoundary(*state, blocked.refs[i * 2], b));
            CHECK(OnPolyBoundary(*state, p1, a));
            CHECK(OnPolyBoundary(*state, p1, b));
            CHECK(OnGateLine(*state, a, b));
            ++gateWalls;
        } else {
            ++hardWalls;
        }
    }

    CHECK(gateWalls > 0);
    CHECK(hardWalls > 0);

    // navmesh filter는 Gate를 지난다: 막힌 이웃 벽이 없고 Gate 다각형에 들어간다.
    const Walls open = FindWalls(*holder.query, start, center, WideRadius, state->filter);
    REQUIRE(dtStatusSucceed(open.status));
    bool enteredGate = false;
    for (int i = 0; i < open.neiCount; ++i) {
        enteredGate = enteredGate || AreaOf(*state, open.neis[i]) == Gate;
    }

    CHECK(enteredGate);
    for (int i = 0; i < open.count; ++i) {
        CHECK(open.refs[i * 2 + 1] == 0);
    }
}

TEST(NavCrowdBoundary_WallsClippedToSharedPart) {
    // tile 경계 변이 막힌 이웃과 일부만 맞닿으면 벽은 겹친 구간이다(UE: 이웃 변의 내 변 위 투영으로
    // 자른다). 왼쪽 사각형의 x 100 변(z 0–100) 중 막힌 위 사각형과의 z 40–100만 벽이다.
    HandMesh hand;
    REQUIRE(hand.mesh != nullptr);
    REQUIRE(BuildHandMesh(*hand.mesh));
    NavQueryHolder holder;
    REQUIRE(holder.query != nullptr);
    REQUIRE(dtStatusSucceed(holder.query->init(hand.mesh, SearchNodes)));
    const dtPolyRef left = hand.mesh->getPolyRefBase(hand.mesh->getTileAt(0, 0, 0));
    const dtPolyRef rightBase = hand.mesh->getPolyRefBase(hand.mesh->getTileAt(1, 0, 0));
    const dtPolyRef upper = rightBase;
    const dtPolyRef lower = rightBase | 1;
    const float center[3] = {HandTileSize * 0.5f, 0.0f, HandTileSize * 0.5f};

    ExcludingFilter filter;
    filter.excluded = upper;
    const Walls walls = FindWalls(*holder.query, left, center, HandRadius, filter);
    REQUIRE(dtStatusSucceed(walls.status));
    REQUIRE(walls.neiCount == 2);
    CHECK(walls.neis[1] == lower);
    int clipped = 0;
    for (int i = 0; i < walls.count; ++i) {
        // 지나는 아래 사각형과의 구간은 벽이 아니다.
        CHECK(walls.refs[i * 2 + 1] != lower);
        if (walls.refs[i * 2 + 1] != upper) {
            continue;
        }

        const float* a = &walls.segments[i * 6];
        const float* b = a + 3;
        if (walls.refs[i * 2] == left) {
            CHECK(math::Abs(a[0] - HandTileSize) < ValueTolerance);
            CHECK(math::Abs(b[0] - HandTileSize) < ValueTolerance);
            CHECK(math::Abs(dtMax(a[2], b[2]) - HandTileSize) < ValueTolerance);
            CHECK(math::Abs(dtMin(a[2], b[2]) - HandSplitZ) < ValueTolerance);
            ++clipped;
        }
    }

    CHECK(clipped == 1);
}

TEST(NavCrowdBoundary_WallsRadiusAndLimits) {
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = BlockScene(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(InitQuery(holder, *state));
    dtPolyRef start = 0;
    float center[3];
    REQUIRE(ProjectPoint(*holder.query, *state, Vec3d(BlockCenterX, BlockCenterY, 0.0), &start,
                         center));

    // 반경 100이면 포털(150 cm 밖)에 닿지 않아 시작 다각형만, 400이면 이웃까지 들어간다.
    const Walls narrow = FindWalls(*holder.query, start, center, NarrowRadius, state->filter);
    const Walls wide = FindWalls(*holder.query, start, center, WideRadius, state->filter);
    REQUIRE(dtStatusSucceed(narrow.status));
    REQUIRE(dtStatusSucceed(wide.status));
    CHECK(narrow.neiCount == 1);
    CHECK(wide.neiCount > 1);
    for (int i = 0; i < narrow.count; ++i) {
        float tseg = 0.0f;
        CHECK(dtDistancePtSegSqr2D(center, &narrow.segments[i * 6], &narrow.segments[i * 6 + 3],
                                   tseg) <= NarrowRadius * NarrowRadius);
    }

    // 상한을 넘으면 DT_BUFFER_TOO_SMALL이다(UE는 벽을 조용히 버린다).
    REQUIRE(wide.count > 1);
    const Walls fewWalls =
        FindWalls(*holder.query, start, center, WideRadius, state->filter, MaxPolys, 1);
    CHECK(fewWalls.count == 1);
    CHECK(dtStatusDetail(fewWalls.status, DT_BUFFER_TOO_SMALL));
    const Walls fewPolys = FindWalls(*holder.query, start, center, WideRadius, state->filter, 1);
    CHECK(fewPolys.neiCount == 1);
    CHECK(dtStatusDetail(fewPolys.status, DT_BUFFER_TOO_SMALL));
    CHECK(fewPolys.count == wide.count);

    // 잘못된 인자.
    CHECK(dtStatusFailed(FindWalls(*holder.query, 0, center, WideRadius, state->filter).status));
    CHECK(dtStatusFailed(FindWalls(*holder.query, start, center, -1.0f, state->filter).status));
}

TEST(NavCrowdBoundary_WallsSkipOffMeshNeighbours) {
    NavMesh navMesh = LinkScene();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(InitQuery(holder, *state));
    dtPolyRef start = 0;
    float center[3];
    REQUIRE(ProjectPoint(*holder.query, *state, Vec3d(LinkCenterX, LaneY, 0.0), &start, center));

    // link 연결 다각형으로는 들어가지 않는다: 건너편 바닥(x 1300 이상) 다각형이 없다.
    const Walls walls = FindWalls(*holder.query, start, center, WideRadius, state->filter);
    REQUIRE(dtStatusSucceed(walls.status));
    for (int i = 0; i < walls.neiCount; ++i) {
        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        state->mesh->getTileAndPolyByRefUnsafe(walls.neis[i], &tile, &poly);
        CHECK(poly->getType() == DT_POLYTYPE_GROUND);
        for (unsigned int v = 0; v < poly->vertCount; ++v) {
            CHECK(ToRocks(*state, &tile->verts[poly->verts[v] * 3]).x <=
                  LinkFloorEnd + PositionTolerance);
        }
    }

    for (int i = 0; i < walls.count * 2; ++i) {
        if (walls.refs[i] == 0) {
            continue;
        }

        const dtMeshTile* tile = nullptr;
        const dtPoly* poly = nullptr;
        state->mesh->getTileAndPolyByRefUnsafe(walls.refs[i], &tile, &poly);
        CHECK(poly->getType() == DT_POLYTYPE_GROUND);
    }
}

TEST(NavCrowdBoundary_SharedDataReuseRules) {
    NavMesh navMesh = WideFloor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(InitQuery(holder, *state));
    dtPolyRef ref = 0;
    float center[3];
    REQUIRE(ProjectPoint(*holder.query, *state, Vec3d(NearTileX, LaneY, 0.0), &ref, center));
    dtPolyRef farRef = 0;
    float far[3];
    REQUIRE(ProjectPoint(*holder.query, *state, Vec3d(FarX, LaneY, 0.0), &farRef, far));

    dtSharedBoundary shared;
    const int first = shared.cacheData(center, CacheRange, ref, holder.query, &state->filter);
    REQUIRE(first >= 0);
    const dtSharedBoundaryData& data = shared.getData(first);
    CHECK(math::Abs(data.radius - SharedRadius) < ValueTolerance);
    CHECK(dtVequal(data.center, center));
    CHECK(data.containsPoly(ref));
    CHECK(!data.containsPoly(farRef));

    // 중심 거리 ≤ 반경 × 0.5(75)면 다시 쓴다(74.5는 다시 쓰고 75.5는 새로 짓는다).
    float moved[3];
    dtVcopy(moved, center);
    moved[0] += CenterReuse - CenterStep;
    CHECK(shared.cacheData(moved, CacheRange, ref, holder.query, &state->filter) == first);
    moved[0] += 2.0f * CenterStep;
    const int beyond = shared.cacheData(moved, CacheRange, ref, holder.query, &state->filter);
    CHECK(beyond >= 0);
    CHECK(beyond != first);

    // 반경 차 < 50.
    CHECK(shared.cacheData(center, RangeWithinTolerance, ref, holder.query, &state->filter) ==
          first);
    const int wider =
        shared.cacheData(center, RangeOverTolerance, ref, holder.query, &state->filter);
    CHECK(wider >= 0);
    CHECK(wider != first);

    // 중심 다각형이 자료에 없으면 새로 짓는다.
    const int other = shared.cacheData(center, CacheRange, farRef, holder.query, &state->filter);
    CHECK(other >= 0);
    CHECK(other != first);

    // 키: 다른 filter, 단일 area는 따로다.
    dtQueryFilter otherFilter;
    const int byOtherFilter = shared.cacheData(center, CacheRange, ref, holder.query, &otherFilter);
    CHECK(byOtherFilter >= 0);
    CHECK(byOtherFilter != first);
    dtCrowdSingleAreaFilter single;
    single.setArea(NavAreaDefault);
    const int byArea =
        shared.cacheSingleAreaData(center, CacheRange, ref, holder.query, NavAreaDefault, &single);
    CHECK(byArea >= 0);
    CHECK(byArea != first);
    CHECK(byArea != byOtherFilter);
    CHECK(shared.getData(byArea).singleArea);
    CHECK(shared.cacheSingleAreaData(center, CacheRange, ref, holder.query, NavAreaDefault,
                                     &single) == byArea);
    CHECK(shared.cacheData(center, CacheRange, ref, holder.query, &state->filter) == first);

    // forgetFilter는 그 filter 키 자리만 비운다.
    shared.forgetFilter(&state->filter);
    CHECK(!shared.hasSample(first));
    CHECK(shared.hasSample(byOtherFilter));
    CHECK(shared.hasSample(byArea));

    // 중심 다각형이 filter를 지나지 못하면 −1이다.
    ExcludingFilter excluding;
    excluding.excluded = ref;
    CHECK(shared.cacheData(center, CacheRange, ref, holder.query, &excluding) == -1);
}

TEST(NavCrowdBoundary_SharedDataRebuiltWhenPolygonInvalid) {
    // 다각형 경계 가까이의 자료는 다각형이 여럿이다. 하나가 filter에서 빠지면 자료를 비우고 새로
    // 짓는다 — 새 자료는 그 다각형에 들어가지 않고 막힌 이웃 벽으로 본다.
    NavMesh navMesh = WideFloor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(InitQuery(holder, *state));
    dtPolyRef ref = 0;
    float center[3];
    REQUIRE(ProjectPoint(*holder.query, *state, Vec3d(NearTileX, LaneY, 0.0), &ref, center));

    dtSharedBoundary shared;
    ExcludingFilter filter;
    const int first = shared.cacheData(center, CacheRange, ref, holder.query, &filter);
    REQUIRE(first >= 0);
    const int polyCount = shared.getData(first).npolys;
    REQUIRE(polyCount >= 2);
    const dtPolyRef neighbour = shared.getData(first).polys[1];
    CHECK(!HasNeighbourEdge(shared.getData(first), neighbour));

    filter.excluded = neighbour;
    const int rebuilt = shared.cacheData(center, CacheRange, ref, holder.query, &filter);
    REQUIRE(rebuilt >= 0);
    CHECK(UsedSlots(shared) == 1);
    CHECK(shared.getData(rebuilt).npolys < polyCount);
    CHECK(!shared.getData(rebuilt).containsPoly(neighbour));
    CHECK(HasNeighbourEdge(shared.getData(rebuilt), neighbour));
}

TEST(NavCrowdBoundary_SharedDataClearedAfterTwoSeconds) {
    NavMesh navMesh = WideFloor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(InitQuery(holder, *state));
    dtPolyRef ref = 0;
    float center[3];
    REQUIRE(ProjectPoint(*holder.query, *state, Vec3d(NearTileX, LaneY, 0.0), &ref, center));

    // 0.5초: 첫 청소(다음 2.5초). 자료 A·B를 0.5초에 쓴다. 2.0초에 B만 다시 쓰면, 3.0초 청소에서
    // 마지막 사용 2.5초 전인 A만 빠진다(B는 1.0초 전).
    dtSharedBoundary shared;
    shared.tick(FirstTick);
    dtQueryFilter otherFilter;
    const int a = shared.cacheData(center, CacheRange, ref, holder.query, &state->filter);
    const int b = shared.cacheData(center, CacheRange, ref, holder.query, &otherFilter);
    REQUIRE(a >= 0);
    REQUIRE(b >= 0);
    shared.tick(SecondTick);
    CHECK(shared.hasSample(a));
    CHECK(shared.cacheData(center, CacheRange, ref, holder.query, &otherFilter) == b);
    shared.tick(ThirdTick);
    CHECK(!shared.hasSample(a));
    CHECK(shared.hasSample(b));
    CHECK(math::Abs(shared.getCurrentTime() - (FirstTick + SecondTick + ThirdTick)) <
          ValueTolerance);

    // 다음 청소는 5.0초다. C를 3.0초, D를 3.5초에 쓴다. 5.0초에는 C가 2.0초 묵었어도 청소 시각을
    // 넘지 않아(5.0 > 5.0 아님) 남는다. 5.5초 청소에서 정확히 2.0초 묵은 D(≥ 2초)와 C·B가 빠진다.
    dtQueryFilter thirdFilter;
    dtQueryFilter fourthFilter;
    const int c = shared.cacheData(center, CacheRange, ref, holder.query, &thirdFilter);
    REQUIRE(c >= 0);
    shared.tick(HalfTick);
    const int d = shared.cacheData(center, CacheRange, ref, holder.query, &fourthFilter);
    REQUIRE(d >= 0);
    shared.tick(SecondTick);
    CHECK(shared.hasSample(c));
    CHECK(shared.hasSample(d));
    CHECK(shared.hasSample(b));
    shared.tick(HalfTick);
    CHECK(!shared.hasSample(c));
    CHECK(!shared.hasSample(d));
    CHECK(!shared.hasSample(b));

    // clear는 자료와 시계를 지운다.
    REQUIRE(shared.cacheData(center, CacheRange, ref, holder.query, &state->filter) >= 0);
    shared.clear();
    CHECK(UsedSlots(shared) == 0);
    CHECK(shared.getCapacity() == 0);
    CHECK(shared.getCurrentTime() == 0.0f);
}

TEST(NavCrowdBoundary_LocalBoundaryFromSharedData) {
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = BlockScene(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    NavQueryHolder holder;
    REQUIRE(InitQuery(holder, *state));
    dtPolyRef start = 0;
    float center[3];
    REQUIRE(ProjectPoint(*holder.query, *state, Vec3d(BlockCenterX, BlockCenterY, 0.0), &start,
                         center));

    dtSharedBoundary shared;
    dtCrowdSingleAreaFilter single;
    single.setArea(NavAreaDefault);
    const int idx = shared.cacheSingleAreaData(center, CollisionQueryRange, start, holder.query,
                                               NavAreaDefault, &single);
    REQUIRE(idx >= 0);
    const dtSharedBoundaryData& data = shared.getData(idx);
    // 막힌 이웃 벽(기본 ↔ Gate)의 양쪽 다각형과 Gate 쪽만 모은다.
    dtPolyRef bothSides[MaxWalls * 2];
    dtPolyRef gateSides[MaxWalls];
    int bothCount = 0;
    int gateCount = 0;
    for (int i = 0; i < data.nedges; ++i) {
        if (data.edges[i].p1 != 0) {
            bothSides[bothCount++] = data.edges[i].p0;
            bothSides[bothCount++] = data.edges[i].p1;
            gateSides[gateCount++] = data.edges[i].p1;
        }
    }

    REQUIRE(gateCount > 0);
    const float toGate[3] = {-1.0f, 0.0f, 0.0f}; // Recast −x = Rocks +x

    // 통로에 양쪽 다각형이 모두 있을 때만 그 벽이 빠진다.
    dtLocalBoundary boundary;
    boundary.update(&shared, idx, center, CollisionQueryRange, false, center, nullptr, 0, toGate);
    CHECK(BoundaryHasGateLine(*state, boundary));
    CHECK(dtVequal(boundary.getCenter(), center));
    boundary.update(&shared, idx, center, CollisionQueryRange, false, center, gateSides, gateCount,
                    toGate);
    CHECK(BoundaryHasGateLine(*state, boundary));
    boundary.update(&shared, idx, center, CollisionQueryRange, false, center, bothSides, bothCount,
                    toGate);
    CHECK(!BoundaryHasGateLine(*state, boundary));
    const int count = boundary.getSegmentCount();

    // 자리가 없으면 그대로다.
    float elsewhere[3];
    dtVcopy(elsewhere, center);
    elsewhere[0] += 1.0f;
    boundary.update(&shared, -1, elsewhere, CollisionQueryRange, false, elsewhere, nullptr, 0,
                    toGate);
    CHECK(boundary.getSegmentCount() == count);
    CHECK(dtVequal(boundary.getCenter(), center));
}

TEST(NavCrowdBoundary_CrowdSharesDataAndUpdatesEveryStep) {
    NavMesh navMesh = WideFloor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int a = AddAgentAt(crowd, *state, Vec3d(NearTileX, LaneY, 0.0));
    const int b = AddAgentAt(crowd, *state, Vec3d(NearTileX - NeighbourGap, LaneY, 0.0));
    REQUIRE(a >= 0 && b >= 0);
    dtPolyRef targetRef = 0;
    float target[3];
    REQUIRE(Project(crowd, *state, state->filter, Vec3d(FarX, LaneY, 0.0), &targetRef, target));
    REQUIRE(crowd.requestMoveTarget(a, targetRef, target));

    // 가까운 두 agent는 자료 하나를 나눈다(같은 filter, 중심 40 cm < 306).
    for (int step = 0; step < 3; ++step) {
        (void)crowd.cacheActiveAgents();
        crowd.updateStepCorridor(StepSeconds, nullptr);
        crowd.updateStepPaths(StepSeconds, nullptr);
        crowd.updateStepProximityData(StepSeconds, nullptr);
        // 매 Tick 경계를 다시 고른다: 중심은 이번 위치다(움직임 60 cm < 범위 × 0.25 = 102여도).
        const dtCrowdAgent* agent = crowd.getAgent(a);
        CHECK(dtVequal(agent->boundary.getCenter(), agent->npos));
        CHECK(UsedSlots(*crowd.getSharedBoundary()) == 1);
        crowd.updateStepNextMovePoint(StepSeconds, nullptr);
        crowd.updateStepSteering(StepSeconds, nullptr);
        crowd.updateStepAvoidance(StepSeconds, nullptr);
        crowd.updateStepMove(StepSeconds, nullptr);
    }

    CHECK(math::Abs(crowd.getSharedBoundary()->getCurrentTime() - 3.0f * StepSeconds) <
          ValueTolerance);
}

TEST(NavCrowdBoundary_CrowdForgetsDataOfReplacedFilter) {
    // agent 하나의 칸이 새 filter를 받으면 옛·새 filter 키 자리를 비운다(푼 filter 주소의 새
    // filter가 옛 벽을 쓰지 않는다).
    NavMesh navMesh = WideFloor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index = AddAgentAt(crowd, *state, Vec3d(NearTileX, LaneY, 0.0));
    REQUIRE(index >= 0);
    (void)crowd.cacheActiveAgents();
    crowd.updateStepProximityData(StepSeconds, nullptr);
    REQUIRE(UsedSlots(*crowd.getSharedBoundary()) == 1);

    dtQueryFilter replacement;
    REQUIRE(crowd.updateAgentFilter(index, &replacement, DefaultHeuristicScale(*state)));
    CHECK(UsedSlots(*crowd.getSharedBoundary()) == 0);
}

TEST(NavCrowdBoundary_ReleaseFilterEmptiesSlot) {
    // releaseFilter는 칸 포인터를 비우고 그 filter 키 공유 경계 자리를 버린다(7.6절 NV7b2b1 — 같은
    // 주소에 다른 비용을 쓰기 전). 범위 밖 번호는 무시한다.
    NavMesh navMesh = WideFloor();
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    const int index = AddAgentAt(crowd, *state, Vec3d(NearTileX, LaneY, 0.0));
    REQUIRE(index >= 0);
    const int slot = crowd.getAgent(index)->params.queryFilterType;
    REQUIRE(crowd.getFilter(slot) == &state->filter);
    (void)crowd.cacheActiveAgents();
    crowd.updateStepProximityData(StepSeconds, nullptr);
    REQUIRE(UsedSlots(*crowd.getSharedBoundary()) == 1);

    crowd.releaseFilter(-1);
    crowd.releaseFilter(DT_CROWD_MAX_QUERY_FILTER_TYPE);
    CHECK(crowd.getFilter(slot) == &state->filter);
    CHECK(UsedSlots(*crowd.getSharedBoundary()) == 1);

    crowd.releaseFilter(slot);
    CHECK(crowd.getFilter(slot) == nullptr);
    CHECK(UsedSlots(*crowd.getSharedBoundary()) == 0);
    // 같은 주소를 다시 넘기면 빈 칸을 다시 고른다(옮기는 agent 자신의 칸).
    REQUIRE(crowd.updateAgentFilter(index, &state->filter, DefaultHeuristicScale(*state)));
    CHECK(crowd.getAgent(index)->params.queryFilterType == slot);
    CHECK(crowd.getFilter(slot) == &state->filter);
}

TEST(NavCrowdBoundary_CrowdSingleAreaWalls) {
    // 단일 area 가시면 공유 자료는 첫 다각형 area 키라 Gate와의 변이 벽이고, 아니면 agent filter라
    // 벽이 아니다.
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = BlockScene(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    const bool options[2] = {true, false};
    for (const bool singleArea : options) {
        const CrowdHolder holder;
        REQUIRE(holder.crowd != nullptr);
        dtCrowd& crowd = *holder.crowd;
        REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
        crowd.setSingleAreaVisibilityOptimization(singleArea);
        const int index = AddAgentAt(crowd, *state, Vec3d(BlockCenterX, BlockCenterY, 0.0));
        REQUIRE(index >= 0);
        (void)crowd.cacheActiveAgents();
        crowd.updateStepProximityData(StepSeconds, nullptr);

        const dtCrowdAgent* agent = crowd.getAgent(index);
        CHECK(BoundaryHasGateLine(*state, agent->boundary) == singleArea);
        const dtSharedBoundary* shared = crowd.getSharedBoundary();
        REQUIRE(UsedSlots(*shared) == 1);
        for (int i = 0; i < shared->getCapacity(); ++i) {
            if (shared->hasSample(i)) {
                CHECK(shared->getData(i).singleArea == singleArea);
            }
        }
    }
}

TEST(NavCrowdBoundary_ReusedSlotHasNoOldWalls) {
    // 관리자 칸 바꿔 쓰기(releaseFilter → 같은 사본에 새 비용 → updateAgentFilter — 7.6절 NV7b2b2b)
    // 뒤에는 같은 filter 주소의 옛 공유 자료를 쓰지 않는다: Gate를 막던 비용의 벽(기본 ↔ Gate)이
    // Gate를 지나는 비용에서는 없다. 단일 area 가시를 끈다(켜면 벽 키가 area라 filter와 무관하다).
    GateAreas areas;
    REQUIRE(areas.ready);
    NavMesh navMesh = BlockScene(areas.table);
    REQUIRE(navMesh.IsValid());
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    REQUIRE(state != nullptr);
    navigation::NavFilterCosts closed = state->filter.Costs();
    closed.Exclude(Gate);
    // 칸 사본은 crowd보다 오래 산다(먼저 선언).
    navigation::NavDetourFilter slotCopy;
    slotCopy.Assign(closed);
    const CrowdHolder holder;
    REQUIRE(holder.crowd != nullptr);
    dtCrowd& crowd = *holder.crowd;
    REQUIRE(crowd.init(MaxAgents, AgentRadius, state->mesh));
    crowd.setSingleAreaVisibilityOptimization(false);
    dtPolyRef ref = 0;
    float point[3];
    REQUIRE(Project(crowd, *state, slotCopy, Vec3d(BlockCenterX, BlockCenterY, 0.0), &ref, point));
    const dtCrowdAgentParams params = AgentParams();
    const float scale = DefaultHeuristicScale(*state);
    const int index = crowd.addAgent(point, &params, &slotCopy, scale);
    REQUIRE(index >= 0);
    const int slot = crowd.getAgent(index)->params.queryFilterType;
    (void)crowd.cacheActiveAgents();
    crowd.updateStepProximityData(StepSeconds, nullptr);
    const dtCrowdAgent* agent = crowd.getAgent(index);
    REQUIRE(BoundaryHasGateLine(*state, agent->boundary));

    crowd.releaseFilter(slot);
    slotCopy.Assign(state->filter.Costs());
    REQUIRE(crowd.updateAgentFilter(index, &slotCopy, scale));
    REQUIRE(agent->params.queryFilterType == slot);
    REQUIRE(crowd.getFilter(slot) == &slotCopy);
    (void)crowd.cacheActiveAgents();
    crowd.updateStepProximityData(StepSeconds, nullptr);
    CHECK(!BoundaryHasGateLine(*state, agent->boundary));
}

} // namespace rocks::test::nav_crowd_boundary_tests_file
