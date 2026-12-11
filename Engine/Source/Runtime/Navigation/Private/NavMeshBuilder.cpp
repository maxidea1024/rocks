// navmesh tile 빌드(Docs/Design/Navigation 2.3절 — upstream Sample_TileMesh::buildTileMesh 순서,
// 결정 ND6).
#include <Navigation/NavMeshBuilder.h>

#include "NavAreaMarking.h"
#include "NavCoordinates.h"
#include "NavMeshState.h"
#include "NavValidation.h"
#include "NavigationLog.h"
#include "RecastLogContext.h"
#include "RecastRuntime.h"

#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Task/ParallelFor.h>
#include <Task/WorkerScheduler.h>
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
// heightfield 한 변 voxel 상한이다(UE MaxHeightfieldSize — RecastNavMeshGenerator.cpp:96. 넘으면
// Recast 안 int 넓이 계산이 넘칠 수 있다).
constexpr double NavMaxHeightfieldSize = 16381.0;
// span 높이 상한(voxel)이다(upstream RC_SPAN_HEIGHT_BITS 13 — 넘는 높이는 rasterize가 잘라 버린다).
constexpr double NavMaxSpanHeight = static_cast<double>(RC_SPAN_MAX_HEIGHT);
// tile 번호 절댓값 상한이다(int tile 번호와 tx + 1이 넘치지 않게).
constexpr double NavMaxTileCoordinate = static_cast<double>(1 << 30);
// 원점에서 tile 범위(가장자리 포함)까지의 거리 상한(cm)이다. Recast는 float라 이 안에서 좌표 간격이
// 0.5 cm 이하다(1.3절 — 2^22 cm, 약 41 km). 떨어진 경계 여럿이면 원점이 그 사이 빈 곳에 놓여
// 경계가 모두 멀 수 있으므로 정밀도가 무너지기 전에 거부한다(UE는 Recast를 double로 쓴다).
constexpr double NavMaxRecastCoordinate = 4194304.0;
// 넓힌 경계 상자 하나의 float 수다(min x·y·z, max x·y·z).
constexpr usize NavFilterBoxFloats = 6;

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

// tile 빌드 공통 값이다. filterBounds는 빌드 경계마다 agent 반경만큼 넓힌 Recast 상자(min x·y·z,
// max x·y·z — NavFilterBoxFloats개씩)다(경계 밖 span 거르기 — UE ApplyVoxelFilter).
struct NavBuildPlan {
    NavBuildPlan() noexcept : filterBounds(NavigationAllocator()) {
    }

    rcConfig config{};
    float tileWidth = 0.0f;
    float minHeight = 0.0f;
    float maxHeight = 0.0f;
    Array<float> filterBounds;
};

// 지을 tile 하나다. firstTriangle·triangleCount는 NavTileList::triangles의 이 tile 삼각형 번호
// 범위다. data는 지은 Detour tile 데이터다(addTile이 넘겨받기 전까지 NavTileList가 푼다).
struct NavTileTask {
    int tx = 0;
    int ty = 0;
    usize firstTriangle = 0;
    usize triangleCount = 0;
    unsigned char* data = nullptr;
    int dataSize = 0;
};

// 지을 tile 목록((ty, tx) 순서 — NV1 직렬 순서)과 tile별 삼각형 번호다.
struct NavTileList {
    NavTileList() noexcept : tasks(NavigationAllocator()), triangles(NavigationAllocator()) {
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
};

// 빌드 경계 하나가 덮는 tile 범위(tile 번호, 양 끝 포함)와 Recast x·z 범위다.
struct NavBoundsTiles {
    double minX = 0.0;
    double maxX = 0.0;
    double minZ = 0.0;
    double maxZ = 0.0;
    double firstX = 0.0;
    double lastX = 0.0;
    double firstY = 0.0;
    double lastY = 0.0;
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

// 넓힌 경계 상자(Recast min x·y·z, max x·y·z)가 점을 품는지 본다.
bool InsideFilterBox(const float* box, float x, float y, float z) noexcept {
    return x >= box[0] && x <= box[3] && y >= box[1] && y <= box[4] && z >= box[2] && z <= box[5];
}

// 빌드 경계(agent 반경만큼 넓힌 상자들) 밖 span을 걸을 수 없게 표시한다(UE ApplyVoxelFilter —
// RecastNavMeshGenerator.cpp:2282–2356, bPerformVoxelFiltering 기본 참). span의 두 모서리(아래
// 앞·위 뒤)가 tile과 겹치는 넓힌 경계 모두의 밖일 때만 지운다. 넓힌 만큼은 뒤의 침식이 깎으므로
// navmesh 가장자리가 경계에 온다.
void FilterOutsideBounds(rcHeightfield& solid, const NavBuildPlan& plan,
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
                    const float* bounds = &plan.filterBounds[box * NavFilterBoxFloats];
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

// tile (tx, ty)의 Recast heightfield 범위(가장자리 borderSize·cs 포함)다.
void TileRecastBounds(int tx, int ty, const NavBuildPlan& plan, float* bmin, float* bmax) noexcept {
    const float border = static_cast<float>(plan.config.borderSize) * plan.config.cs;
    bmin[0] = static_cast<float>(tx) * plan.tileWidth - border;
    bmin[1] = plan.minHeight;
    bmin[2] = static_cast<float>(ty) * plan.tileWidth - border;
    bmax[0] = static_cast<float>(tx + 1) * plan.tileWidth + border;
    bmax[1] = plan.maxHeight;
    bmax[2] = static_cast<float>(ty + 1) * plan.tileWidth + border;
}

// 삼각형 x·z 경계(minX, minZ, maxX, maxZ)가 tile 범위와 겹치는지 본다(경계 닿음 포함).
bool TriangleTouchesTile(const float* triangle, const float* bmin, const float* bmax) noexcept {
    return triangle[0] <= bmax[0] && triangle[2] >= bmin[0] && triangle[1] <= bmax[2] &&
           triangle[3] >= bmin[2];
}

bool TileBefore(const NavTileTask& a, const NavTileTask& b) noexcept {
    return a.ty != b.ty ? a.ty < b.ty : a.tx < b.tx;
}

// 빌드 경계 하나의 Recast 범위와 tile 범위다(x = −(X − ox), z = −(Y − oy)).
NavBoundsTiles TilesOf(const Box<double>& box, const Vec3d& origin, double tileWidth) noexcept {
    NavBoundsTiles tiles;
    tiles.minX = -(box.max.x - origin.x);
    tiles.maxX = -(box.min.x - origin.x);
    tiles.minZ = -(box.max.y - origin.y);
    tiles.maxZ = -(box.min.y - origin.y);
    tiles.firstX = math::Floor(tiles.minX / tileWidth);
    tiles.lastX = math::Floor(tiles.maxX / tileWidth);
    tiles.firstY = math::Floor(tiles.minZ / tileWidth);
    tiles.lastY = math::Floor(tiles.maxZ / tileWidth);
    return tiles;
}

// tile 번호가 int에 들고 tile 범위(가장자리 border 포함)가 float 정밀도 한도 안인지 본다.
bool TileRangeInLimits(const NavBoundsTiles& tiles, double tileWidth, double border) noexcept {
    if (!math::IsFinite(tiles.firstX) || !math::IsFinite(tiles.lastX) ||
        !math::IsFinite(tiles.firstY) || !math::IsFinite(tiles.lastY) ||
        tiles.firstX < -NavMaxTileCoordinate || tiles.lastX > NavMaxTileCoordinate ||
        tiles.firstY < -NavMaxTileCoordinate || tiles.lastY > NavMaxTileCoordinate) {
        return false;
    }

    const double reach = math::Max(math::Max(math::Abs(tiles.firstX * tileWidth - border),
                                             math::Abs((tiles.lastX + 1.0) * tileWidth + border)),
                                   math::Max(math::Abs(tiles.firstY * tileWidth - border),
                                             math::Abs((tiles.lastY + 1.0) * tileWidth + border)));
    return reach <= NavMaxRecastCoordinate;
}

int ClampTile(double tile, int minimum, int maximum) noexcept {
    return static_cast<int>(
        math::Clamp(tile, static_cast<double>(minimum), static_cast<double>(maximum)));
}

// 삼각형 번호를 tile마다 나눈다(tasks[i].firstTriangle·triangleCount가 triangles 범위, 삼각형
// 번호 오름차순). 후보 tile은 삼각형 x·z 경계를 borderSize·cs만큼 넓혀 tile 격자로 센다(float
// 반올림에 한 칸 여유). 겹침 판정은 tile 빌드와 같은 float 범위다. 후보가 지을 tile보다 많으면(넓은
// 삼각형) 지을 tile을 차례로 본다.
Result<void> BucketTriangles(const NavBuildPlan& plan, const NavRecastInput& input,
                             NavTileList& tiles) noexcept {
    Array<NavTileTask>& tasks = tiles.tasks;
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
    const usize triangleCount = input.triangles.Size() / 3;

    auto visit = [&](usize triangle, auto&& onTile) noexcept {
        const float* bounds = &input.triangleBounds[triangle * 4];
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
            if (TriangleTouchesTile(bounds, bmin, bmax)) {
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
    for (usize triangle = 0; triangle < triangleCount; ++triangle) {
        visit(triangle, [&](usize index) noexcept {
            ++tasks[index].triangleCount;
            ++total;
        });
    }

    if (!tiles.triangles.TryResize(total)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize offset = 0;
    for (NavTileTask& task : tasks) {
        task.firstTriangle = offset;
        offset += task.triangleCount;
        task.triangleCount = 0;
    }

    for (usize triangle = 0; triangle < triangleCount; ++triangle) {
        visit(triangle, [&](usize index) noexcept {
            NavTileTask& task = tasks[index];
            tiles.triangles[task.firstTriangle + task.triangleCount] =
                static_cast<uint32>(triangle);
            ++task.triangleCount;
        });
    }

    return Result<void>::Success();
}

// 한 batch의 tile 작업 buffer다(batch 안 tile마다 다시 쓴다).
struct NavTileBuffers {
    NavTileBuffers() noexcept
        : triangles(NavigationAllocator()), areas(NavigationAllocator()),
          boxes(NavigationAllocator()) {
    }

    Array<int> triangles;
    Array<unsigned char> areas;
    Array<uint32> boxes;
};

// tile 하나를 지어 task.data에 Detour tile 데이터를 둔다. 다각형이 없으면 data는 null이다(빈 tile —
// 오류 아님). 다른 tile과 공유하는 것은 읽기만 하므로 worker에서 동시에 불러도 된다.
ErrorCode BuildTile(NavTileTask& task, const NavBuildPlan& plan, const NavRecastInput& input,
                    Span<const uint32> triangleNumbers, const NavAgentSettings& agent,
                    NavRegionPartitioning partitioning, const navigation::NavMarkPlan& marks,
                    const NavAreaTable& areaTable, rcContext& context,
                    NavTileBuffers& buffers) noexcept {
    if (triangleNumbers.IsEmpty()) {
        return ErrorCode::None;
    }

    const int tx = task.tx;
    const int ty = task.ty;
    rcConfig config = plan.config;
    TileRecastBounds(tx, ty, plan, config.bmin, config.bmax);

    Array<int>& tileTriangles = buffers.triangles;
    tileTriangles.Clear();
    if (!tileTriangles.TryReserve(triangleNumbers.Size() * 3)) {
        return ErrorCode::OutOfMemory;
    }

    for (const uint32 triangle : triangleNumbers) {
        for (usize k = 0; k < 3; ++k) {
            (void)tileTriangles.TryPushBack(input.triangles[triangle * 3 + k]);
        }
    }

    // tile과 겹치는 넓힌 경계만 거르기에 쓴다(UE도 tile과 겹치는 경계 목록을 본다).
    buffers.boxes.Clear();
    const usize boxCount = plan.filterBounds.Size() / NavFilterBoxFloats;
    for (usize box = 0; box < boxCount; ++box) {
        const float* bounds = &plan.filterBounds[box * NavFilterBoxFloats];
        if (bounds[0] <= config.bmax[0] && bounds[3] >= config.bmin[0] &&
            bounds[2] <= config.bmax[2] && bounds[5] >= config.bmin[2] &&
            !buffers.boxes.TryPushBack(static_cast<uint32>(box))) {
            return ErrorCode::OutOfMemory;
        }
    }

    const int tileTriangleCount = static_cast<int>(tileTriangles.Size() / 3);
    Array<unsigned char>& areas = buffers.areas;
    if (!areas.TryResize(static_cast<usize>(tileTriangleCount))) {
        return ErrorCode::OutOfMemory;
    }

    memset(areas.Data(), 0, areas.Size());
    NavTileWork work;
    work.solid = rcAllocHeightfield();
    if (work.solid == nullptr ||
        !rcCreateHeightfield(&context, *work.solid, config.width, config.height, config.bmin,
                             config.bmax, config.cs, config.ch)) {
        return StepFailed("heightfield", tx, ty);
    }

    const int vertexCount = static_cast<int>(input.vertices.Size() / 3);
    rcMarkWalkableTriangles(&context, config.walkableSlopeAngle, input.vertices.Data(), vertexCount,
                            tileTriangles.Data(), tileTriangleCount, areas.Data());
    if (!rcRasterizeTriangles(&context, input.vertices.Data(), vertexCount, tileTriangles.Data(),
                              areas.Data(), tileTriangleCount, *work.solid, config.walkableClimb)) {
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

    if (!dtCreateNavMeshData(&params, &task.data, &task.dataSize)) {
        task.data = nullptr;
        return StepFailed("tile data", tx, ty);
    }

    return ErrorCode::None;
}

Result<NavMesh> RejectBounds(const char* reason) noexcept {
    Log::Warning(navigation::LogNavigation, "Navmesh build rejected: {Reason}",
                 StringView(reason, strlen(reason)));
    return BuildFailure(ErrorCode::InvalidArgument);
}

} // namespace

Result<NavMesh> NavMeshBuilder::Build(const NavGeometry& geometry, Span<const Box<double>> bounds,
                                      const NavAgentSettings& agent,
                                      const NavMeshGenerationSettings& generation,
                                      const NavAreaTable& areas,
                                      WorkerScheduler* scheduler) noexcept {
    navigation::EnsureRecastRuntime();
    if (!NavAgentSettings::Validate(agent) || !NavMeshGenerationSettings::Validate(generation)) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: agent or generation settings are out of range");
        return BuildFailure(ErrorCode::InvalidArgument);
    }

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

    NavBuildPlan plan;
    if (Result<void> configured = MakeConfig(agent, generation, plan); !configured) {
        return BuildFailure(configured.Error());
    }

    // 높이 범위가 span 높이 한도를 넘으면 위쪽 형상이 소리 없이 잘리므로 거부한다(UE는 span 높이를
    // 29 bit로 넓혀 쓴다 — upstream은 13 bit). 경계 여럿이면 합 상자의 높이다.
    const double heightVoxels = (united.max.z - united.min.z) / generation.cellHeight;
    if (heightVoxels > NavMaxSpanHeight) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: the bounds are {Voxels} cells high (limit {Limit})",
                     heightVoxels, NavMaxSpanHeight);
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    // 원점: 합 상자 중심을 tile 격자(X·Y)와 cell 높이(Z)에 맞춘 점(1.3절).
    const double tileWidth = static_cast<double>(plan.tileWidth);
    const double cellHeight = static_cast<double>(generation.cellHeight);
    const Vec3d center = (united.min + united.max) * 0.5;
    const Vec3d origin(math::Floor(center.x / tileWidth + 0.5) * tileWidth,
                       math::Floor(center.y / tileWidth + 0.5) * tileWidth,
                       math::Floor(center.z / cellHeight + 0.5) * cellHeight);
    plan.minHeight = static_cast<float>(united.min.z - origin.z);
    plan.maxHeight = static_cast<float>(united.max.z - origin.z);

    // 경계마다 넓힌 거르기 상자와 tile 범위다. tile 수는 경계마다 더한 값으로 한도를 본다.
    const double filterMargin =
        static_cast<double>(plan.config.walkableRadius) * static_cast<double>(plan.config.cs);
    if (!plan.filterBounds.TryReserve(bounds.Size() * NavFilterBoxFloats)) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    const double border =
        static_cast<double>(plan.config.borderSize) * static_cast<double>(plan.config.cs);
    double requestedTiles = 0.0;
    for (const Box<double>& box : bounds) {
        const NavBoundsTiles tiles = TilesOf(box, origin, tileWidth);
        if (!TileRangeInLimits(tiles, tileWidth, border)) {
            Log::Warning(navigation::LogNavigation,
                         "Navmesh build rejected: a build bounds box reaches farther than "
                         "{Limit} cm from the navmesh origin (float precision limit)",
                         NavMaxRecastCoordinate);
            return BuildFailure(ErrorCode::InvalidArgument);
        }

        const float filter[NavFilterBoxFloats] = {
            static_cast<float>(tiles.minX - filterMargin),
            static_cast<float>(box.min.z - origin.z - filterMargin),
            static_cast<float>(tiles.minZ - filterMargin),
            static_cast<float>(tiles.maxX + filterMargin),
            static_cast<float>(box.max.z - origin.z + filterMargin),
            static_cast<float>(tiles.maxZ + filterMargin)};
        for (const float value : filter) {
            (void)plan.filterBounds.TryPushBack(value);
        }

        requestedTiles += (tiles.lastX - tiles.firstX + 1.0) * (tiles.lastY - tiles.firstY + 1.0);
    }

    if (requestedTiles > static_cast<double>(NavMaxTiles)) {
        Log::Warning(navigation::LogNavigation,
                     "Navmesh build rejected: the bounds need {Tiles} tiles (limit {Limit})",
                     requestedTiles, NavMaxTiles);
        return BuildFailure(ErrorCode::InvalidArgument);
    }

    NavTileList tiles;
    if (!tiles.tasks.TryReserve(static_cast<usize>(requestedTiles))) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    for (const Box<double>& box : bounds) {
        const NavBoundsTiles range = TilesOf(box, origin, tileWidth);
        for (int ty = static_cast<int>(range.firstY); ty <= static_cast<int>(range.lastY); ++ty) {
            for (int tx = static_cast<int>(range.firstX); tx <= static_cast<int>(range.lastX);
                 ++tx) {
                NavTileTask task;
                task.tx = tx;
                task.ty = ty;
                (void)tiles.tasks.TryPushBack(task);
            }
        }
    }

    // 겹친 경계가 함께 덮는 tile은 한 번만 짓는다.
    algo::Sort(tiles.tasks.View(), [](const NavTileTask& a, const NavTileTask& b) noexcept {
        return TileBefore(a, b);
    });
    usize unique = 0;
    for (usize i = 0; i < tiles.tasks.Size(); ++i) {
        if (unique == 0 || TileBefore(tiles.tasks[unique - 1], tiles.tasks[i])) {
            tiles.tasks[unique++] = tiles.tasks[i];
        }
    }

    (void)tiles.tasks.TryResize(unique);

    NavRecastInput input;
    if (Result<void> converted = ConvertInput(geometry, origin, input); !converted) {
        return BuildFailure(converted.Error());
    }

    if (Result<void> bucketed = BucketTriangles(plan, input, tiles); !bucketed) {
        return BuildFailure(bucketed.Error());
    }

    navigation::NavMarkPlan marks;
    if (Result<void> prepared = navigation::PrepareAreaModifiers(
            geometry, areas, origin, agent.radius, generation.cellHeight, marks);
        !prepared) {
        return BuildFailure(prepared.Error());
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
    built.mesh = dtAllocNavMesh();
    if (built.mesh == nullptr) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    dtNavMeshParams meshParams;
    memset(&meshParams, 0, sizeof(meshParams));
    meshParams.tileWidth = plan.tileWidth;
    meshParams.tileHeight = plan.tileWidth;
    meshParams.maxTiles = static_cast<int>(tiles.tasks.Size());
    meshParams.maxPolys = 1 << DT_POLY_BITS;
    if (dtStatusFailed(built.mesh->init(&meshParams))) {
        return BuildFailure(ErrorCode::OutOfMemory);
    }

    // tile을 짓는다(scheduler가 있으면 worker와 함께 — batch마다 Recast 문맥·buffer). 첫 실패
    // tile의 오류가 빌드 결과다(ParallelFor는 순차 실행에서 처음 만나는 실패를 돌려준다).
    auto buildTiles = [&](usize begin, usize end) noexcept -> ErrorCode {
        navigation::RecastLogContext context;
        NavTileBuffers buffers;
        for (usize i = begin; i < end; ++i) {
            NavTileTask& task = tiles.tasks[i];
            const Span<const uint32> numbers(tiles.triangles.Data() + task.firstTriangle,
                                             task.triangleCount);
            const ErrorCode error =
                BuildTile(task, plan, input, numbers, agent, generation.partitioning, marks, areas,
                          context, buffers);
            if (error != ErrorCode::None) {
                return error;
            }
        }

        return ErrorCode::None;
    };

    if (scheduler != nullptr) {
        if (Result<void> done =
                ParallelFor(*scheduler, NavigationAllocator(), tiles.tasks.Size(), buildTiles);
            !done) {
            return BuildFailure(done.Error());
        }
    } else if (const ErrorCode error = buildTiles(0, tiles.tasks.Size());
               error != ErrorCode::None) {
        return BuildFailure(error);
    }

    // navmesh에 더하기는 부른 스레드에서 tile 순서대로 한다(결과가 scheduler 유무와 같다).
    for (NavTileTask& task : tiles.tasks) {
        if (task.data == nullptr) {
            continue;
        }

        const dtStatus added =
            built.mesh->addTile(task.data, task.dataSize, DT_TILE_FREE_DATA, 0, nullptr);
        if (dtStatusFailed(added)) {
            return BuildFailure(StepFailed("add tile", task.tx, task.ty));
        }

        task.data = nullptr;
        ++built.tileCount;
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
