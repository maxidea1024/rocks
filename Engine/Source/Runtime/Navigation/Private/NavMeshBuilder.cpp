// navmesh tile 빌드(Docs/Design/Navigation 2.3절 — upstream Sample_TileMesh::buildTileMesh 순서,
// 결정 ND6).
#include <Navigation/NavMeshBuilder.h>

#include "NavAreaMarking.h"
#include "NavBoundsTiles.h"
#include "NavBoxCorners.h"
#include "NavBuildLimits.h"
#include "NavCoordinates.h"
#include "NavMeshState.h"
#include "NavTileContextState.h"
#include "NavTileRaster.h"
#include "NavTileSurface.h"
#include "NavValidation.h"
#include "NavigationLog.h"
#include "RecastLogContext.h"
#include "RecastRuntime.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Navigation/NavigationSettings.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Task/ParallelFor.h>
#include <Task/WorkerScheduler.h>
#include <string.h>

#include <DetourCommon.h>
#include <DetourNavMeshBuilder.h>
#include <Recast.h>

namespace rocks {

namespace {

// 한 tile 꼭짓점 상한이다(Detour 다각형 꼭짓점 번호 unsigned short).
constexpr int NavMaxTileVertices = 0xffff;
// heightfield 한 변 voxel 상한이다(UE MaxHeightfieldSize — RecastNavMeshGenerator.cpp:96. 넘으면
// Recast 안 int 넓이 계산이 넘칠 수 있다).
constexpr double NavMaxHeightfieldSize = 16381.0;

// 한 tile을 짓는 동안의 Recast 중간 결과다(끝나면 푼다).
struct NavTileWork {
    rcHeightfield* solid = nullptr;
    rcCompactHeightfield* compact = nullptr;
    rcContourSet* contours = nullptr;
    rcPolyMesh* polyMesh = nullptr;
    rcPolyMeshDetail* detailMesh = nullptr;

    NavTileWork() noexcept = default;
    NavTileWork(const NavTileWork&) = delete;
    NavTileWork& operator=(const NavTileWork&) = delete;

    ~NavTileWork() {
        rcFreeHeightField(solid);
        rcFreeCompactHeightfield(compact);
        rcFreeContourSet(contours);
        rcFreePolyMesh(polyMesh);
        rcFreePolyMeshDetail(detailMesh);
    }
};

// Recast 좌표로 바꾼 입력이다. triangleBounds·heightfieldBounds·cellBounds는 삼각형·heightfield·
// 인스턴스 칸마다 Recast x·z 경계(minX, minZ, maxX, maxZ)다.
struct NavRecastInput {
    NavRecastInput() noexcept
        : vertices(NavigationAllocator()), triangles(NavigationAllocator()),
          triangleBounds(NavigationAllocator()), heightfieldBounds(NavigationAllocator()),
          cellBounds(NavigationAllocator()), linkVerts(NavigationAllocator()),
          linkRadii(NavigationAllocator()), linkFlags(NavigationAllocator()),
          linkAreas(NavigationAllocator()), linkDirections(NavigationAllocator()),
          linkUserIds(NavigationAllocator()), linkOwners(NavigationAllocator()),
          linkSkips(NavigationAllocator()) {
    }

    Array<float> vertices;
    Array<int> triangles;
    Array<float> triangleBounds;
    Array<float> heightfieldBounds;
    // 칸 번호는 instancedSurfaces의 칸을 차례로 이어 센다(13.2절).
    Array<float> cellBounds;
    // 이 agent의 off-mesh link다(6.3.1절 NV6a1 — Detour 인자 배열 꼴, 입력 차례). linkVerts는
    // link마다 시작·끝 Recast 점(6 float), linkOwners는 NavOffMeshLink::owner다.
    Array<float> linkVerts;
    Array<float> linkRadii;
    Array<unsigned short> linkFlags;
    Array<unsigned char> linkAreas;
    Array<unsigned char> linkDirections;
    // smart link id다(NavOffMeshLink::userId — Detour offMeshConUserID, 6.11절).
    Array<unsigned int> linkUserIds;
    Array<uint32> linkOwners;
    // 0이 아니면 어느 tile에도 넣지 않고 보고하는 link다(NavLinkSkip — 6.3.1절 개정 54·55).
    Array<uint8> linkSkips;
};

// link를 뺀 사유다(linkSkips 값).
enum class NavLinkSkip : uint8 {
    Kept,
    // 끝점 tile이 시작점 tile과 같지도 이웃이지도 않다.
    SpansTiles,
    // 시작점이 빌드 높이 범위 ± (maxStepHeight + 2 × cellHeight) 밖이다(Detour도 담지 못한다 —
    // 끝 tile 자리 예약만 남아 증분·전체 byte가 달라지지 않게 뺀다).
    StartOffHeight,
};

// Recast 점 하나의 float 수다.
constexpr usize NavPointFloats = 3;
// off-mesh link 하나의 끝점 float 수다(시작·끝 Recast 점).
constexpr usize NavLinkFloats = 6;

// 입력 경계 하나의 float 수다(minX, minZ, maxX, maxZ).
constexpr usize NavBoundsFloats = 4;

// NavTileList 번호 배열의 범위다.
struct NavItemRange {
    usize first = 0;
    usize count = 0;
};

// 지을 tile 하나다. triangles·heightfields·cells는 NavTileList의 같은 이름 배열에서 이 tile 번호
// 범위다. data는 지은 Detour tile 데이터다(addTile이 넘겨받기 전까지 NavTileList가 푼다).
struct NavTileTask {
    int tx = 0;
    int ty = 0;
    NavItemRange triangles;
    NavItemRange heightfields;
    NavItemRange cells;
    unsigned char* data = nullptr;
    int dataSize = 0;
    // 짓는 데 걸린 시간이다(ROCKS_DEBUG_DRAWING이 0이면 0).
    uint64 buildNanoseconds = 0;
    // null이 아니면 형상 대신 이 표면에서 짓는다(빌린다).
    const navigation::NavTileSurface* source = nullptr;
    // 형상에서 지으며 만든 표면이다(plan.keepSurfaces일 때. 담을 것이 없으면 null).
    SharedPtr<const navigation::NavTileSurface> surface;
};

// 지을 tile 목록((ty, tx) 순서 — NV1 직렬 순서)과 tile별 삼각형·heightfield·인스턴스 칸
// 번호다.
struct NavTileList {
    NavTileList() noexcept
        : tasks(NavigationAllocator()), triangles(NavigationAllocator()),
          heightfields(NavigationAllocator()), cells(NavigationAllocator()),
          linkOwners(NavigationAllocator()), linkOwnerEnds(NavigationAllocator()) {
    }

    NavTileList(const NavTileList&) = delete;
    NavTileList& operator=(const NavTileList&) = delete;

    ~NavTileList() {
        for (NavTileTask& task : tasks) {
            dtFree(task.data);
        }
    }

    Array<NavTileTask> tasks;
    Array<uint32> triangles;
    Array<uint32> heightfields;
    Array<uint32> cells;
    // tile마다 담긴 off-mesh 연결의 owner다(연결 차례 — task i는 linkOwnerEnds[i - 1]부터
    // linkOwnerEnds[i] 앞까지). link가 없는 빌드면 둘 다 비어 있다.
    Array<uint32> linkOwners;
    Array<usize> linkOwnerEnds;
};

// tile 데이터 배치에서 정점·detail 정점·off-mesh 끝점 자리다(dtNavMesh::addTile과 같은 순서).
struct LevelTileFloats {
    usize verts = 0;
    usize vertFloats = 0;
    usize detailVerts = 0;
    usize detailVertFloats = 0;
    usize offMeshCons = 0;
    usize offMeshConCount = 0;
};

LevelTileFloats LevelTileFloatsOf(const dtMeshHeader& header) noexcept {
    const usize headerSize = static_cast<usize>(dtAlign4(sizeof(dtMeshHeader)));
    const usize vertsSize = static_cast<usize>(dtAlign4(sizeof(float) * 3 * header.vertCount));
    const usize polysSize = static_cast<usize>(dtAlign4(sizeof(dtPoly) * header.polyCount));
    const usize linksSize = static_cast<usize>(dtAlign4(sizeof(dtLink) * header.maxLinkCount));
    const usize detailMeshesSize =
        static_cast<usize>(dtAlign4(sizeof(dtPolyDetail) * header.detailMeshCount));
    const usize detailVertsSize =
        static_cast<usize>(dtAlign4(sizeof(float) * 3 * header.detailVertCount));
    const usize detailTrisSize =
        static_cast<usize>(dtAlign4(sizeof(unsigned char) * 4 * header.detailTriCount));
    const usize bvTreeSize = static_cast<usize>(dtAlign4(sizeof(dtBVNode) * header.bvNodeCount));
    LevelTileFloats floats;
    floats.verts = headerSize;
    floats.vertFloats = static_cast<usize>(header.vertCount) * 3;
    floats.detailVerts = headerSize + vertsSize + polysSize + linksSize + detailMeshesSize;
    floats.detailVertFloats = static_cast<usize>(header.detailVertCount) * 3;
    floats.offMeshCons = floats.detailVerts + detailVertsSize + detailTrisSize + bvTreeSize;
    floats.offMeshConCount = static_cast<usize>(header.offMeshConCount);
    return floats;
}

Result<NavMesh> BuildFailure(ErrorCode error) noexcept {
    return Result<NavMesh>::Failure(error);
}

// Recast 점의 tile 좌표다(Recast tile 번호 — 내림).
NavTileCoord RecastTileOf(const float* point, float tileWidth) noexcept {
    return {static_cast<int32>(math::Floor(static_cast<double>(point[0]) / tileWidth)),
            static_cast<int32>(math::Floor(static_cast<double>(point[2]) / tileWidth))};
}

// 끝점 tile이 시작점 tile과 같지도 이웃(8방향)이지도 않은지다(Detour는 그 tile과 이웃만 잇는다).
bool LinkSpansTiles(const float* points, float tileWidth) noexcept {
    const NavTileCoord start = RecastTileOf(points, tileWidth);
    const NavTileCoord end = RecastTileOf(points + NavPointFloats, tileWidth);
    const int64 dx = static_cast<int64>(end.x) - start.x;
    const int64 dy = static_cast<int64>(end.y) - start.y;
    return dx < -1 || dx > 1 || dy < -1 || dy > 1;
}

// agentIndex bit가 있는 off-mesh link를 Detour 인자 꼴로 바꾼다(6.3.1절 NV6a1). tile을 넘는 link와
// 시작점이 높이 범위 밖인 link는 linkSkips로 표시한다(개정 54·55). heightMargin은 plan 높이
// 범위 바깥 여유다(maxStepHeight + 2 × cellHeight). 실패: InvalidArgument(비유한 끝점·반경, area
// 표에 없는 area — Warning), OutOfMemory.
Result<void> ConvertLinks(const NavGeometry& geometry, const Vec3d& origin,
                          const navigation::NavBuildPlan& plan, double heightMargin,
                          const NavAreaTable& areas, uint32 agentIndex,
                          NavRecastInput& input) noexcept {
    // 마스크 bit 수가 지원 agent 상한을 담는다(그보다 큰 번호는 설정 검사가 막는다).
    static_assert(NavMaxSupportedAgents <= 32, "link agent masks are 32 bits");
    const uint32 agentBit = agentIndex < NavMaxSupportedAgents ? (1u << agentIndex) : 0u;
    usize count = 0;
    for (const NavOffMeshLink& link : geometry.links) {
        count += (link.agentMask & agentBit) != 0 ? 1u : 0u;
    }

    if (count == 0) {
        return Result<void>::Success();
    }

    if (!input.linkVerts.TryReserve(count * NavLinkFloats) || !input.linkRadii.TryReserve(count) ||
        !input.linkFlags.TryReserve(count) || !input.linkAreas.TryReserve(count) ||
        !input.linkDirections.TryReserve(count) || !input.linkUserIds.TryReserve(count) ||
        !input.linkOwners.TryReserve(count) || !input.linkSkips.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < geometry.links.Size(); ++i) {
        const NavOffMeshLink& link = geometry.links[i];
        if ((link.agentMask & agentBit) == 0) {
            continue;
        }

        float points[NavLinkFloats];
        navigation::ToRecastPoint(link.start, origin, points);
        navigation::ToRecastPoint(link.end, origin, points + NavPointFloats);
        const float radius = static_cast<float>(link.radius);
        bool finite = navigation::IsFiniteVector(link.start) &&
                      navigation::IsFiniteVector(link.end) && math::IsFinite(radius) &&
                      radius >= 0.0f;
        for (const float value : points) {
            finite = finite && math::IsFinite(value);
        }

        if (!finite) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh build rejected: navigation link {Index} is not finite", i);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (!areas.IsDefined(link.area)) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh build rejected: navigation link {Index} uses undefined area "
                         "{Area}",
                         i, link.area);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 용량을 잡았으므로 아래 추가는 실패하지 않는다.
        for (const float value : points) {
            (void)input.linkVerts.TryPushBack(value);
        }

        (void)input.linkRadii.TryPushBack(radius);
        (void)input.linkFlags.TryPushBack(areas.Flags(link.area));
        (void)input.linkAreas.TryPushBack(link.area);
        (void)input.linkDirections.TryPushBack(link.bidirectional ? 1 : 0);
        (void)input.linkUserIds.TryPushBack(link.userId);
        (void)input.linkOwners.TryPushBack(link.owner);
        const double startHeight = static_cast<double>(points[1]);
        NavLinkSkip skip = NavLinkSkip::Kept;
        if (LinkSpansTiles(points, plan.tileWidth)) {
            skip = NavLinkSkip::SpansTiles;
        } else if (startHeight < static_cast<double>(plan.minHeight) - heightMargin ||
                   startHeight > static_cast<double>(plan.maxHeight) + heightMargin) {
            skip = NavLinkSkip::StartOffHeight;
        }

        (void)input.linkSkips.TryPushBack(static_cast<uint8>(skip));
    }

    return Result<void>::Success();
}

Result<void> ConvertInput(const NavGeometry& geometry, const Vec3d& origin,
                          NavRecastInput& input) noexcept {
    const usize vertexCount = geometry.vertices.Size();
    const usize indexCount = geometry.indices.Size();
    if (indexCount % 3 != 0 || vertexCount > static_cast<usize>(NumericLimits<int>::Max()) / 3 ||
        indexCount > static_cast<usize>(NumericLimits<int>::Max())) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: index count {Indices} is not a multiple of 3 or the "
                     "geometry is too large",
                     indexCount);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!input.vertices.TryResize(vertexCount * 3) || !input.triangles.TryResize(indexCount) ||
        !input.triangleBounds.TryResize(indexCount / 3 * 4)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < vertexCount; ++i) {
        float* out = &input.vertices[i * 3];
        navigation::ToRecastPoint(geometry.vertices[i], origin, out);
        if (!navigation::IsFiniteVector(geometry.vertices[i]) || !math::IsFinite(out[0]) ||
            !math::IsFinite(out[1]) || !math::IsFinite(out[2])) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh build rejected: vertex {Index} is not finite", i);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize t = 0; t < indexCount / 3; ++t) {
        uint32 corner[3];
        for (usize k = 0; k < 3; ++k) {
            corner[k] = geometry.indices[t * 3 + k];
            if (corner[k] >= vertexCount) {
                Log::Warning(navigation::LogNavigation,
                             "Navmesh build rejected: index {Index} is out of range", corner[k]);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        // 손잡이가 바뀌므로 감김을 뒤집는다(1.3절 — (i0, i1, i2) → (i0, i2, i1)).
        input.triangles[t * 3 + 0] = static_cast<int>(corner[0]);
        input.triangles[t * 3 + 1] = static_cast<int>(corner[2]);
        input.triangles[t * 3 + 2] = static_cast<int>(corner[1]);
        float* bounds = &input.triangleBounds[t * 4];
        bounds[0] = bounds[2] = input.vertices[corner[0] * 3 + 0];
        bounds[1] = bounds[3] = input.vertices[corner[0] * 3 + 2];
        for (usize k = 1; k < 3; ++k) {
            const float x = input.vertices[corner[k] * 3 + 0];
            const float z = input.vertices[corner[k] * 3 + 2];
            bounds[0] = math::Min(bounds[0], x);
            bounds[1] = math::Min(bounds[1], z);
            bounds[2] = math::Max(bounds[2], x);
            bounds[3] = math::Max(bounds[3], z);
        }
    }

    return Result<void>::Success();
}

// heightfield마다 상자 꼭짓점의 Recast x·z 경계를 구한다. 한 cell 넓힌다(샘플의 float 반올림이
// 꼭짓점 상자를 조금 넘을 수 있다). 실패: InvalidArgument(비유한 꼭짓점 — Warning), OutOfMemory.
Result<void> ConvertHeightfields(const NavGeometry& geometry, const Vec3d& origin, float cellSize,
                                 NavRecastInput& input) noexcept {
    if (!input.heightfieldBounds.TryResize(geometry.heightfields.Size() * NavBoundsFloats)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize i = 0; i < geometry.heightfields.Size(); ++i) {
        const NavHeightfield& field = geometry.heightfields[i];
        bool finite = true;
        bool first = true;
        float* bounds = &input.heightfieldBounds[i * NavBoundsFloats];
        navigation::ForEachCorner(field.localBounds, [&](const Vec3d& corner) noexcept {
            const Vec3d world = field.ToWorld(corner);
            float point[NavPointFloats];
            navigation::ToRecastPoint(world, origin, point);
            finite = finite && navigation::IsFiniteVector(world) && math::IsFinite(point[0]) &&
                     math::IsFinite(point[1]) && math::IsFinite(point[2]);
            bounds[0] = first ? point[0] : math::Min(bounds[0], point[0]);
            bounds[1] = first ? point[2] : math::Min(bounds[1], point[2]);
            bounds[2] = first ? point[0] : math::Max(bounds[2], point[0]);
            bounds[3] = first ? point[2] : math::Max(bounds[3], point[2]);
            first = false;
        });
        if (!finite) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh build rejected: heightfield {Index} is not finite", i);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        bounds[0] -= cellSize;
        bounds[1] -= cellSize;
        bounds[2] += cellSize;
        bounds[3] += cellSize;
    }

    return Result<void>::Success();
}

// 인스턴스 칸마다 월드 상자의 Recast x·z 경계를 구한다. heightfield처럼 한 cell 넓힌다. 상자는
// NavInstancedSurface가 유한하고 float에 드는 것만 남겼다. 실패: OutOfMemory.
Result<void> ConvertInstanceCells(const NavGeometry& geometry, const Vec3d& origin, float cellSize,
                                  NavRecastInput& input) noexcept {
    usize count = 0;
    for (const SharedPtr<const NavInstancedSurface>& surface : geometry.instancedSurfaces) {
        count += surface->cells.Size();
    }

    if (count > static_cast<usize>(NumericLimits<uint32>::Max()) ||
        !input.cellBounds.TryResize(count * NavBoundsFloats)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize next = 0;
    for (const SharedPtr<const NavInstancedSurface>& surface : geometry.instancedSurfaces) {
        for (const NavInstanceCell& cell : surface->cells) {
            // Recast 축은 Rocks와 부호가 반대라 최소와 최대가 바뀐다.
            float low[NavPointFloats];
            float high[NavPointFloats];
            navigation::ToRecastPoint(cell.bounds.max, origin, low);
            navigation::ToRecastPoint(cell.bounds.min, origin, high);
            input.cellBounds[next++] = low[0] - cellSize;
            input.cellBounds[next++] = low[2] - cellSize;
            input.cellBounds[next++] = high[0] + cellSize;
            input.cellBounds[next++] = high[2] + cellSize;
        }
    }

    return Result<void>::Success();
}

// 설정을 Recast voxel 값으로 바꾼다. voxel 값은 double로 먼저 재고 Recast 한도(span
// 높이·heightfield 크기)를 넘으면 거부한다(int 변환 넘침·조용한 잘림 대신 — 결정 ND5).
Result<void> MakeConfig(const NavAgentSettings& agent, const NavMeshGenerationSettings& generation,
                        navigation::NavBuildPlan& plan) noexcept {
    rcConfig& config = plan.config;
    const float cs = generation.cellSize;
    const float ch = generation.cellHeight;
    const double walkableHeight = math::Ceil(static_cast<double>(agent.height) / ch);
    const double walkableClimb = math::Ceil(static_cast<double>(agent.maxStepHeight) / ch);
    const double walkableRadius = math::Ceil(static_cast<double>(agent.radius) / cs);
    const double tileVoxels =
        math::Max(math::Trunc(static_cast<double>(generation.tileSize) / cs), 1.0);
    const double heightfieldSize =
        tileVoxels + 2.0 * (walkableRadius + navigation::NavBorderPadding);
    if (walkableHeight > navigation::NavMaxSpanHeight ||
        walkableClimb > navigation::NavMaxSpanHeight || heightfieldSize > NavMaxHeightfieldSize) {
        Log::Warning(
            navigation::LogNavigation,
            "Navmesh build rejected: agent height {Height}, step {Step} or tile heightfield "
            "size {Size} voxels exceed the Recast limits (span {SpanLimit}, size {SizeLimit})",
            walkableHeight, walkableClimb, heightfieldSize, navigation::NavMaxSpanHeight,
            NavMaxHeightfieldSize);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    config.cs = cs;
    config.ch = ch;
    config.walkableSlopeAngle = agent.maxSlope;
    config.walkableHeight = static_cast<int>(walkableHeight);
    config.walkableClimb = static_cast<int>(walkableClimb);
    config.walkableRadius = static_cast<int>(walkableRadius);
    config.maxEdgeLen = static_cast<int>(navigation::NavMaxEdgeLengthWorld / cs);
    config.maxSimplificationError = generation.maxSimplificationError;
    const float minRegion = generation.minRegionArea / cs;
    const float mergeRegion = generation.mergeRegionSize / cs;
    config.minRegionArea = static_cast<int>(minRegion * minRegion);
    config.mergeRegionArea = static_cast<int>(mergeRegion * mergeRegion);
    config.maxVertsPerPoly = navigation::NavMaxVertsPerPoly;
    config.tileSize = static_cast<int>(tileVoxels);
    config.borderSize = config.walkableRadius + navigation::NavBorderPadding;
    config.width = config.tileSize + config.borderSize * 2;
    config.height = config.tileSize + config.borderSize * 2;
    config.detailSampleDist = navigation::NavDetailSampleDistance;
    config.detailSampleMaxError = navigation::NavDetailSampleMaxError;
    plan.tileWidth = static_cast<float>(config.tileSize) * cs;

    if (config.tileSize == 1) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh tile size {TileSize} is not larger than the cell size {CellSize}: "
                     "tiles are one voxel wide",
                     generation.tileSize, cs);
    }

    // 단 높이가 경사를 한 cell 오르기에 낮으면 경사에 구멍이 난다(UE 생성기 로그와 같은 판정).
    const float slopeRise = cs * math::Tan(math::DegreesToRadians(agent.maxSlope));
    if (static_cast<int>(math::Ceil(slopeRise / ch)) > config.walkableClimb) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh agent max step height {StepHeight} is too low to climb the max slope "
                     "{Slope} over one cell: slopes may get holes",
                     agent.maxStepHeight, agent.maxSlope);
    }

    return Result<void>::Success();
}

// 넓힌 경계 상자(Recast min x·y·z, max x·y·z)가 점을 품는지 본다.
bool InsideFilterBox(const float* box, float x, float y, float z) noexcept {
    return x >= box[0] && x <= box[3] && y >= box[1] && y <= box[4] && z >= box[2] && z <= box[5];
}

// 빌드 경계(agent 반경만큼 넓힌 상자들) 밖 span을 걸을 수 없게 표시한다(UE ApplyVoxelFilter —
// RecastNavMeshGenerator.cpp:2282–2356, bPerformVoxelFiltering 기본 참). span의 두 모서리(아래
// 앞·위 뒤)가 tile과 겹치는 넓힌 경계 모두의 밖일 때만 지운다. 넓힌 만큼은 뒤의 침식이 깎으므로
// navmesh 가장자리가 경계에 온다.
void FilterOutsideBounds(rcHeightfield& solid, const navigation::NavBuildPlan& plan,
                         Span<const uint32> boxes) noexcept {
    for (int y = 0; y < solid.height; ++y) {
        for (int x = 0; x < solid.width; ++x) {
            const float x0 = solid.bmin[0] + static_cast<float>(x) * solid.cs;
            const float z0 = solid.bmin[2] + static_cast<float>(y) * solid.cs;
            for (rcSpan* span = solid.spans[x + y * solid.width]; span != nullptr;
                 span = span->next) {
                if (span->area == RC_NULL_AREA) {
                    continue;
                }

                const float low = solid.bmin[1] + static_cast<float>(span->smin) * solid.ch;
                const float high = solid.bmin[1] + static_cast<float>(span->smax) * solid.ch;
                bool inside = false;
                for (const uint32 box : boxes) {
                    const float* bounds = &plan.filterBounds[box * navigation::NavFilterBoxFloats];
                    if (InsideFilterBox(bounds, x0, low, z0) ||
                        InsideFilterBox(bounds, x0 + solid.cs, high, z0 + solid.cs)) {
                        inside = true;
                        break;
                    }
                }

                if (!inside) {
                    span->area = RC_NULL_AREA;
                }
            }
        }
    }
}

// Recast 단계 실패다(대개 할당 실패 — 원인은 Recast 로그). 그 navmesh는 만들지 않는다.
ErrorCode StepFailed(const char* step, int tx, int ty) noexcept {
    Log::Error(navigation::LogNavigation,
               "Navmesh tile ({TileX}, {TileY}) build failed at {Step} (see Navigation.Recast)", tx,
               ty, StringView(step, strlen(step)));
    return ErrorCode::OutOfMemory;
}

// tile 입력 범위·dirty tile 고르기의 XY 여유다(cm): float 반올림 한 cell과 modifier가 agent
// 반경으로 넓어지는 최대 거리(NavGrowMiterFactor × r — 4.10절 NV4a3a 리뷰 M1).
double TileInputMargin(const navigation::NavBuildPlan& plan,
                       const NavAgentSettings& agent) noexcept {
    return static_cast<double>(plan.config.cs) +
           navigation::NavGrowMiterFactor * static_cast<double>(agent.radius);
}

// tile (tx, ty)의 Recast heightfield 범위(가장자리 borderSize·cs 포함)다.
void TileRecastBounds(int tx, int ty, const navigation::NavBuildPlan& plan, float* bmin,
                      float* bmax) noexcept {
    const float border = static_cast<float>(plan.config.borderSize) * plan.config.cs;
    bmin[0] = static_cast<float>(tx) * plan.tileWidth - border;
    bmin[1] = plan.minHeight;
    bmin[2] = static_cast<float>(ty) * plan.tileWidth - border;
    bmax[0] = static_cast<float>(tx + 1) * plan.tileWidth + border;
    bmax[1] = plan.maxHeight;
    bmax[2] = static_cast<float>(ty + 1) * plan.tileWidth + border;
}

// 입력 x·z 경계(minX, minZ, maxX, maxZ)가 tile 범위와 겹치는지 본다(경계 닿음 포함).
bool BoundsTouchTile(const float* bounds, const float* bmin, const float* bmax) noexcept {
    return bounds[0] <= bmax[0] && bounds[2] >= bmin[0] && bounds[1] <= bmax[2] &&
           bounds[3] >= bmin[2];
}

bool TileBefore(const NavTileTask& a, const NavTileTask& b) noexcept {
    return a.ty != b.ty ? a.ty < b.ty : a.tx < b.tx;
}

// 빌드 경계 하나의 넓힌 거르기 상자(Recast 좌표 — NavFilterBoxFloats개)를 out 뒤에 더한다. 자리는
// 부른 쪽이 잡는다.
void AppendFilterBox(const Box<double>& box, const navigation::NavBoundsTiles& range,
                     const Vec3d& origin, double filterMargin, Array<float>& out) noexcept {
    const float filter[navigation::NavFilterBoxFloats] = {
        static_cast<float>(range.minX - filterMargin),
        static_cast<float>(box.min.z - origin.z - filterMargin),
        static_cast<float>(range.minZ - filterMargin),
        static_cast<float>(range.maxX + filterMargin),
        static_cast<float>(box.max.z - origin.z + filterMargin),
        static_cast<float>(range.maxZ + filterMargin)};
    for (const float value : filter) {
        (void)out.TryPushBack(value);
    }
}

// 거르기 상자 여유(cm — agent 반경 cell)다.
double FilterMargin(const navigation::NavBuildPlan& plan) noexcept {
    return static_cast<double>(plan.config.walkableRadius) * static_cast<double>(plan.config.cs);
}

int ClampTile(double tile, int minimum, int maximum) noexcept {
    return static_cast<int>(
        math::Clamp(tile, static_cast<double>(minimum), static_cast<double>(maximum)));
}

// 입력 번호를 tile마다 나눈다(tasks[i].*range가 numbers 범위, 번호 오름차순). itemBounds는 입력
// (삼각형이나 heightfield)마다 Recast x·z 경계다. 후보 tile은 경계를 borderSize·cs만큼 넓혀 tile
// 격자로 센다(float 반올림에 한 칸 여유). 겹침 판정은 tile 빌드와 같은 float 범위다. 후보가 지을
// tile보다 많으면(넓은 입력) 지을 tile을 차례로 본다.
Result<void> BucketItems(const navigation::NavBuildPlan& plan, Span<const float> itemBounds,
                         Array<NavTileTask>& tasks, NavItemRange NavTileTask::* range,
                         Array<uint32>& numbers) noexcept {
    if (tasks.IsEmpty()) {
        return Result<void>::Success();
    }

    const Span<const NavTileTask> sorted(tasks.Data(), tasks.Size());
    int minTileX = tasks[0].tx;
    int maxTileX = tasks[0].tx;
    for (const NavTileTask& task : tasks) {
        minTileX = math::Min(minTileX, task.tx);
        maxTileX = math::Max(maxTileX, task.tx);
    }

    const int minTileY = tasks[0].ty;
    const int maxTileY = tasks[tasks.Size() - 1].ty;
    const double border =
        static_cast<double>(plan.config.borderSize) * static_cast<double>(plan.config.cs);
    const double width = static_cast<double>(plan.tileWidth);
    const usize itemCount = itemBounds.Size() / NavBoundsFloats;

    auto visit = [&](usize item, auto&& onTile) noexcept {
        const float* bounds = &itemBounds[item * NavBoundsFloats];
        const double firstX = math::Floor((static_cast<double>(bounds[0]) - border) / width) - 1.0;
        const double lastX = math::Floor((static_cast<double>(bounds[2]) + border) / width) + 1.0;
        const double firstY = math::Floor((static_cast<double>(bounds[1]) - border) / width) - 1.0;
        const double lastY = math::Floor((static_cast<double>(bounds[3]) + border) / width) + 1.0;
        if (lastX < minTileX || firstX > maxTileX || lastY < minTileY || firstY > maxTileY) {
            return;
        }

        const int x0 = ClampTile(firstX, minTileX, maxTileX);
        const int x1 = ClampTile(lastX, minTileX, maxTileX);
        const int y0 = ClampTile(firstY, minTileY, maxTileY);
        const int y1 = ClampTile(lastY, minTileY, maxTileY);
        float bmin[3];
        float bmax[3];
        auto touch = [&](usize index) noexcept {
            TileRecastBounds(tasks[index].tx, tasks[index].ty, plan, bmin, bmax);
            if (BoundsTouchTile(bounds, bmin, bmax)) {
                onTile(index);
            }
        };

        const double candidates =
            (static_cast<double>(x1 - x0) + 1.0) * (static_cast<double>(y1 - y0) + 1.0);
        if (candidates > static_cast<double>(tasks.Size())) {
            for (usize index = 0; index < tasks.Size(); ++index) {
                const NavTileTask& task = tasks[index];
                if (task.tx >= x0 && task.tx <= x1 && task.ty >= y0 && task.ty <= y1) {
                    touch(index);
                }
            }

            return;
        }

        for (int ty = y0; ty <= y1; ++ty) {
            for (int tx = x0; tx <= x1; ++tx) {
                NavTileTask key;
                key.tx = tx;
                key.ty = ty;
                const usize index = algo::LowerBound(
                    sorted, key, [](const NavTileTask& a, const NavTileTask& b) noexcept {
                        return TileBefore(a, b);
                    });
                if (index < tasks.Size() && tasks[index].tx == tx && tasks[index].ty == ty) {
                    touch(index);
                }
            }
        }
    };

    usize total = 0;
    for (usize item = 0; item < itemCount; ++item) {
        visit(item, [&](usize index) noexcept {
            ++(tasks[index].*range).count;
            ++total;
        });
    }

    if (!numbers.TryResize(total)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize offset = 0;
    for (NavTileTask& task : tasks) {
        (task.*range).first = offset;
        offset += (task.*range).count;
        (task.*range).count = 0;
    }

    for (usize item = 0; item < itemCount; ++item) {
        visit(item, [&](usize index) noexcept {
            NavItemRange& items = tasks[index].*range;
            numbers[items.first + items.count] = static_cast<uint32>(item);
            ++items.count;
        });
    }

    return Result<void>::Success();
}

// 한 batch의 tile 작업 buffer다(batch 안 tile마다 다시 쓴다).
struct NavTileBuffers {
    NavTileBuffers() noexcept
        : boxes(NavigationAllocator()), linkVerts(NavigationAllocator()),
          linkRadii(NavigationAllocator()), linkFlags(NavigationAllocator()),
          linkAreas(NavigationAllocator()), linkDirections(NavigationAllocator()),
          linkUserIds(NavigationAllocator()) {
    }

    navigation::NavTileRasterBuffers raster;
    navigation::NavTileSurfaceBuffers surface;
    Array<uint32> boxes;
    // 이 tile에 넘길 off-mesh link다(NavRecastInput link 배열에서 고른 것 — Detour 인자).
    Array<float> linkVerts;
    Array<float> linkRadii;
    Array<unsigned short> linkFlags;
    Array<unsigned char> linkAreas;
    Array<unsigned char> linkDirections;
    Array<unsigned int> linkUserIds;
};

// 점이 Recast x·z 범위(경계 포함) 안인지다.
bool InsideXz(const float* point, const float* bmin, const float* bmax) noexcept {
    return point[0] >= bmin[0] && point[0] <= bmax[0] && point[2] >= bmin[2] && point[2] <= bmax[2];
}

// tile heightfield 범위(가장자리 포함)에 시작점이나 끝점이 드는 link를 Detour 인자로 모은다(6.3.1절
// — 끝점 tile은 link 자리 예약 몫이고, 시작점이 이 tile이 아닌 연결은 Detour가 담지 않는다).
ErrorCode SelectTileLinks(const NavRecastInput& input, const float* bmin, const float* bmax,
                          NavTileBuffers& buffers) noexcept {
    buffers.linkVerts.Clear();
    buffers.linkRadii.Clear();
    buffers.linkFlags.Clear();
    buffers.linkAreas.Clear();
    buffers.linkDirections.Clear();
    buffers.linkUserIds.Clear();
    for (usize i = 0; i < input.linkOwners.Size(); ++i) {
        const float* points = &input.linkVerts[i * NavLinkFloats];
        if (input.linkSkips[i] != static_cast<uint8>(NavLinkSkip::Kept) ||
            (!InsideXz(points, bmin, bmax) && !InsideXz(points + NavPointFloats, bmin, bmax))) {
            continue;
        }

        if (!buffers.linkVerts.TryAppend(Span<const float>(points, NavLinkFloats)) ||
            !buffers.linkRadii.TryPushBack(input.linkRadii[i]) ||
            !buffers.linkFlags.TryPushBack(input.linkFlags[i]) ||
            !buffers.linkAreas.TryPushBack(input.linkAreas[i]) ||
            !buffers.linkDirections.TryPushBack(input.linkDirections[i]) ||
            !buffers.linkUserIds.TryPushBack(input.linkUserIds[i])) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

// tile의 형상을 침식까지 지어 work.compact에 둔다(modifier를 칠하기 앞 — 14.5절).
ErrorCode BuildTileGround(int tx, int ty, const rcConfig& config,
                          const navigation::NavBuildPlan& plan,
                          const navigation::NavTileRasterInput& surface, rcContext& context,
                          NavTileBuffers& buffers, NavTileWork& work) noexcept {
    // tile과 겹치는 넓힌 경계만 거르기에 쓴다(UE도 tile과 겹치는 경계 목록을 본다).
    buffers.boxes.Clear();
    const usize boxCount = plan.filterBounds.Size() / navigation::NavFilterBoxFloats;
    for (usize box = 0; box < boxCount; ++box) {
        const float* bounds = &plan.filterBounds[box * navigation::NavFilterBoxFloats];
        if (bounds[0] <= config.bmax[0] && bounds[3] >= config.bmin[0] &&
            bounds[2] <= config.bmax[2] && bounds[5] >= config.bmin[2] &&
            !buffers.boxes.TryPushBack(static_cast<uint32>(box))) {
            return ErrorCode::OutOfMemory;
        }
    }

    work.solid = rcAllocHeightfield();
    if (work.solid == nullptr ||
        !rcCreateHeightfield(&context, *work.solid, config.width, config.height, config.bmin,
                             config.bmax, config.cs, config.ch)) {
        return StepFailed("heightfield", tx, ty);
    }

    if (navigation::RasterizeTileInput(context, config, surface, buffers.raster, *work.solid) !=
        ErrorCode::None) {
        return StepFailed("rasterize", tx, ty);
    }

    FilterOutsideBounds(*work.solid, plan, buffers.boxes.View());
    rcFilterLowHangingWalkableObstacles(&context, config.walkableClimb, *work.solid);
    rcFilterLedgeSpans(&context, config.walkableHeight, config.walkableClimb, *work.solid);
    rcFilterWalkableLowHeightSpans(&context, config.walkableHeight, *work.solid);

    work.compact = rcAllocCompactHeightfield();
    if (work.compact == nullptr ||
        !rcBuildCompactHeightfield(&context, config.walkableHeight, config.walkableClimb,
                                   *work.solid, *work.compact)) {
        return StepFailed("compact heightfield", tx, ty);
    }

    rcFreeHeightField(work.solid);
    work.solid = nullptr;
    if (!rcErodeWalkableArea(&context, config.walkableRadius, *work.compact)) {
        return StepFailed("erode", tx, ty);
    }

    return ErrorCode::None;
}

// 저장한 표면을 work.compact에 되살린다. config의 높이 범위를 표면의 것으로 바꾼다.
ErrorCode LoadTileGround(const NavTileTask& task, NavTileBuffers& buffers, rcConfig& config,
                         NavTileWork& work) noexcept {
    config.bmin[1] = task.source->minHeight;
    config.bmax[1] = task.source->maxHeight;
    work.compact = rcAllocCompactHeightfield();
    if (work.compact == nullptr) {
        return StepFailed("compact heightfield", task.tx, task.ty);
    }

    return navigation::LoadTileSurface(*task.source, config, buffers.surface, *work.compact);
}

// tile 하나를 지어 task.data에 Detour tile 데이터를 둔다. 다각형이 없으면 data는 null이다(빈 tile —
// 오류 아님). 다른 tile과 공유하는 것은 읽기만 하므로 worker에서 동시에 불러도 된다.
ErrorCode BuildTile(NavTileTask& task, const navigation::NavBuildPlan& plan,
                    const NavRecastInput& input, const navigation::NavTileRasterInput& surface,
                    const NavAgentSettings& agent, NavRegionPartitioning partitioning,
                    const navigation::NavMarkPlan& marks, const NavAreaTable& areaTable,
                    rcContext& context, NavTileBuffers& buffers) noexcept {
    if (task.source == nullptr && surface.triangleNumbers.IsEmpty() &&
        surface.heightfieldNumbers.IsEmpty() && surface.cellNumbers.IsEmpty()) {
        return ErrorCode::None;
    }

    const int tx = task.tx;
    const int ty = task.ty;
    rcConfig config = plan.config;
    TileRecastBounds(tx, ty, plan, config.bmin, config.bmax);

    NavTileWork work;
    if (task.source != nullptr) {
        if (const ErrorCode loaded = LoadTileGround(task, buffers, config, work);
            loaded != ErrorCode::None) {
            return loaded;
        }
    } else {
        if (const ErrorCode ground =
                BuildTileGround(tx, ty, config, plan, surface, context, buffers, work);
            ground != ErrorCode::None) {
            return ground;
        }

        if (plan.keepSurfaces) {
            if (const ErrorCode stored =
                    navigation::StoreTileSurface(*work.compact, config.borderSize, config.bmin[1],
                                                 config.bmax[1], buffers.surface, task.surface);
                stored != ErrorCode::None) {
                return StepFailed("tile surface", tx, ty);
            }
        }
    }

    // area modifier를 칠할 순서대로 칠한다(2.6절 — 분할 전).
    for (const navigation::NavMarkModifier& modifier : marks.modifiers) {
        if (navigation::ModifierTouchesTile(modifier, config.bmin, config.bmax)) {
            navigation::MarkAreaModifier(modifier, marks, *work.compact);
        }
    }

    bool partitioned = false;
    switch (partitioning) {
    case NavRegionPartitioning::Watershed:
        partitioned = rcBuildDistanceField(&context, *work.compact) &&
                      rcBuildRegions(&context, *work.compact, config.borderSize,
                                     config.minRegionArea, config.mergeRegionArea);
        break;
    case NavRegionPartitioning::Monotone:
        partitioned = rcBuildRegionsMonotone(&context, *work.compact, config.borderSize,
                                             config.minRegionArea, config.mergeRegionArea);
        break;
    case NavRegionPartitioning::Layers:
        partitioned =
            rcBuildLayerRegions(&context, *work.compact, config.borderSize, config.minRegionArea);
        break;
    }

    if (!partitioned) {
        return StepFailed("regions", tx, ty);
    }

    work.contours = rcAllocContourSet();
    if (work.contours == nullptr ||
        !rcBuildContours(&context, *work.compact, config.maxSimplificationError, config.maxEdgeLen,
                         *work.contours)) {
        return StepFailed("contours", tx, ty);
    }

    if (work.contours->nconts == 0) {
        return ErrorCode::None;
    }

    work.polyMesh = rcAllocPolyMesh();
    if (work.polyMesh == nullptr ||
        !rcBuildPolyMesh(&context, *work.contours, config.maxVertsPerPoly, *work.polyMesh)) {
        return StepFailed("poly mesh", tx, ty);
    }

    if (work.polyMesh->npolys == 0) {
        return ErrorCode::None;
    }

    work.detailMesh = rcAllocPolyMeshDetail();
    if (work.detailMesh == nullptr ||
        !rcBuildPolyMeshDetail(&context, *work.polyMesh, *work.compact, config.detailSampleDist,
                               config.detailSampleMaxError, *work.detailMesh)) {
        return StepFailed("detail mesh", tx, ty);
    }

    if (work.polyMesh->nverts >= NavMaxTileVertices) {
        Log::Error(navigation::LogNavigation,
                   "Navmesh tile ({TileX}, {TileY}) has {Vertices} vertices (limit {Limit}): "
                   "reduce the tile size",
                   tx, ty, work.polyMesh->nverts, NavMaxTileVertices);
        return ErrorCode::InvalidArgument;
    }

    // area는 그대로 둔다(Recast 걸을 수 있음 63 = Default), flag는 area 표의 area flag다.
    for (int i = 0; i < work.polyMesh->npolys; ++i) {
        work.polyMesh->flags[i] = areaTable.Flags(work.polyMesh->areas[i]);
    }

    dtNavMeshCreateParams params;
    memset(&params, 0, sizeof(params));
    params.verts = work.polyMesh->verts;
    params.vertCount = work.polyMesh->nverts;
    params.polys = work.polyMesh->polys;
    params.polyAreas = work.polyMesh->areas;
    params.polyFlags = work.polyMesh->flags;
    params.polyCount = work.polyMesh->npolys;
    params.nvp = work.polyMesh->nvp;
    params.detailMeshes = work.detailMesh->meshes;
    params.detailVerts = work.detailMesh->verts;
    params.detailVertsCount = work.detailMesh->nverts;
    params.detailTris = work.detailMesh->tris;
    params.detailTriCount = work.detailMesh->ntris;
    params.walkableHeight = agent.height;
    params.walkableRadius = agent.radius;
    params.walkableClimb = agent.maxStepHeight;
    params.tileX = tx;
    params.tileY = ty;
    params.tileLayer = 0;
    rcVcopy(params.bmin, work.polyMesh->bmin);
    rcVcopy(params.bmax, work.polyMesh->bmax);
    params.cs = config.cs;
    params.ch = config.ch;
    params.buildBvTree = true;
    if (const ErrorCode selected = SelectTileLinks(input, config.bmin, config.bmax, buffers);
        selected != ErrorCode::None) {
        return selected;
    }

    params.offMeshConVerts = buffers.linkVerts.Data();
    params.offMeshConRad = buffers.linkRadii.Data();
    params.offMeshConFlags = buffers.linkFlags.Data();
    params.offMeshConAreas = buffers.linkAreas.Data();
    params.offMeshConDir = buffers.linkDirections.Data();
    params.offMeshConUserID = buffers.linkUserIds.Data();
    params.offMeshConCount = static_cast<int>(buffers.linkRadii.Size());

    if (!dtCreateNavMeshData(&params, &task.data, &task.dataSize)) {
        task.data = nullptr;
        return StepFailed("tile data", tx, ty);
    }

    return ErrorCode::None;
}

Result<void> RejectBounds(const char* reason) noexcept {
    Log::Warning(navigation::LogNavigation, "Navmesh build rejected: {Reason}",
                 StringView(reason, strlen(reason)));
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// 경계들이 덮는 tile을 tasks 뒤에 (y, x) 순서로 더한다(겹친 경계는 한 번). 범위 검사는 부른 쪽이
// 한다.
Result<void> ListTiles(Span<const Box<double>> bounds, const Vec3d& origin, double tileWidth,
                       Array<NavTileTask>& tasks) noexcept {
    double requested = 0.0;
    for (const Box<double>& box : bounds) {
        const navigation::NavBoundsTiles range = navigation::TilesOf(box, origin, tileWidth);
        requested += (range.lastX - range.firstX + 1.0) * (range.lastY - range.firstY + 1.0);
    }

    if (!tasks.TryReserve(tasks.Size() + static_cast<usize>(requested))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const Box<double>& box : bounds) {
        const navigation::NavBoundsTiles range = navigation::TilesOf(box, origin, tileWidth);
        for (int ty = static_cast<int>(range.firstY); ty <= static_cast<int>(range.lastY); ++ty) {
            for (int tx = static_cast<int>(range.firstX); tx <= static_cast<int>(range.lastX);
                 ++tx) {
                NavTileTask task;
                task.tx = tx;
                task.ty = ty;
                (void)tasks.TryPushBack(task);
            }
        }
    }

    // 겹친 경계가 함께 덮는 tile은 한 번만 짓는다.
    algo::Sort(tasks.View(), [](const NavTileTask& a, const NavTileTask& b) noexcept {
        return TileBefore(a, b);
    });
    usize unique = 0;
    for (usize i = 0; i < tasks.Size(); ++i) {
        if (unique == 0 || TileBefore(tasks[unique - 1], tasks[i])) {
            tasks[unique++] = tasks[i];
        }
    }

    (void)tasks.TryResize(unique);
    return Result<void>::Success();
}

// 처음 빌드의 문맥(Recast 설정·tile 폭·높이 범위·넓힌 경계 상자·원점)과 경계 tile 목록을 만든다.
// 오류는 Build와 같다(Warning).
Result<void> PlanBuild(Span<const Box<double>> bounds, const NavAgentSettings& agent,
                       const NavMeshGenerationSettings& generation, navigation::NavBuildPlan& plan,
                       Vec3d& origin, NavTileList& tiles) noexcept {
    if (bounds.IsEmpty()) {
        return RejectBounds("no build bounds were given");
    }

    Box<double> united = bounds[0];
    for (const Box<double>& box : bounds) {
        if (!box.IsValid()) {
            return RejectBounds("a build bounds box is empty or not finite");
        }

        united.min = Vec3d(math::Min(united.min.x, box.min.x), math::Min(united.min.y, box.min.y),
                           math::Min(united.min.z, box.min.z));
        united.max = Vec3d(math::Max(united.max.x, box.max.x), math::Max(united.max.y, box.max.y),
                           math::Max(united.max.z, box.max.z));
    }

    if (Result<void> configured = MakeConfig(agent, generation, plan); !configured) {
        return configured;
    }

    // 높이 범위가 span 높이 한도를 넘으면 위쪽 형상이 소리 없이 잘리므로 거부한다(UE는 span 높이를
    // 29 bit로 넓혀 쓴다 — upstream은 13 bit). 경계 여럿이면 합 상자의 높이다.
    const double heightVoxels = (united.max.z - united.min.z) / generation.cellHeight;
    if (heightVoxels > navigation::NavMaxSpanHeight) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: the bounds are {Voxels} cells high (limit {Limit})",
                     heightVoxels, navigation::NavMaxSpanHeight);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 원점: 합 상자 중심을 tile 격자(X·Y)와 cell 높이(Z)에 맞춘 점(1.3절).
    const double tileWidth = static_cast<double>(plan.tileWidth);
    const double cellHeight = static_cast<double>(generation.cellHeight);
    const Vec3d center = (united.min + united.max) * 0.5;
    origin = Vec3d(math::Floor(center.x / tileWidth + 0.5) * tileWidth,
                   math::Floor(center.y / tileWidth + 0.5) * tileWidth,
                   math::Floor(center.z / cellHeight + 0.5) * cellHeight);
    plan.minHeight = static_cast<float>(united.min.z - origin.z);
    plan.maxHeight = static_cast<float>(united.max.z - origin.z);

    // 경계마다 넓힌 거르기 상자와 tile 범위다. tile 수는 경계마다 더한 값으로 한도를 본다.
    const double filterMargin = FilterMargin(plan);
    if (!plan.filterBounds.TryReserve(bounds.Size() * navigation::NavFilterBoxFloats)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const double border = navigation::TileBorder(plan);
    double requestedTiles = 0.0;
    for (const Box<double>& box : bounds) {
        const navigation::NavBoundsTiles range = navigation::TilesOf(box, origin, tileWidth);
        if (!navigation::TileRangeInLimits(range, tileWidth, border)) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh build rejected: a build bounds box reaches farther than "
                         "{Limit} cm from the navmesh origin (float precision limit)",
                         navigation::NavMaxRecastCoordinate);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        AppendFilterBox(box, range, origin, filterMargin, plan.filterBounds);
        requestedTiles += (range.lastX - range.firstX + 1.0) * (range.lastY - range.firstY + 1.0);
    }

    if (requestedTiles > static_cast<double>(navigation::NavMaxTiles)) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: the bounds need {Tiles} tiles (limit {Limit})",
                     requestedTiles, navigation::NavMaxTiles);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return ListTiles(bounds, origin, tileWidth, tiles.tasks);
}

// 시작점이 tile x·z 범위 안인지다(Detour classifyOffMeshPoint가 0xff — 상한은 밖).
bool StartsInTile(const float* start, const float* bmin, const float* bmax) noexcept {
    return start[0] >= bmin[0] && start[0] < bmax[0] && start[2] >= bmin[2] && start[2] < bmax[2];
}

// tile에 담긴 연결을 link 번호에 표시한다. Detour는 고른 link 가운데 시작점이 이 tile인 것을 입력
// 차례로 담고 시작점 float를 그대로 복사하므로, 연결마다 차례로 시작점이 같은 다음 link를
// 찾는다(시작 점이 같은 link는 함께 담기거나 함께 버려진다). 담긴 연결의 owner를 owners 뒤에
// 더한다. 실패: OutOfMemory.
Result<void> MarkStoredLinks(const NavRecastInput& input, const NavTileTask& task,
                             Array<uint8>& stored, Array<uint32>& owners) noexcept {
    dtMeshHeader header;
    memcpy(&header, task.data, sizeof(header));
    const usize cons = LevelTileFloatsOf(header).offMeshCons;
    const usize linkCount = input.linkOwners.Size();
    usize link = 0;
    for (int c = 0; c < header.offMeshConCount; ++c) {
        dtOffMeshConnection con;
        memcpy(&con, task.data + cons + static_cast<usize>(c) * sizeof(con), sizeof(con));
        while (link < linkCount) {
            const float* point = &input.linkVerts[link * NavLinkFloats];
            if (con.pos[0] == point[0] && con.pos[1] == point[1] && con.pos[2] == point[2]) {
                break;
            }

            ++link;
        }

        if (link < linkCount) {
            stored[link] = 1;
            if (!owners.TryPushBack(input.linkOwners[link])) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            ++link;
        }
    }

    return Result<void>::Success();
}

// 지은 tile 어디에도 담기지 않은 link를 dropped 뒤에 더하고 tile마다 담긴 연결의 owner를
// tiles.linkOwners에 남긴다(6.2절 ND26 — 담은 tile을 표시하므로
// 내림 tile과 header 범위의 float 경계 차이가 없다). reportOutside(전체 빌드)면 담기지 않은 link
// 모두다 (경계 밖 시작점 포함). 아니면(tile 다시 짓기) 그 tile에서 시작하는 것만이다: 다각형 있는
// tile은 header 범위로 Detour와 같이, 빈 tile은 내림 tile로 본다.
Result<void> CollectDroppedLinks(const NavRecastInput& input, NavTileList& tiles, float tileWidth,
                                 bool reportOutside, Array<NavDroppedLink>& dropped) noexcept {
    const usize linkCount = input.linkOwners.Size();
    if (linkCount == 0) {
        return Result<void>::Success();
    }

    Array<uint8> stored(NavigationAllocator());
    if (!stored.TryResize(linkCount)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    memset(stored.Data(), 0, stored.Size());
    if (!tiles.linkOwnerEnds.TryReserve(tiles.tasks.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const NavTileTask& task : tiles.tasks) {
        if (task.data != nullptr) {
            if (Result<void> marked = MarkStoredLinks(input, task, stored, tiles.linkOwners);
                !marked) {
                return marked;
            }
        }

        (void)tiles.linkOwnerEnds.TryPushBack(tiles.linkOwners.Size());
    }

    for (usize i = 0; i < linkCount; ++i) {
        if (stored[i] != 0) {
            continue;
        }

        const float* start = &input.linkVerts[i * NavLinkFloats];
        const NavTileCoord tile = RecastTileOf(start, tileWidth);
        bool report = reportOutside;
        for (usize t = 0; !report && t < tiles.tasks.Size(); ++t) {
            const NavTileTask& task = tiles.tasks[t];
            if (task.data == nullptr) {
                report = tile == NavTileCoord{task.tx, task.ty};
            } else {
                dtMeshHeader header;
                memcpy(&header, task.data, sizeof(header));
                report = StartsInTile(start, header.bmin, header.bmax);
            }
        }

        if (!report) {
            continue;
        }

        NavDroppedLink link;
        link.owner = input.linkOwners[i];
        link.tile = tile;
        link.reason = input.linkSkips[i] == static_cast<uint8>(NavLinkSkip::SpansTiles)
                          ? NavDroppedLinkReason::SpansTiles
                          : NavDroppedLinkReason::StartOffNavmesh;
        if (!dropped.TryPushBack(link)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// tiles의 tile을 geometry로 짓는다(task.data에 결과 — 처음 빌드와 tile 다시 짓기가 같이 쓴다).
// scheduler가 있으면 worker와 함께 짓는다(batch마다 Recast 문맥·buffer). 첫 실패 tile의 오류가
// 결과다(ParallelFor는 순차 실행에서 처음 만나는 실패를 돌려준다).
Result<void> BuildTileList(const NavGeometry& geometry, const navigation::NavBuildPlan& plan,
                           const Vec3d& origin, const NavAgentSettings& agent,
                           const NavMeshGenerationSettings& generation, const NavAreaTable& areas,
                           uint32 agentIndex, NavTileList& tiles, WorkerScheduler* scheduler,
                           bool reportOutside, Array<NavDroppedLink>& dropped) noexcept {
    NavRecastInput input;
    if (Result<void> converted = ConvertInput(geometry, origin, input); !converted) {
        return converted;
    }

    const double heightMargin =
        static_cast<double>(agent.maxStepHeight) + 2.0 * static_cast<double>(plan.config.ch);
    if (Result<void> linked =
            ConvertLinks(geometry, origin, plan, heightMargin, areas, agentIndex, input);
        !linked) {
        return linked;
    }

    if (Result<void> converted = ConvertHeightfields(geometry, origin, plan.config.cs, input);
        !converted) {
        return converted;
    }

    if (Result<void> bucketed = BucketItems(plan, input.triangleBounds.View(), tiles.tasks,
                                            &NavTileTask::triangles, tiles.triangles);
        !bucketed) {
        return bucketed;
    }

    if (Result<void> bucketed = BucketItems(plan, input.heightfieldBounds.View(), tiles.tasks,
                                            &NavTileTask::heightfields, tiles.heightfields);
        !bucketed) {
        return bucketed;
    }

    if (Result<void> converted = ConvertInstanceCells(geometry, origin, plan.config.cs, input);
        !converted) {
        return converted;
    }

    if (Result<void> bucketed = BucketItems(plan, input.cellBounds.View(), tiles.tasks,
                                            &NavTileTask::cells, tiles.cells);
        !bucketed) {
        return bucketed;
    }

    navigation::NavMarkPlan marks;
    if (Result<void> prepared = navigation::PrepareAreaModifiers(
            geometry, areas, origin, agent.radius, agent.height, generation.cellHeight, marks);
        !prepared) {
        return prepared;
    }

    auto buildTiles = [&](usize begin, usize end) noexcept -> ErrorCode {
        navigation::RecastLogContext context;
        NavTileBuffers buffers;
        for (usize i = begin; i < end; ++i) {
            NavTileTask& task = tiles.tasks[i];
            const navigation::NavTileRasterInput surface{
                geometry,
                origin,
                input.vertices.View(),
                input.triangles.View(),
                tiles.triangles.View().Slice(task.triangles.first, task.triangles.count),
                tiles.heightfields.View().Slice(task.heightfields.first, task.heightfields.count),
                tiles.cells.View().Slice(task.cells.first, task.cells.count)};
#if ROCKS_DEBUG_DRAWING
            const uint64 started = platform::MonotonicNanoseconds();
#endif
            const ErrorCode error =
                BuildTile(task, plan, input, surface, agent, generation.partitioning, marks, areas,
                          context, buffers);
#if ROCKS_DEBUG_DRAWING
            // 시계 눈금보다 짧아도 지은 tile이다. 0은 시간이 없다는 뜻이다.
            task.buildNanoseconds =
                math::Max(platform::MonotonicNanoseconds() - started, uint64{1});
#endif
            if (error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    };

    if (scheduler != nullptr) {
        if (Result<void> ran =
                ParallelFor(*scheduler, NavigationAllocator(), tiles.tasks.Size(), buildTiles);
            !ran) {
            return ran;
        }
    } else if (const ErrorCode error = buildTiles(0, tiles.tasks.Size());
               error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    return CollectDroppedLinks(input, tiles, plan.tileWidth, reportOutside, dropped);
}

// navmesh에 더한 coord tile의 off-mesh 연결 가운데 시작 쪽 link(Detour edge 0)가 없는 것을
// dropped 뒤에 더한다(6.3.1절 개정 54 — baseOffMeshLinks가 시작점 반경·높이 안 다각형을 찾지
// 못했다). 시작 쪽 link는 그 tile 안에서만 생긴다. owners가 연결 수와 다르면(주인 목록이 없는
// 레벨 데이터 tile) 보지 않는다. 실패: OutOfMemory.
Result<void> AppendUnconnectedStarts(const dtNavMesh& mesh, NavTileCoord coord,
                                     Span<const uint32> owners,
                                     Array<NavDroppedLink>& dropped) noexcept {
    const dtMeshTile* tile = mesh.getTileAt(coord.x, coord.y, 0);
    if (tile == nullptr || tile->header == nullptr || owners.IsEmpty()) {
        return Result<void>::Success();
    }

    // 주인 목록은 담긴 연결과 같은 차례·수다. 어긋나면 내부 불일치라 알리고 판정을 건너뛴다.
    if (owners.Size() != static_cast<usize>(tile->header->offMeshConCount)) {
        Log::Error(navigation::LogNavigation,
                   "Navmesh tile ({X}, {Y}) has {Owners} link owners for {Links} off-mesh "
                   "connections; unconnected link starts are not reported for it",
                   coord.x, coord.y, owners.Size(), tile->header->offMeshConCount);
        return Result<void>::Success();
    }

    for (usize i = 0; i < owners.Size(); ++i) {
        const dtPoly& poly = tile->polys[tile->offMeshCons[i].poly];
        bool connected = false;
        for (unsigned int k = poly.firstLink; k != DT_NULL_LINK && !connected;
             k = tile->links[k].next) {
            connected = tile->links[k].edge == 0;
        }

        if (connected) {
            continue;
        }

        NavDroppedLink link;
        link.owner = owners[i];
        link.tile = coord;
        link.reason = NavDroppedLinkReason::NoPolygonAtStart;
        if (!dropped.TryPushBack(link)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// navmesh 빌드 번호다(프로세스 안 증가 값 — 0은 쓰지 않는다).
uint64 NextBuildSerial() noexcept {
    static uint64 serial = 0;
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&serial, 1) + 1;
}

// Detour navmesh 판이다(프로세스 안 증가 값 — 0은 쓰지 않는다, 7.6절 NV7b1).
uint64 NextDetourMeshSerial() noexcept {
    static uint64 serial = 0;
    return platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&serial, 1) + 1;
}

// Detour navmesh(tile 자리 poolSize)와 게임 스레드 질의 문맥을 잡고 새 판을 준다(3.1절). state의
// 계획 tile 폭과 generation이 채워져 있어야 한다.
Result<void> InitDetour(NavMesh::State& state, uint64 poolSize) noexcept {
    state.mesh = dtAllocNavMesh();
    state.detourMeshSerial = NextDetourMeshSerial();
    if (state.mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    dtNavMeshParams meshParams;
    memset(&meshParams, 0, sizeof(meshParams));
    meshParams.tileWidth = state.plan.tileWidth;
    meshParams.tileHeight = state.plan.tileWidth;
    meshParams.maxTiles = static_cast<int>(poolSize);
    meshParams.maxPolys = 1 << DT_POLY_BITS;
    if (dtStatusFailed(state.mesh->init(&meshParams))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!state.context.Initialize(state.mesh, state.generation.maxSearchNodes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 지은 tile을 state의 navmesh에 더하고, 시작점이 이어지지 않은 연결을 droppedLinks에 남긴다.
Result<void> AddBuiltTiles(NavMesh::State& state, NavTileList& tiles) noexcept {
    usize surfaceCount = 0;
    for (const NavTileTask& task : tiles.tasks) {
        surfaceCount += task.surface ? 1u : 0u;
    }

    if (Result<void> reserved = state.surfaces.Reserve(surfaceCount); !reserved) {
        return reserved;
    }

    // 부른 스레드에서 tile 순서대로 더한다(결과가 scheduler 유무와 같다).
    for (NavTileTask& task : tiles.tasks) {
        if (task.surface) {
            (void)state.surfaces.InsertOrAssign(navigation::TileKeyOf({task.tx, task.ty}),
                                                Move(task.surface));
        }

        if (task.data == nullptr) {
            continue;
        }

        const dtStatus added =
            state.mesh->addTile(task.data, task.dataSize, DT_TILE_FREE_DATA, 0, nullptr);
        if (dtStatusFailed(added)) {
            return Result<void>::Failure(StepFailed("add tile", task.tx, task.ty));
        }

        task.data = nullptr;
        ++state.tileCount;
        navigation::SetTileBuildTime(state, {task.tx, task.ty}, task.buildNanoseconds);
    }

    // tile을 모두 더한 뒤에 본다(개정 54).
    for (usize t = 0; t < tiles.linkOwnerEnds.Size(); ++t) {
        const usize first = t == 0 ? 0 : tiles.linkOwnerEnds[t - 1];
        const Span<const uint32> owners(tiles.linkOwners.Data() + first,
                                        tiles.linkOwnerEnds[t] - first);
        if (Result<void> reported = AppendUnconnectedStarts(
                *state.mesh, {tiles.tasks[t].tx, tiles.tasks[t].ty}, owners, state.droppedLinks);
            !reported) {
            return reported;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<NavMesh> NavMeshBuilder::Build(const NavGeometry& geometry, Span<const Box<double>> bounds,
                                      const NavAgentSettings& agent,
                                      const NavMeshGenerationSettings& generation,
                                      const NavAreaTable& areas, WorkerScheduler* scheduler,
                                      uint32 agentIndex, bool keepSurfaces) noexcept {
    navigation::EnsureRecastRuntime();
    if (!NavAgentSettings::Validate(agent) || !NavMeshGenerationSettings::Validate(generation)) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: agent or generation settings are out of range");
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    navigation::NavBuildPlan plan;
    Vec3d origin{};
    NavTileList tiles;
    if (Result<void> planned = PlanBuild(bounds, agent, generation, plan, origin, tiles);
        !planned) {
        return BuildFailure(planned.Error());
    }

    plan.keepSurfaces = keepSurfaces;

    // tile 자리: 경계 격자 tile 수 × 여유(4.10절 NV4a2).
    const uint64 poolSize =
        static_cast<uint64>(tiles.tasks.Size()) * navigation::NavTilePoolHeadroom;
    if (poolSize > navigation::NavMaxTiles) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: the tile pool needs {Tiles} tiles (limit {Limit})",
                     poolSize, navigation::NavMaxTiles);
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    Array<NavDroppedLink> dropped(NavigationAllocator());
    if (Result<void> built = BuildTileList(geometry, plan, origin, agent, generation, areas,
                                           agentIndex, tiles, scheduler, true, dropped);
        !built) {
        return BuildFailure(built.Error());
    }

    auto state = UniquePtr<NavMesh::State>::TryMake(NavigationAllocator());
    if (!state) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    NavMesh::State& built = *state.Value();
    built.origin = origin;
    built.agent = agent;
    built.generation = generation;
    built.areas = areas;
    built.filter.Reset(areas);
    built.version = 1;
    built.buildSerial = NextBuildSerial();
    built.tilePoolSize = static_cast<uint32>(poolSize);
    built.agentIndex = agentIndex;
    built.droppedLinks = Move(dropped);
    if (!built.bounds.TryAppend(bounds)) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    built.plan = Move(plan);
    if (Result<void> initialized = InitDetour(built, poolSize); !initialized) {
        return BuildFailure(initialized.Error());
    }

    if (Result<void> added = AddBuiltTiles(built, tiles); !added) {
        return BuildFailure(added.Error());
    }

    return Result<NavMesh>::Success(NavMesh(Move(state.Value())));
}

namespace {

// tile 좌표가 원점에서 float 정밀도 한도 안인지 본다(밖이면 Warning).
bool CheckTileCoord(const navigation::NavBuildPlan& plan, NavTileCoord tile) noexcept {
    const double tileWidth = static_cast<double>(plan.tileWidth);
    const double border =
        static_cast<double>(plan.config.borderSize) * static_cast<double>(plan.config.cs);
    navigation::NavBoundsTiles range;
    range.firstX = static_cast<double>(tile.x);
    range.lastX = static_cast<double>(tile.x);
    range.firstY = static_cast<double>(tile.y);
    range.lastY = static_cast<double>(tile.y);
    if (navigation::TileRangeInLimits(range, tileWidth, border)) {
        return true;
    }

    Log::Warning(navigation::LogNavigation,
                 "Navmesh tile ({X}, {Y}) rejected: it reaches farther than {Limit} cm from the "
                 "navmesh origin (float precision limit)",
                 tile.x, tile.y, navigation::NavMaxRecastCoordinate);
    return false;
}

// 유효하지 않은 dirty 영역 거부다(Warning).
Result<void> RejectArea() noexcept {
    Log::Warning(navigation::LogNavigation,
                 "Navmesh dirty area rejected: the box is not finite or its minimum exceeds its "
                 "maximum");
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

// area XY를 가장자리와 TileInputMargin만큼 넓힌 tile 범위다(= TileInputBounds와 겹치는 tile — UE
// GrowDirtyBounds).
navigation::NavBoundsTiles GrownTileRange(const NavMesh::State& state,
                                          const Box<double>& area) noexcept {
    const navigation::NavBuildPlan& plan = state.plan;
    const Vec3d& origin = state.origin;
    const double tileWidth = static_cast<double>(plan.tileWidth);
    const double grow = navigation::TileBorder(plan) + TileInputMargin(plan, state.agent);
    navigation::NavBoundsTiles range;
    range.firstX = math::Floor((-(area.max.x - origin.x) - grow) / tileWidth);
    range.lastX = math::Floor((-(area.min.x - origin.x) + grow) / tileWidth);
    range.firstY = math::Floor((-(area.max.y - origin.y) - grow) / tileWidth);
    range.lastY = math::Floor((-(area.min.y - origin.y) + grow) / tileWidth);
    return range;
}

// 두 상자가 값까지 같은지다(경계 비교 — 같은 volume의 같은 상자는 byte가 같다).
bool SameBox(const Box<double>& a, const Box<double>& b) noexcept {
    return a.min.x == b.min.x && a.min.y == b.min.y && a.min.z == b.min.z && a.max.x == b.max.x &&
           a.max.y == b.max.y && a.max.z == b.max.z;
}

bool ContainsBox(Span<const Box<double>> boxes, const Box<double>& box) noexcept {
    for (const Box<double>& other : boxes) {
        if (SameBox(other, box)) {
            return true;
        }
    }

    return false;
}

// 새 경계가 고정 문맥(원점·높이 범위·tile 자리) 안인지 보고 경계 tile 목록을 tasks에 만든다
// (UpdateBounds·BoundsChangedTiles 공용 — 실패도 같다). 높이는 처음 빌드와 같은 float 값으로
// 비교한다(같은 상자가 반올림으로 밖이 되지 않게).
Result<void> FitBounds(const NavMesh::State& state, Span<const Box<double>> bounds,
                       Array<NavTileTask>& tasks) noexcept {
    if (bounds.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const Box<double>& box : bounds) {
        if (!box.IsValid()) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh bounds update rejected: a build bounds box is empty or not "
                         "finite");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const navigation::NavBuildPlan& plan = state.plan;
    const Vec3d& origin = state.origin;
    const double tileWidth = static_cast<double>(plan.tileWidth);
    const double border = navigation::TileBorder(plan);
    const double pool = static_cast<double>(state.tilePoolSize);
    for (const Box<double>& box : bounds) {
        const navigation::NavBoundsTiles range = navigation::TilesOf(box, origin, tileWidth);
        if (!navigation::TileRangeInLimits(range, tileWidth, border) ||
            static_cast<float>(box.min.z - origin.z) < plan.minHeight ||
            static_cast<float>(box.max.z - origin.z) > plan.maxHeight ||
            (range.lastX - range.firstX + 1.0) * (range.lastY - range.firstY + 1.0) > pool) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }
    }

    if (Result<void> listed = ListTiles(bounds, origin, tileWidth, tasks); !listed) {
        return listed;
    }

    if (tasks.Size() > static_cast<usize>(state.tilePoolSize)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    return Result<void>::Success();
}

// 넓힌 거르기 상자 filter가 tile heightfield 범위(bmin·bmax)와 XZ로 겹치는지다(타일 빌드가 거르기
// 상자를 고르는 판정과 같다).
bool FilterTouchesTile(const float* filter, const float* bmin, const float* bmax) noexcept {
    return filter[0] <= bmax[0] && filter[3] >= bmin[0] && filter[2] <= bmax[2] &&
           filter[5] >= bmin[2];
}

// 넓힌 거르기 상자 filter가 tile heightfield 범위 전체(높이 포함)를 덮는지다(거르기가 아무 span도
// 지우지 않는다).
bool FilterCoversTile(const float* filter, const float* bmin, const float* bmax) noexcept {
    return filter[0] <= bmin[0] && filter[3] >= bmax[0] && filter[1] <= bmin[1] &&
           filter[4] >= bmax[1] && filter[2] <= bmin[2] && filter[5] >= bmax[2];
}

bool AnyFilterTouches(const Array<float>& filters, const float* bmin, const float* bmax) noexcept {
    for (usize i = 0; i < filters.Size(); i += navigation::NavFilterBoxFloats) {
        if (FilterTouchesTile(&filters[i], bmin, bmax)) {
            return true;
        }
    }

    return false;
}

bool AnyFilterCovers(const Array<float>& filters, const float* bmin, const float* bmax) noexcept {
    for (usize i = 0; i < filters.Size(); i += navigation::NavFilterBoxFloats) {
        if (FilterCoversTile(&filters[i], bmin, bmax)) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<Box<double>> NavMeshBuilder::TileInputBounds(const NavMesh& navMesh,
                                                    NavTileCoord tile) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<Box<double>>::Failure(ErrorCode::NotReady);
    }

    const navigation::NavBuildPlan& plan = state->plan;
    if (!CheckTileCoord(plan, tile)) {
        return Result<Box<double>>::Failure(ErrorCode::InvalidArgument);
    }

    // Recast 범위(x = −(X − ox), y = Z − oz, z = −(Y − oy))를 월드로 옮기고 XY는 여유(한 cell과
    // modifier 넓힘), Z는 한 cellHeight를 둔다.
    float bmin[3];
    float bmax[3];
    TileRecastBounds(tile.x, tile.y, plan, bmin, bmax);
    const double cell = TileInputMargin(plan, state->agent);
    const double height = static_cast<double>(plan.config.ch);
    const Vec3d& origin = state->origin;
    return Result<Box<double>>::Success(
        Box<double>(Vec3d(origin.x - static_cast<double>(bmax[0]) - cell,
                          origin.y - static_cast<double>(bmax[2]) - cell,
                          origin.z + static_cast<double>(bmin[1]) - height),
                    Vec3d(origin.x - static_cast<double>(bmin[0]) + cell,
                          origin.y - static_cast<double>(bmin[2]) + cell,
                          origin.z + static_cast<double>(bmax[1]) + height)));
}

// 경계 tile 범위 밖 좌표는 처음 빌드처럼 짓지 않는다(빈 tile — commit이 그 자리를 지운다).
template <typename ContextT>
Result<NavTileData>
NavMeshBuilder::BuildOneTile(const ContextT& context, NavTileCoord tile,
                             const NavGeometry& geometry,
                             const navigation::NavTileSurface* source) noexcept {
    if (!CheckTileCoord(context.plan, tile)) {
        return Result<NavTileData>::Failure(ErrorCode::InvalidArgument);
    }

    NavTileData result;
    result.coord_ = tile;
    result.buildSerial_ = context.buildSerial;
    result.replacesSurface_ = source == nullptr;
    if (!navigation::InBoundsTiles(context.bounds.View(), context.origin,
                                   static_cast<double>(context.plan.tileWidth), tile)) {
        return Result<NavTileData>::Success(Move(result));
    }

    NavTileList tiles;
    NavTileTask task;
    task.tx = tile.x;
    task.ty = tile.y;
    task.source = source;
    if (!tiles.tasks.TryPushBack(Move(task))) {
        return Result<NavTileData>::Failure(ErrorCode::OutOfMemory);
    }

    if (Result<void> built = BuildTileList(geometry, context.plan, context.origin, context.agent,
                                           context.generation, context.areas, context.agentIndex,
                                           tiles, nullptr, false, result.droppedLinks_);
        !built) {
        return Result<NavTileData>::Failure(built.Error());
    }

    if (!result.linkOwners_.TryAppend(tiles.linkOwners.View())) {
        return Result<NavTileData>::Failure(ErrorCode::OutOfMemory);
    }

    NavTileTask& done = tiles.tasks[0];
    result.data_ = done.data;
    result.size_ = done.data != nullptr ? done.dataSize : 0;
    result.buildNanoseconds_ = done.buildNanoseconds;
    result.surface_ = Move(done.surface);
    done.data = nullptr;
    return Result<NavTileData>::Success(Move(result));
}

Result<NavTileData> NavMeshBuilder::BuildTile(const NavMesh& navMesh, NavTileCoord tile,
                                              const NavGeometry& geometry) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<NavTileData>::Failure(ErrorCode::NotReady);
    }

    navigation::EnsureRecastRuntime();
    return BuildOneTile(*state, tile, geometry, nullptr);
}

Result<NavTileData> NavMeshBuilder::BuildTile(const NavTileBuildContext& context, NavTileCoord tile,
                                              const NavGeometry& geometry) noexcept {
    // Recast 전역 hook은 CaptureTileContext가 게임 스레드에서 걸었다.
    const navigation::NavTileContextState* state = context.state_.Get();
    return state != nullptr ? BuildOneTile(*state, tile, geometry, nullptr)
                            : Result<NavTileData>::Failure(ErrorCode::NotReady);
}

Result<NavTileData> NavMeshBuilder::BuildTileFromSurface(const NavMesh& navMesh, NavTileCoord tile,
                                                         const navigation::NavTileSurface& surface,
                                                         const NavGeometry& inputs) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<NavTileData>::Failure(ErrorCode::NotReady);
    }

    navigation::EnsureRecastRuntime();
    return BuildOneTile(*state, tile, inputs, &surface);
}

Result<NavTileData> NavMeshBuilder::BuildTileFromSurface(const NavTileBuildContext& context,
                                                         NavTileCoord tile,
                                                         const navigation::NavTileSurface& surface,
                                                         const NavGeometry& inputs) noexcept {
    const navigation::NavTileContextState* state = context.state_.Get();
    return state != nullptr ? BuildOneTile(*state, tile, inputs, &surface)
                            : Result<NavTileData>::Failure(ErrorCode::NotReady);
}

SharedPtr<const navigation::NavTileSurface>
NavMeshBuilder::TileSurface(const NavMesh& navMesh, NavTileCoord tile) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    const SharedPtr<const navigation::NavTileSurface>* found =
        state != nullptr ? state->surfaces.Find(navigation::TileKeyOf(tile)) : nullptr;
    return found != nullptr ? *found : SharedPtr<const navigation::NavTileSurface>();
}

Result<void> NavMeshBuilder::AppendSurfaceGround(const NavMesh& navMesh, NavTileCoord tile,
                                                 const navigation::NavTileSurface& surface,
                                                 NavGeometry& geometry) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!CheckTileCoord(state->plan, tile)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    navigation::EnsureRecastRuntime();
    rcConfig config = state->plan.config;
    TileRecastBounds(tile.x, tile.y, state->plan, config.bmin, config.bmax);
    config.bmin[1] = surface.minHeight;
    config.bmax[1] = surface.maxHeight;
    NavTileWork work;
    work.compact = rcAllocCompactHeightfield();
    if (work.compact == nullptr) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const rcCompactHeightfield& compact = *work.compact;
    navigation::NavTileSurfaceBuffers buffers;
    if (const ErrorCode loaded =
            navigation::LoadTileSurface(surface, config, buffers, *work.compact);
        loaded != ErrorCode::None) {
        return Result<void>::Failure(loaded);
    }

    // (x, z) 칸에 높이 y인 걸을 수 있는 span이 있는지다.
    const auto hasGround = [&](int x, int z, uint16 y) noexcept {
        const rcCompactCell& cell = compact.cells[x + z * compact.width];
        for (uint32 i = cell.index; i < cell.index + cell.count; ++i) {
            if (compact.spans[i].y == y && compact.areas[i] != RC_NULL_AREA) {
                return true;
            }
        }

        return false;
    };
    const int first = config.borderSize;
    const int endX = compact.width - config.borderSize;
    const int endZ = compact.height - config.borderSize;
    for (int z = first; z < endZ; ++z) {
        for (int x = first; x < endX; ++x) {
            const rcCompactCell& cell = compact.cells[x + z * compact.width];
            for (uint32 i = cell.index; i < cell.index + cell.count; ++i) {
                const uint16 y = compact.spans[i].y;
                if (compact.areas[i] == RC_NULL_AREA || (x > first && hasGround(x - 1, z, y))) {
                    continue;
                }

                int end = x + 1;
                while (end < endX && hasGround(end, z, y)) {
                    ++end;
                }

                const float height = config.bmin[1] + static_cast<float>(y) * config.ch;
                const float low[] = {config.bmin[0] + static_cast<float>(x) * config.cs, height,
                                     config.bmin[2] + static_cast<float>(z) * config.cs};
                const float high[] = {config.bmin[0] + static_cast<float>(end) * config.cs, height,
                                      low[2] + config.cs};
                const float alongX[] = {high[0], height, low[2]};
                const float alongZ[] = {low[0], height, high[2]};
                const Vec3d a = navigation::FromRecastPoint(low, state->origin);
                const Vec3d b = navigation::FromRecastPoint(alongX, state->origin);
                const Vec3d c = navigation::FromRecastPoint(high, state->origin);
                const Vec3d d = navigation::FromRecastPoint(alongZ, state->origin);
                if (!geometry.AddTriangle(a, b, c) || !geometry.AddTriangle(a, c, d)) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<NavMesh> NavMeshBuilder::BuildSubset(const NavMesh& navMesh, Span<const NavTileCoord> tiles,
                                            const NavGeometry& geometry,
                                            WorkerScheduler* scheduler) noexcept {
    const NavMesh::State* source = NavMeshInternal::StateOf(navMesh);
    if (source == nullptr || source->mesh == nullptr) {
        return BuildFailure(ErrorCode::NotReady);
    }

    navigation::EnsureRecastRuntime();
    NavTileList list;
    const double tileWidth = static_cast<double>(source->plan.tileWidth);
    for (const NavTileCoord tile : tiles) {
        if (!CheckTileCoord(source->plan, tile)) {
            return BuildFailure(ErrorCode::InvalidArgument);
        }

        // 경계 tile 범위 밖 좌표는 처음 빌드가 짓지 않는다.
        if (!navigation::InBoundsTiles(source->bounds.View(), source->origin, tileWidth, tile)) {
            continue;
        }

        NavTileTask task;
        task.tx = tile.x;
        task.ty = tile.y;
        if (!list.tasks.TryPushBack(task)) {
            return BuildFailure(ErrorCode::OutOfMemory);
        }
    }

    // BuildTileList는 (y, x) 순서의 tile을 받는다.
    algo::Sort(list.tasks.View(), [](const NavTileTask& a, const NavTileTask& b) noexcept {
        return TileBefore(a, b);
    });
    auto state = UniquePtr<NavMesh::State>::TryMake(NavigationAllocator());
    if (!state) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    NavMesh::State& made = *state.Value();
    made.plan.config = source->plan.config;
    made.plan.tileWidth = source->plan.tileWidth;
    made.plan.minHeight = source->plan.minHeight;
    made.plan.maxHeight = source->plan.maxHeight;
    made.plan.keepSurfaces = source->plan.keepSurfaces;
    if (!made.plan.filterBounds.TryAppend(source->plan.filterBounds.View()) ||
        !made.bounds.TryAppend(source->bounds.View())) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    made.origin = source->origin;
    made.agent = source->agent;
    made.generation = source->generation;
    made.areas = source->areas;
    made.filter.Reset(source->areas);
    made.version = 1;
    made.buildSerial = NextBuildSerial();
    made.agentIndex = source->agentIndex;
    // Detour는 tile 자리가 하나는 있어야 한다.
    made.tilePoolSize = static_cast<uint32>(math::Max(list.tasks.Size(), usize{1}));
    if (Result<void> built =
            BuildTileList(geometry, made.plan, made.origin, made.agent, made.generation, made.areas,
                          made.agentIndex, list, scheduler, false, made.droppedLinks);
        !built) {
        return BuildFailure(built.Error());
    }

    if (Result<void> initialized = InitDetour(made, made.tilePoolSize); !initialized) {
        return BuildFailure(initialized.Error());
    }

    if (Result<void> added = AddBuiltTiles(made, list); !added) {
        return BuildFailure(added.Error());
    }

    return Result<NavMesh>::Success(NavMesh(Move(state.Value())));
}

Result<NavTileBuildContext> NavMeshBuilder::CaptureTileContext(const NavMesh& navMesh) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<NavTileBuildContext>::Failure(ErrorCode::NotReady);
    }

    // worker가 쓰기 전에 Recast 전역 설정을 게임 스레드에서 맞춘다.
    navigation::EnsureRecastRuntime();
    auto made = SharedPtr<navigation::NavTileContextState>::TryMake(NavigationAllocator());
    if (!made) {
        return Result<NavTileBuildContext>::Failure(made.Error());
    }

    navigation::NavTileContextState& copy = *made.Value();
    copy.plan.config = state->plan.config;
    copy.plan.tileWidth = state->plan.tileWidth;
    copy.plan.minHeight = state->plan.minHeight;
    copy.plan.maxHeight = state->plan.maxHeight;
    copy.plan.keepSurfaces = state->plan.keepSurfaces;
    if (!copy.plan.filterBounds.TryAppend(state->plan.filterBounds.View()) ||
        !copy.bounds.TryAppend(state->bounds.View())) {
        return Result<NavTileBuildContext>::Failure(ErrorCode::OutOfMemory);
    }

    copy.origin = state->origin;
    copy.agent = state->agent;
    copy.generation = state->generation;
    copy.areas = state->areas;
    copy.buildSerial = state->buildSerial;
    copy.agentIndex = state->agentIndex;
    return Result<NavTileBuildContext>::Success(
        NavTileBuildContext(SharedPtr<const navigation::NavTileContextState>(made.Value())));
}

Result<void> NavMeshBuilder::CommitTiles(NavMesh& navMesh, Span<NavTileData> tiles) noexcept {
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 다른 navmesh의 tile은 아무것도 바꾸기 전에 거부한다(전체 다시 짓기 뒤의 낡은 tile 포함).
    for (const NavTileData& tile : tiles) {
        if (tile.buildSerial_ != state->buildSerial) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh tile ({X}, {Y}) commit rejected: it was built for another "
                         "navmesh",
                         tile.coord_.x, tile.coord_.y);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 표면 자리를 먼저 잡아, 바꾸기 시작한 뒤에는 표면 때문에 실패하지 않게 한다.
    usize surfaceCount = 0;
    for (const NavTileData& tile : tiles) {
        surfaceCount += tile.replacesSurface_ && tile.surface_ ? 1u : 0u;
    }

    if (Result<void> reserved = state->surfaces.Reserve(state->surfaces.Count() + surfaceCount);
        surfaceCount > 0 && !reserved) {
        return reserved;
    }

    // 판은 navmesh가 처음 바뀔 때 한 번 오른다(첫 좌표에서 실패하면 그대로).
    bool changed = false;
    auto markChanged = [&]() noexcept {
        if (!changed) {
            changed = true;
            ++state->version;
        }
    };

    dtNavMesh& mesh = *state->mesh;
    for (NavTileData& tile : tiles) {
        const int tx = tile.coord_.x;
        const int ty = tile.coord_.y;
        if (const dtTileRef existing = mesh.getTileRefAt(tx, ty, 0); existing != 0) {
            // tile은 DT_TILE_FREE_DATA로 더했으므로 Detour가 데이터를 푼다.
            if (dtStatusFailed(mesh.removeTile(existing, nullptr, nullptr))) {
                Log::Warning(navigation::LogNavigation,
                             "Navmesh tile ({X}, {Y}) could not be removed", tx, ty);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            --state->tileCount;
            navigation::SetTileBuildTime(*state, tile.coord_, 0);
            markChanged();
        }

        if (tile.replacesSurface_) {
            const uint64 key = navigation::TileKeyOf(tile.coord_);
            if (tile.surface_) {
                (void)state->surfaces.InsertOrAssign(key, Move(tile.surface_));
            } else {
                (void)state->surfaces.Erase(key);
            }
        }

        if (tile.data_ == nullptr) {
            continue;
        }

        const dtStatus added = mesh.addTile(tile.data_, tile.size_, DT_TILE_FREE_DATA, 0, nullptr);
        if (dtStatusFailed(added)) {
            // addTile의 할당 실패는 빈 tile 자리가 없을 때뿐이다(자리는 init이 잡는다).
            const ErrorCode error = dtStatusDetail(added, DT_OUT_OF_MEMORY)
                                        ? ErrorCode::CapacityExceeded
                                        : ErrorCode::InvalidArgument;
            Log::Warning(navigation::LogNavigation,
                         "Navmesh tile ({X}, {Y}) could not be added ({Error}); the old tile "
                         "stays removed",
                         tx, ty, ErrorCodeName(error));
            return Result<void>::Failure(error);
        }

        tile.data_ = nullptr;
        tile.size_ = 0;
        ++state->tileCount;
        navigation::SetTileBuildTime(*state, tile.coord_, tile.buildNanoseconds_);
        markChanged();
        // 시작점이 이어지지 않은 연결을 tile 결과에 더한다(보고만 — 할당 실패는 Warning, 개정 54).
        if (Result<void> reported = AppendUnconnectedStarts(
                mesh, tile.coord_, tile.linkOwners_.View(), tile.droppedLinks_);
            !reported) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh tile ({X}, {Y}) could not report its unconnected navigation "
                         "links ({Error})",
                         tx, ty, ErrorCodeName(reported.Error()));
        }
    }

    return Result<void>::Success();
}

Result<void> NavMeshBuilder::AppendDirtyTiles(const NavMesh& navMesh, const Box<double>& dirty,
                                              Array<NavTileCoord>& out,
                                              bool includeAgentHeight) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!dirty.IsValid()) {
        return RejectArea();
    }

    // agent 높이 포함 modifier 영역은 아래로 agent 높이만큼 넓힌다(UE GrowDirtyBounds — 경계
    // 자르기는 tile 범위로 아래에서 한다).
    Box<double> area = dirty;
    if (includeAgentHeight) {
        area.min.z -= state->agent.height;
    }

    // 높이 범위(± cellHeight)와 겹치지 않으면 어떤 tile도 아니다(TileInputBounds의 Z와 같다).
    const navigation::NavBuildPlan& plan = state->plan;
    const Vec3d& origin = state->origin;
    const double cellHeight = static_cast<double>(plan.config.ch);
    if (area.max.z - origin.z < static_cast<double>(plan.minHeight) - cellHeight ||
        area.min.z - origin.z > static_cast<double>(plan.maxHeight) + cellHeight) {
        return Result<void>::Success();
    }

    // 넓힌 tile 범위를 경계마다 경계 tile 범위와 자른다.
    const double tileWidth = static_cast<double>(plan.tileWidth);
    const navigation::NavBoundsTiles grown = GrownTileRange(*state, area);
    const usize before = out.Size();
    for (const Box<double>& box : state->bounds) {
        const navigation::NavBoundsTiles range = navigation::TilesOf(box, origin, tileWidth);
        const double x0 = math::Max(grown.firstX, range.firstX);
        const double x1 = math::Min(grown.lastX, range.lastX);
        const double y0 = math::Max(grown.firstY, range.firstY);
        const double y1 = math::Min(grown.lastY, range.lastY);
        if (x0 > x1 || y0 > y1) {
            continue;
        }

        for (int ty = static_cast<int>(y0); ty <= static_cast<int>(y1); ++ty) {
            for (int tx = static_cast<int>(x0); tx <= static_cast<int>(x1); ++tx) {
                if (!out.TryPushBack(NavTileCoord{tx, ty})) {
                    (void)out.TryResize(before);
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }
        }
    }

    // 겹친 경계가 함께 덮는 좌표는 한 번만 더한다.
    const Span<NavTileCoord> added(out.Data() + before, out.Size() - before);
    auto coordBefore = [](const NavTileCoord& a, const NavTileCoord& b) noexcept {
        return a.y != b.y ? a.y < b.y : a.x < b.x;
    };
    algo::Sort(added, coordBefore);
    usize unique = 0;
    for (usize i = 0; i < added.Size(); ++i) {
        if (unique == 0 || coordBefore(added[unique - 1], added[i])) {
            added[unique++] = added[i];
        }
    }

    (void)out.TryResize(before + unique);
    return Result<void>::Success();
}

Result<void> NavMeshBuilder::AppendBoundsTiles(const NavMesh& navMesh,
                                               Array<NavTileCoord>& out) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<NavTileTask> tasks(NavigationAllocator());
    if (Result<void> listed = ListTiles(state->bounds.View(), state->origin,
                                        static_cast<double>(state->plan.tileWidth), tasks);
        !listed) {
        return listed;
    }

    if (!out.TryReserve(out.Size() + tasks.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const NavTileTask& task : tasks) {
        (void)out.TryPushBack(NavTileCoord{task.tx, task.ty});
    }

    return Result<void>::Success();
}

Result<void> NavMeshBuilder::UpdateBounds(NavMesh& navMesh,
                                          Span<const Box<double>> bounds) noexcept {
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<NavTileTask> tasks(NavigationAllocator());
    if (Result<void> fitted = FitBounds(*state, bounds, tasks); !fitted) {
        return fitted;
    }

    Array<float> filters(NavigationAllocator());
    Array<Box<double>> kept(NavigationAllocator());
    if (!filters.TryReserve(bounds.Size() * navigation::NavFilterBoxFloats) ||
        !kept.TryAppend(bounds)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const Vec3d& origin = state->origin;
    const double tileWidth = static_cast<double>(state->plan.tileWidth);
    const double filterMargin = FilterMargin(state->plan);
    for (const Box<double>& box : bounds) {
        AppendFilterBox(box, navigation::TilesOf(box, origin, tileWidth), origin, filterMargin,
                        filters);
    }

    state->bounds = Move(kept);
    state->plan.filterBounds = Move(filters);
    return Result<void>::Success();
}

Result<void> NavMeshBuilder::BoundsChangedTiles(const NavMesh& navMesh,
                                                Span<const Box<double>> bounds,
                                                Array<NavTileCoord>& out) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Array<NavTileTask> next(NavigationAllocator());
    if (Result<void> fitted = FitBounds(*state, bounds, next); !fitted) {
        return fitted;
    }

    const navigation::NavBuildPlan& plan = state->plan;
    const Vec3d& origin = state->origin;
    const double tileWidth = static_cast<double>(plan.tileWidth);
    const Span<const Box<double>> previousBounds = state->bounds.View();
    Array<NavTileTask> previous(NavigationAllocator());
    if (Result<void> listed = ListTiles(previousBounds, origin, tileWidth, previous); !listed) {
        return listed;
    }

    // 바뀐 상자(한쪽 목록에만 있음)와 새 경계의 넓힌 거르기 상자다(이전 경계의 것은
    // plan.filterBounds).
    Array<float> changed(NavigationAllocator());
    Array<float> nextFilters(NavigationAllocator());
    const usize filterFloats =
        (previousBounds.Size() + bounds.Size()) * navigation::NavFilterBoxFloats;
    if (!changed.TryReserve(filterFloats) ||
        !nextFilters.TryReserve(bounds.Size() * navigation::NavFilterBoxFloats) ||
        !out.TryReserve(out.Size() + previous.Size() + next.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const double filterMargin = FilterMargin(plan);
    for (const Box<double>& box : previousBounds) {
        if (!ContainsBox(bounds, box)) {
            AppendFilterBox(box, navigation::TilesOf(box, origin, tileWidth), origin, filterMargin,
                            changed);
        }
    }

    for (const Box<double>& box : bounds) {
        const navigation::NavBoundsTiles range = navigation::TilesOf(box, origin, tileWidth);
        AppendFilterBox(box, range, origin, filterMargin, nextFilters);
        if (!ContainsBox(previousBounds, box)) {
            AppendFilterBox(box, range, origin, filterMargin, changed);
        }
    }

    // 두 tile 목록((y, x) 순)을 함께 걷는다. 한쪽에만 있으면 새로 짓거나 지우고, 둘 다 있으면
    // 거르기 결과가 달라질 수 있을 때만 다시 짓는다: 바뀐 상자가 닿고, 이전·새 경계 모두에서 그
    // 범위 전체를 덮는 상자가 있지는 않을 때다(덮으면 거르기가 앞뒤 모두 아무것도 지우지 않는다 —
    // 경계 하나를 옮기거나 키울 때 안쪽 tile, 재확인 L1).
    usize i = 0;
    usize j = 0;
    while (i < previous.Size() || j < next.Size()) {
        const bool takePrevious =
            j == next.Size() || (i < previous.Size() && TileBefore(previous[i], next[j]));
        const bool takeNext =
            i == previous.Size() || (j < next.Size() && TileBefore(next[j], previous[i]));
        const NavTileTask& tile = takePrevious ? previous[i] : next[j];
        bool rebuild = takePrevious || takeNext;
        if (!rebuild) {
            float bmin[3];
            float bmax[3];
            TileRecastBounds(tile.tx, tile.ty, plan, bmin, bmax);
            rebuild = AnyFilterTouches(changed, bmin, bmax) &&
                      !(AnyFilterCovers(plan.filterBounds, bmin, bmax) &&
                        AnyFilterCovers(nextFilters, bmin, bmax));
        }

        if (rebuild) {
            (void)out.TryPushBack(NavTileCoord{tile.tx, tile.ty});
        }

        i += takeNext ? 0 : 1;
        j += takePrevious ? 0 : 1;
    }

    return Result<void>::Success();
}

namespace {

// byte 자리의 Recast 점(x, y, z)들을 d만큼 옮긴다(맞춤 없이 memcpy).
void MovePoints(uint8* data, usize offset, usize points, const double* d) noexcept {
    for (usize i = 0; i < points; ++i) {
        float point[3];
        memcpy(point, data + offset + i * sizeof(point), sizeof(point));
        for (int axis = 0; axis < 3; ++axis) {
            point[axis] = static_cast<float>(static_cast<double>(point[axis]) + d[axis]);
        }

        memcpy(data + offset + i * sizeof(point), point, sizeof(point));
    }
}

// 정수인지 본다(원점 차이 / 격자 폭).
bool IsWhole(double value) noexcept {
    return math::IsFinite(value) && math::Floor(value) == value;
}

} // namespace

Result<NavMesh> NavMeshBuilder::CreateForLevelData(const NavLevelAgent& data,
                                                   const NavAgentSettings& agent,
                                                   const NavMeshGenerationSettings& generation,
                                                   const NavAreaTable& areas, uint32 tilePoolSize,
                                                   uint32 agentIndex) noexcept {
    navigation::EnsureRecastRuntime();
    if (!NavAgentSettings::Validate(agent) || !NavMeshGenerationSettings::Validate(generation)) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh for level data rejected: agent or generation settings are out of "
                     "range");
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    if (tilePoolSize == 0 || tilePoolSize > navigation::NavMaxTiles) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh for level data rejected: the tile pool of {Tiles} tiles is out of "
                     "range (1 to {Limit})",
                     tilePoolSize, navigation::NavMaxTiles);
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    auto state = UniquePtr<NavMesh::State>::TryMake(NavigationAllocator());
    if (!state) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    NavMesh::State& made = *state.Value();
    if (Result<void> configured = MakeConfig(agent, generation, made.plan); !configured) {
        return BuildFailure(configured.Error());
    }

    if (made.plan.tileWidth != data.tileWidth) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh for level data rejected: the data tile width {Data} differs from "
                     "the settings ({Settings})",
                     data.tileWidth, made.plan.tileWidth);
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    made.origin = data.origin;
    made.agent = agent;
    made.generation = generation;
    made.areas = areas;
    made.filter.Reset(areas);
    made.version = 1;
    made.buildSerial = NextBuildSerial();
    made.tilePoolSize = tilePoolSize;
    made.agentIndex = agentIndex;
    if (Result<void> initialized = InitDetour(made, tilePoolSize); !initialized) {
        return BuildFailure(initialized.Error());
    }

    NavMesh navMesh(Move(state.Value()));
    if (Result<void> bounded =
            SetLevelBounds(navMesh, data.boxes.View(), data.minHeight, data.maxHeight);
        !bounded) {
        return BuildFailure(bounded.Error());
    }

    return Result<NavMesh>::Success(Move(navMesh));
}

Result<void> NavMeshBuilder::CheckLevelOrigin(const NavMesh& navMesh,
                                              const NavLevelAgent& data) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const double tileWidth = static_cast<double>(state->plan.tileWidth);
    const double cellHeight = static_cast<double>(state->plan.config.ch);
    const Vec3d delta = state->origin - data.origin;
    // 원점 차이가 한도의 두 배를 넘으면 옮긴 tile이 어차피 한도 밖이다(먼저 막아 tile 이동량의 int
    // 변환이 넘치지 않게 한다).
    constexpr double MaxOriginShift = 2.0 * navigation::NavMaxRecastCoordinate;
    if (!(math::Abs(delta.x) <= MaxOriginShift) || !(math::Abs(delta.y) <= MaxOriginShift) ||
        !(math::Abs(delta.z) <= MaxOriginShift)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (data.tileWidth != state->plan.tileWidth || !IsWhole(delta.x / tileWidth) ||
        !IsWhole(delta.y / tileWidth) || !IsWhole(delta.z / cellHeight)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<NavTileCoord> NavMeshBuilder::LevelTileCoord(const NavMesh& navMesh,
                                                    const NavLevelAgent& data,
                                                    NavTileCoord coord) noexcept {
    if (Result<void> checked = CheckLevelOrigin(navMesh, data); !checked) {
        return Result<NavTileCoord>::Failure(checked.Error());
    }

    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    const double tileWidth = static_cast<double>(state->plan.tileWidth);
    // tile 번호는 int64로 옮기고 한도(로그 없음)를 본 뒤 줄인다(int 덧셈 넘침 방지).
    const int64 x =
        int64{coord.x} + static_cast<int64>((state->origin.x - data.origin.x) / tileWidth);
    const int64 y =
        int64{coord.y} + static_cast<int64>((state->origin.y - data.origin.y) / tileWidth);
    navigation::NavBoundsTiles range;
    range.firstX = static_cast<double>(x);
    range.lastX = range.firstX;
    range.firstY = static_cast<double>(y);
    range.lastY = range.firstY;
    if (!navigation::TileRangeInLimits(range, tileWidth, navigation::TileBorder(state->plan))) {
        return Result<NavTileCoord>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<NavTileCoord>::Success(
        NavTileCoord{static_cast<int32>(x), static_cast<int32>(y)});
}

Result<SharedPtr<const navigation::NavTileSurface>>
NavMeshBuilder::LevelSurface(const NavMesh& navMesh, const NavLevelAgent& data,
                             usize index) noexcept {
    using Surface = SharedPtr<const navigation::NavTileSurface>;
    if (index >= data.tiles.Size()) {
        return Result<Surface>::Failure(ErrorCode::InvalidArgument);
    }

    const NavLevelTile& source = data.tiles[index];
    if (Result<NavTileCoord> moved = LevelTileCoord(navMesh, data, source.coord); !moved) {
        return Result<Surface>::Failure(moved.Error());
    }

    if (source.surface.IsEmpty()) {
        return Result<Surface>::Success(Surface());
    }

    auto made = SharedPtr<navigation::NavTileSurface>::TryMake(NavigationAllocator());
    if (!made || !made.Value()->packed.TryAppend(source.surface)) {
        return Result<Surface>::Failure(ErrorCode::OutOfMemory);
    }

    const double shift = data.origin.z - NavMeshInternal::StateOf(navMesh)->origin.z;
    made.Value()->minHeight = static_cast<float>(static_cast<double>(data.minHeight) + shift);
    made.Value()->maxHeight = static_cast<float>(static_cast<double>(data.maxHeight) + shift);
    return Result<Surface>::Success(Surface(made.Value()));
}

Result<void> NavMeshBuilder::AdoptLevelSurfaces(NavMesh& navMesh,
                                                const NavLevelAgent& data) noexcept {
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!data.hasSurfaces) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (Result<void> reserved =
            state->surfaces.Reserve(state->surfaces.Count() + data.tiles.Size());
        !reserved) {
        return reserved;
    }

    for (usize i = 0; i < data.tiles.Size(); ++i) {
        Result<NavTileCoord> coord = LevelTileCoord(navMesh, data, data.tiles[i].coord);
        if (!coord) {
            return Result<void>::Failure(coord.Error());
        }

        auto surface = LevelSurface(navMesh, data, i);
        if (!surface) {
            return Result<void>::Failure(surface.Error());
        }

        if (surface.Value()) {
            (void)state->surfaces.InsertOrAssign(navigation::TileKeyOf(coord.Value()),
                                                 Move(surface.Value()));
        }
    }

    state->plan.keepSurfaces = true;
    return Result<void>::Success();
}

SharedPtr<const navigation::NavTileSurface>
NavMeshBuilder::TakeSurface(NavTileData& tile) noexcept {
    return Move(tile.surface_);
}

bool NavMeshBuilder::KeepsSurfaces(const NavMesh& navMesh) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    return state != nullptr && state->plan.keepSurfaces;
}

Result<NavTileData> NavMeshBuilder::LevelTile(const NavMesh& navMesh, const NavLevelAgent& data,
                                              usize index) noexcept {
    const NavMesh::State* state = NavMeshInternal::StateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<NavTileData>::Failure(ErrorCode::NotReady);
    }

    if (index >= data.tiles.Size()) {
        return Result<NavTileData>::Failure(ErrorCode::InvalidArgument);
    }

    const NavLevelTile& source = data.tiles[index];
    Result<NavTileCoord> moved = LevelTileCoord(navMesh, data, source.coord);
    if (!moved) {
        return Result<NavTileData>::Failure(moved.Error());
    }

    auto surface = LevelSurface(navMesh, data, index);
    if (!surface) {
        return Result<NavTileData>::Failure(surface.Error());
    }

    const NavTileCoord coord = moved.Value();
    const Vec3d& on = state->origin;
    const Vec3d& od = data.origin;
    const double d[3] = {on.x - od.x, od.z - on.z, on.y - od.y};
    const usize size = source.bytes.Size();
    if (size == 0) {
        // 표면만 있는 좌표다.
        NavTileData empty;
        empty.coord_ = coord;
        empty.buildSerial_ = state->buildSerial;
        empty.surface_ = Move(surface.Value());
        return Result<NavTileData>::Success(Move(empty));
    }

    auto* bytes = static_cast<uint8*>(dtAlloc(static_cast<int>(size), DT_ALLOC_PERM));
    if (bytes == nullptr) {
        return Result<NavTileData>::Failure(ErrorCode::OutOfMemory);
    }

    memcpy(bytes, source.bytes.Data(), size);
    if (d[0] != 0.0 || d[1] != 0.0 || d[2] != 0.0) {
        dtMeshHeader header;
        memcpy(&header, bytes, sizeof(header));
        const LevelTileFloats floats = LevelTileFloatsOf(header);
        header.x = coord.x;
        header.y = coord.y;
        for (int axis = 0; axis < 3; ++axis) {
            header.bmin[axis] =
                static_cast<float>(static_cast<double>(header.bmin[axis]) + d[axis]);
            header.bmax[axis] =
                static_cast<float>(static_cast<double>(header.bmax[axis]) + d[axis]);
        }

        memcpy(bytes, &header, sizeof(header));
        MovePoints(bytes, floats.verts, floats.vertFloats / 3, d);
        MovePoints(bytes, floats.detailVerts, floats.detailVertFloats / 3, d);
        for (usize i = 0; i < floats.offMeshConCount; ++i) {
            // off-mesh 끝점 둘은 dtOffMeshConnection::pos 앞 6 float다.
            MovePoints(bytes, floats.offMeshCons + i * sizeof(dtOffMeshConnection), 2, d);
        }
    }

    NavTileData tile;
    tile.coord_ = coord;
    tile.data_ = bytes;
    tile.size_ = static_cast<int32>(size);
    tile.buildSerial_ = state->buildSerial;
    tile.surface_ = Move(surface.Value());
    return Result<NavTileData>::Success(Move(tile));
}

Result<NavTileData> NavMeshBuilder::TakeTile(NavMesh& navMesh, NavTileCoord coord) noexcept {
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<NavTileData>::Failure(ErrorCode::NotReady);
    }

    NavTileData tile;
    tile.coord_ = coord;
    tile.buildSerial_ = state->buildSerial;
    const dtTileRef ref = state->mesh->getTileRefAt(coord.x, coord.y, 0);
    if (ref == 0) {
        return Result<NavTileData>::Success(Move(tile));
    }

    // tile은 DT_TILE_FREE_DATA로 붙어 있어 removeTile이 byte를 푼다 — 먼저 사본을 뜬다.
    const dtMeshTile* existing = state->mesh->getTileByRef(ref);
    auto* bytes = static_cast<uint8*>(dtAlloc(existing->dataSize, DT_ALLOC_PERM));
    if (bytes == nullptr) {
        return Result<NavTileData>::Failure(ErrorCode::OutOfMemory);
    }

    memcpy(bytes, existing->data, static_cast<usize>(existing->dataSize));
    tile.data_ = bytes;
    tile.size_ = existing->dataSize;
    if (const uint64* built = state->tileBuildNanoseconds.Find(navigation::TileKeyOf(coord));
        built != nullptr) {
        tile.buildNanoseconds_ = *built;
    }

    if (dtStatusFailed(state->mesh->removeTile(ref, nullptr, nullptr))) {
        Log::Warning(navigation::LogNavigation, "Navmesh tile ({X}, {Y}) could not be removed",
                     coord.x, coord.y);
        return Result<NavTileData>::Failure(ErrorCode::InvalidArgument);
    }

    --state->tileCount;
    navigation::SetTileBuildTime(*state, coord, 0);
    ++state->version;
    return Result<NavTileData>::Success(Move(tile));
}

Result<void> NavMeshBuilder::RemoveTile(NavMesh& navMesh, NavTileCoord coord) noexcept {
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    const dtTileRef ref = state->mesh->getTileRefAt(coord.x, coord.y, 0);
    if (ref == 0) {
        return Result<void>::Success();
    }

    // tile은 DT_TILE_FREE_DATA로 붙어 있어 Detour가 byte를 푼다.
    if (dtStatusFailed(state->mesh->removeTile(ref, nullptr, nullptr))) {
        Log::Warning(navigation::LogNavigation, "Navmesh tile ({X}, {Y}) could not be removed",
                     coord.x, coord.y);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    --state->tileCount;
    navigation::SetTileBuildTime(*state, coord, 0);
    ++state->version;
    return Result<void>::Success();
}

Result<void> NavMeshBuilder::ResizeTilePool(NavMesh& navMesh, uint32 tilePoolSize) noexcept {
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    // 키우기만 한다(6.4절 개정 57 — 옛 자리를 그대로 옮기므로 줄이면 새 navmesh 밖이다).
    if (tilePoolSize < state->tilePoolSize || tilePoolSize < state->tileCount ||
        tilePoolSize == 0 || tilePoolSize > navigation::NavMaxTiles) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 자리 배열만 새로 잡는다(Rocks.patch growTiles — 8.6.2절). tile의 데이터·link·자리·salt와
    // dtNavMesh 객체가 그대로라 다각형 ref도, 이 navmesh를 쥔 질의 문맥과 crowd도 그대로 쓴다.
    if (dtStatusFailed(state->mesh->growTiles(static_cast<int>(tilePoolSize)))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    state->tilePoolSize = tilePoolSize;
    ++state->version;
    return Result<void>::Success();
}

Result<void> NavMeshBuilder::SetLevelBounds(NavMesh& navMesh, Span<const Box<double>> bounds,
                                            float minHeight, float maxHeight) noexcept {
    NavMesh::State* state = NavMeshInternal::MutableStateOf(navMesh);
    if (state == nullptr || state->mesh == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!math::IsFinite(minHeight) || !math::IsFinite(maxHeight) || minHeight > maxHeight) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh level bounds rejected: the height range is not finite or reversed");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const double cellHeight = static_cast<double>(state->plan.config.ch);
    if ((static_cast<double>(maxHeight) - static_cast<double>(minHeight)) / cellHeight >
        navigation::NavMaxSpanHeight) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const Vec3d& origin = state->origin;
    const double tileWidth = static_cast<double>(state->plan.tileWidth);
    const double filterMargin = FilterMargin(state->plan);
    const double border = navigation::TileBorder(state->plan);
    Array<Box<double>> nextBounds(NavigationAllocator());
    Array<float> nextFilters(NavigationAllocator());
    if (!nextBounds.TryAppend(bounds) ||
        !nextFilters.TryReserve(bounds.Size() * navigation::NavFilterBoxFloats)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const Box<double>& box : bounds) {
        if (!box.IsValid()) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh level bounds rejected: a bounds box is empty or not finite");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const navigation::NavBoundsTiles range = navigation::TilesOf(box, origin, tileWidth);
        if (!navigation::TileRangeInLimits(range, tileWidth, border)) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        AppendFilterBox(box, range, origin, filterMargin, nextFilters);
    }

    state->bounds = Move(nextBounds);
    state->plan.filterBounds = Move(nextFilters);
    state->plan.minHeight = minHeight;
    state->plan.maxHeight = maxHeight;
    return Result<void>::Success();
}

} // namespace rocks
