// navmesh tile 빌드(Docs/Design/Navigation 2.3절 — upstream Sample_TileMesh::buildTileMesh 순서,
// 결정 ND6).
#include <Navigation/NavMeshBuilder.h>

#include "NavCoordinates.h"
#include "NavMeshState.h"
#include "NavValidation.h"
#include "NavigationLog.h"
#include "RecastLogContext.h"
#include "RecastRuntime.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <string.h>

#include <DetourNavMeshBuilder.h>
#include <Recast.h>

namespace rocks {

namespace {

// 고정 값이다(UE와 같다 — RecastNavMeshGenerator.cpp:5360–5368, 2.2절).
constexpr int NavMaxVertsPerPoly = 6;
constexpr float NavDetailSampleDistance = 600.0f; // cm
constexpr float NavDetailSampleMaxError = 1.0f;   // cm
constexpr float NavMaxEdgeLengthWorld = 1200.0f;  // cm(voxel 수 = trunc(1200 / cellSize))
// tile 가장자리 여유 voxel이다(borderSize = walkableRadius + 3 — upstream RecastDemo·UE).
constexpr int NavBorderPadding = 3;
// tile 수 상한이다(DT_POLYREF64 tile bit 28).
constexpr uint64 NavMaxTiles = uint64{1} << 28;
// 한 tile 꼭짓점 상한이다(Detour 다각형 꼭짓점 번호 unsigned short).
constexpr int NavMaxTileVertices = 0xffff;
// 걸을 수 있는 다각형 flag다(NV3에서 area별 flag).
constexpr unsigned short NavPolyFlagWalk = 1;
// heightfield 한 변 voxel 상한이다(UE MaxHeightfieldSize — RecastNavMeshGenerator.cpp:96. 넘으면
// Recast 안 int 넓이 계산이 넘칠 수 있다).
constexpr double NavMaxHeightfieldSize = 16381.0;
// span 높이 상한(voxel)이다(upstream RC_SPAN_HEIGHT_BITS 13 — 넘는 높이는 rasterize가 잘라 버린다).
constexpr double NavMaxSpanHeight = static_cast<double>(RC_SPAN_MAX_HEIGHT);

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

// Recast 좌표로 바꾼 입력이다. triangleBounds는 삼각형마다 Recast x·z 경계(minX, minZ, maxX,
// maxZ)다.
struct NavRecastInput {
    NavRecastInput() noexcept
        : vertices(NavigationAllocator()), triangles(NavigationAllocator()),
          triangleBounds(NavigationAllocator()) {
    }

    Array<float> vertices;
    Array<int> triangles;
    Array<float> triangleBounds;
};

// tile 빌드 공통 값이다. boundsMin·boundsMax는 빌드 경계를 agent 반경만큼 넓힌 Recast 상자다(경계
// 밖 span 거르기 — UE ApplyVoxelFilter).
struct NavBuildPlan {
    rcConfig config{};
    float tileWidth = 0.0f;
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
    float boundsMin[3] = {};
    float boundsMax[3] = {};
};

Result<NavMesh> BuildFailure(ErrorCode error) noexcept {
    return Result<NavMesh>::Failure(error);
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

// 설정을 Recast voxel 값으로 바꾼다. voxel 값은 double로 먼저 재고 Recast 한도(span
// 높이·heightfield 크기)를 넘으면 거부한다(int 변환 넘침·조용한 잘림 대신 — 결정 ND5).
Result<void> MakeConfig(const NavAgentSettings& agent, const NavMeshGenerationSettings& generation,
                        NavBuildPlan& plan) noexcept {
    rcConfig& config = plan.config;
    const float cs = generation.cellSize;
    const float ch = generation.cellHeight;
    const double walkableHeight = math::Ceil(static_cast<double>(agent.height) / ch);
    const double walkableClimb = math::Ceil(static_cast<double>(agent.maxStepHeight) / ch);
    const double walkableRadius = math::Ceil(static_cast<double>(agent.radius) / cs);
    const double tileVoxels =
        math::Max(math::Trunc(static_cast<double>(generation.tileSize) / cs), 1.0);
    const double heightfieldSize = tileVoxels + 2.0 * (walkableRadius + NavBorderPadding);
    if (walkableHeight > NavMaxSpanHeight || walkableClimb > NavMaxSpanHeight ||
        heightfieldSize > NavMaxHeightfieldSize) {
        Log::Warning(
            navigation::LogNavigation,
            "Navmesh build rejected: agent height {Height}, step {Step} or tile heightfield "
            "size {Size} voxels exceed the Recast limits (span {SpanLimit}, size {SizeLimit})",
            walkableHeight, walkableClimb, heightfieldSize, NavMaxSpanHeight,
            NavMaxHeightfieldSize);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    config.cs = cs;
    config.ch = ch;
    config.walkableSlopeAngle = agent.maxSlope;
    config.walkableHeight = static_cast<int>(walkableHeight);
    config.walkableClimb = static_cast<int>(walkableClimb);
    config.walkableRadius = static_cast<int>(walkableRadius);
    config.maxEdgeLen = static_cast<int>(NavMaxEdgeLengthWorld / cs);
    config.maxSimplificationError = generation.maxSimplificationError;
    const float minRegion = generation.minRegionArea / cs;
    const float mergeRegion = generation.mergeRegionSize / cs;
    config.minRegionArea = static_cast<int>(minRegion * minRegion);
    config.mergeRegionArea = static_cast<int>(mergeRegion * mergeRegion);
    config.maxVertsPerPoly = NavMaxVertsPerPoly;
    config.tileSize = static_cast<int>(tileVoxels);
    config.borderSize = config.walkableRadius + NavBorderPadding;
    config.width = config.tileSize + config.borderSize * 2;
    config.height = config.tileSize + config.borderSize * 2;
    config.detailSampleDist = NavDetailSampleDistance;
    config.detailSampleMaxError = NavDetailSampleMaxError;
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

bool InsideBuildBounds(const NavBuildPlan& plan, float x, float y, float z) noexcept {
    return x >= plan.boundsMin[0] && x <= plan.boundsMax[0] && y >= plan.boundsMin[1] &&
           y <= plan.boundsMax[1] && z >= plan.boundsMin[2] && z <= plan.boundsMax[2];
}

// 빌드 경계(agent 반경만큼 넓힌 상자) 밖 span을 걸을 수 없게 표시한다(UE ApplyVoxelFilter —
// RecastNavMeshGenerator.cpp:2282–2356, bPerformVoxelFiltering 기본 참). span의 두 모서리(아래
// 앞·위 뒤)가 모두 밖일 때만 지운다. 넓힌 만큼은 뒤의 침식이 깎으므로 navmesh 가장자리가 경계에
// 온다.
void FilterOutsideBounds(rcHeightfield& solid, const NavBuildPlan& plan) noexcept {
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
                if (!InsideBuildBounds(plan, x0, low, z0) &&
                    !InsideBuildBounds(plan, x0 + solid.cs, high, z0 + solid.cs)) {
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

// tile (tx, ty) 하나를 지어 navmesh에 더한다. 다각형이 없으면 false다(빈 tile — 오류 아님).
Result<bool> BuildTile(int tx, int ty, const NavBuildPlan& plan, const NavRecastInput& input,
                       const NavAgentSettings& agent, NavRegionPartitioning partitioning,
                       rcContext& context, Array<int>& tileTriangles, Array<unsigned char>& areas,
                       dtNavMesh& mesh) noexcept {
    rcConfig config = plan.config;
    const float border = static_cast<float>(config.borderSize) * config.cs;
    config.bmin[0] = static_cast<float>(tx) * plan.tileWidth - border;
    config.bmin[1] = plan.minHeight;
    config.bmin[2] = static_cast<float>(ty) * plan.tileWidth - border;
    config.bmax[0] = static_cast<float>(tx + 1) * plan.tileWidth + border;
    config.bmax[1] = plan.maxHeight;
    config.bmax[2] = static_cast<float>(ty + 1) * plan.tileWidth + border;

    // tile 영역(가장자리 포함)과 x·z 경계가 겹치는 삼각형만 모은다.
    tileTriangles.Clear();
    const usize triangleCount = input.triangles.Size() / 3;
    for (usize t = 0; t < triangleCount; ++t) {
        const float* bounds = &input.triangleBounds[t * 4];
        if (bounds[0] > config.bmax[0] || bounds[2] < config.bmin[0] ||
            bounds[1] > config.bmax[2] || bounds[3] < config.bmin[2]) {
            continue;
        }

        if (!tileTriangles.TryReserve(tileTriangles.Size() + 3)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize k = 0; k < 3; ++k) {
            (void)tileTriangles.TryPushBack(input.triangles[t * 3 + k]);
        }
    }

    if (tileTriangles.IsEmpty()) {
        return Result<bool>::Success(false);
    }

    const int tileTriangleCount = static_cast<int>(tileTriangles.Size() / 3);
    if (!areas.TryResize(static_cast<usize>(tileTriangleCount))) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    memset(areas.Data(), 0, areas.Size());
    NavTileWork work;
    work.solid = rcAllocHeightfield();
    if (work.solid == nullptr ||
        !rcCreateHeightfield(&context, *work.solid, config.width, config.height, config.bmin,
                             config.bmax, config.cs, config.ch)) {
        return Result<bool>::Failure(StepFailed("heightfield", tx, ty));
    }

    const int vertexCount = static_cast<int>(input.vertices.Size() / 3);
    rcMarkWalkableTriangles(&context, config.walkableSlopeAngle, input.vertices.Data(), vertexCount,
                            tileTriangles.Data(), tileTriangleCount, areas.Data());
    if (!rcRasterizeTriangles(&context, input.vertices.Data(), vertexCount, tileTriangles.Data(),
                              areas.Data(), tileTriangleCount, *work.solid, config.walkableClimb)) {
        return Result<bool>::Failure(StepFailed("rasterize", tx, ty));
    }

    FilterOutsideBounds(*work.solid, plan);
    rcFilterLowHangingWalkableObstacles(&context, config.walkableClimb, *work.solid);
    rcFilterLedgeSpans(&context, config.walkableHeight, config.walkableClimb, *work.solid);
    rcFilterWalkableLowHeightSpans(&context, config.walkableHeight, *work.solid);

    work.compact = rcAllocCompactHeightfield();
    if (work.compact == nullptr ||
        !rcBuildCompactHeightfield(&context, config.walkableHeight, config.walkableClimb,
                                   *work.solid, *work.compact)) {
        return Result<bool>::Failure(StepFailed("compact heightfield", tx, ty));
    }

    rcFreeHeightField(work.solid);
    work.solid = nullptr;
    if (!rcErodeWalkableArea(&context, config.walkableRadius, *work.compact)) {
        return Result<bool>::Failure(StepFailed("erode", tx, ty));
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
        return Result<bool>::Failure(StepFailed("regions", tx, ty));
    }

    work.contours = rcAllocContourSet();
    if (work.contours == nullptr ||
        !rcBuildContours(&context, *work.compact, config.maxSimplificationError, config.maxEdgeLen,
                         *work.contours)) {
        return Result<bool>::Failure(StepFailed("contours", tx, ty));
    }

    if (work.contours->nconts == 0) {
        return Result<bool>::Success(false);
    }

    work.polyMesh = rcAllocPolyMesh();
    if (work.polyMesh == nullptr ||
        !rcBuildPolyMesh(&context, *work.contours, config.maxVertsPerPoly, *work.polyMesh)) {
        return Result<bool>::Failure(StepFailed("poly mesh", tx, ty));
    }

    if (work.polyMesh->npolys == 0) {
        return Result<bool>::Success(false);
    }

    work.detailMesh = rcAllocPolyMeshDetail();
    if (work.detailMesh == nullptr ||
        !rcBuildPolyMeshDetail(&context, *work.polyMesh, *work.compact, config.detailSampleDist,
                               config.detailSampleMaxError, *work.detailMesh)) {
        return Result<bool>::Failure(StepFailed("detail mesh", tx, ty));
    }

    if (work.polyMesh->nverts >= NavMaxTileVertices) {
        Log::Error(navigation::LogNavigation,
                   "Navmesh tile ({TileX}, {TileY}) has {Vertices} vertices (limit {Limit}): "
                   "reduce the tile size",
                   tx, ty, work.polyMesh->nverts, NavMaxTileVertices);
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // area는 그대로 둔다(Recast 걸을 수 있음 63 = UE RECAST_DEFAULT_AREA), flag는 걷기.
    for (int i = 0; i < work.polyMesh->npolys; ++i) {
        work.polyMesh->flags[i] = work.polyMesh->areas[i] == RC_NULL_AREA
                                      ? static_cast<unsigned short>(0)
                                      : NavPolyFlagWalk;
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

    unsigned char* data = nullptr;
    int dataSize = 0;
    if (!dtCreateNavMeshData(&params, &data, &dataSize)) {
        return Result<bool>::Failure(StepFailed("tile data", tx, ty));
    }

    const dtStatus added = mesh.addTile(data, dataSize, DT_TILE_FREE_DATA, 0, nullptr);
    if (dtStatusFailed(added)) {
        dtFree(data);
        return Result<bool>::Failure(StepFailed("add tile", tx, ty));
    }

    return Result<bool>::Success(true);
}

} // namespace

Result<NavMesh> NavMeshBuilder::Build(const NavGeometry& geometry, const Box<double>& bounds,
                                      const NavAgentSettings& agent,
                                      const NavMeshGenerationSettings& generation) noexcept {
    navigation::EnsureRecastRuntime();
    if (!NavAgentSettings::Validate(agent) || !NavMeshGenerationSettings::Validate(generation)) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: agent or generation settings are out of range");
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    if (!bounds.IsValid()) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: the bounds are empty or not finite");
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    NavBuildPlan plan;
    if (Result<void> configured = MakeConfig(agent, generation, plan); !configured) {
        return BuildFailure(configured.Error());
    }

    // 높이 범위가 span 높이 한도를 넘으면 위쪽 형상이 소리 없이 잘리므로 거부한다(UE는 span 높이를
    // 29 bit로 넓혀 쓴다 — upstream은 13 bit).
    const double heightVoxels = (bounds.max.z - bounds.min.z) / generation.cellHeight;
    if (heightVoxels > NavMaxSpanHeight) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: the bounds are {Voxels} cells high (limit {Limit})",
                     heightVoxels, NavMaxSpanHeight);
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    // 원점: 경계 중심을 tile 격자(X·Y)와 cell 높이(Z)에 맞춘 점(1.3절).
    const double tileWidth = static_cast<double>(plan.tileWidth);
    const double cellHeight = static_cast<double>(generation.cellHeight);
    const Vec3d center = (bounds.min + bounds.max) * 0.5;
    const Vec3d origin(math::Floor(center.x / tileWidth + 0.5) * tileWidth,
                       math::Floor(center.y / tileWidth + 0.5) * tileWidth,
                       math::Floor(center.z / cellHeight + 0.5) * cellHeight);

    // 경계의 Recast 범위: x = −(X − ox), y = Z − oz, z = −(Y − oy).
    const double minX = -(bounds.max.x - origin.x);
    const double maxX = -(bounds.min.x - origin.x);
    const double minZ = -(bounds.max.y - origin.y);
    const double maxZ = -(bounds.min.y - origin.y);
    plan.minHeight = static_cast<float>(bounds.min.z - origin.z);
    plan.maxHeight = static_cast<float>(bounds.max.z - origin.z);
    const double filterMargin =
        static_cast<double>(plan.config.walkableRadius) * static_cast<double>(plan.config.cs);
    plan.boundsMin[0] = static_cast<float>(minX - filterMargin);
    plan.boundsMin[1] = static_cast<float>(bounds.min.z - origin.z - filterMargin);
    plan.boundsMin[2] = static_cast<float>(minZ - filterMargin);
    plan.boundsMax[0] = static_cast<float>(maxX + filterMargin);
    plan.boundsMax[1] = static_cast<float>(bounds.max.z - origin.z + filterMargin);
    plan.boundsMax[2] = static_cast<float>(maxZ + filterMargin);
    const double firstTileX = math::Floor(minX / tileWidth);
    const double lastTileX = math::Floor(maxX / tileWidth);
    const double firstTileY = math::Floor(minZ / tileWidth);
    const double lastTileY = math::Floor(maxZ / tileWidth);
    const double tileCount = (lastTileX - firstTileX + 1.0) * (lastTileY - firstTileY + 1.0);
    if (!math::IsFinite(tileCount) || tileCount > static_cast<double>(NavMaxTiles)) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: the bounds need {Tiles} tiles (limit {Limit})",
                     tileCount, NavMaxTiles);
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    NavRecastInput input;
    if (Result<void> converted = ConvertInput(geometry, origin, input); !converted) {
        return BuildFailure(converted.Error());
    }

    auto state = UniquePtr<NavMesh::State>::TryMake(NavigationAllocator());
    if (!state) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    NavMesh::State& built = *state.Value();
    built.origin = origin;
    built.agent = agent;
    built.generation = generation;
    built.version = 1;
    built.mesh = dtAllocNavMesh();
    if (built.mesh == nullptr) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    dtNavMeshParams meshParams;
    memset(&meshParams, 0, sizeof(meshParams));
    meshParams.tileWidth = plan.tileWidth;
    meshParams.tileHeight = plan.tileWidth;
    meshParams.maxTiles = static_cast<int>(tileCount);
    meshParams.maxPolys = 1 << DT_POLY_BITS;
    if (dtStatusFailed(built.mesh->init(&meshParams))) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    navigation::RecastLogContext context;
    Array<int> tileTriangles(NavigationAllocator());
    Array<unsigned char> areas(NavigationAllocator());
    for (int ty = static_cast<int>(firstTileY); ty <= static_cast<int>(lastTileY); ++ty) {
        for (int tx = static_cast<int>(firstTileX); tx <= static_cast<int>(lastTileX); ++tx) {
            Result<bool> tile = BuildTile(tx, ty, plan, input, agent, generation.partitioning,
                                          context, tileTriangles, areas, *built.mesh);
            if (!tile) {
                return BuildFailure(tile.Error());
            }

            if (tile.Value()) {
                ++built.tileCount;
            }
        }
    }

    // 게임 스레드 질의 context와 질의 버퍼(3.1절).
    const usize corridorSize = generation.maxSearchNodes;
    const usize straightSize = corridorSize + 2;
    built.query = dtAllocNavMeshQuery();
    if (built.query == nullptr ||
        dtStatusFailed(
            built.query->init(built.mesh, static_cast<int>(generation.maxSearchNodes))) ||
        !built.corridor.TryResize(corridorSize) ||
        !built.straightPoints.TryResize(straightSize * 3) ||
        !built.straightFlags.TryResize(straightSize) ||
        !built.straightRefs.TryResize(straightSize)) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    return Result<NavMesh>::Success(NavMesh(Move(state.Value())));
}

} // namespace rocks
