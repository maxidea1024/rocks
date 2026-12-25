#include <Renderer/RadiaShadowGrid.h>

#include <Core/Math/MathUtility.h>
#include <RenderData/RenderLightDesc.h>
#include <Renderer/RenderLightTable.h>
#include <Shared/DistanceFieldSceneLayout.h>
#include <Shared/RadiaShadowLayout.h>

namespace rocks::render {

namespace {

static_assert(RadiaShadowGrids::MaxGrids == RadiaShadowMaxGrids,
              "the frame holds every grid the shaders read");

// 한 변의 타일 수는 이 수의 배수다(UE).
constexpr uint32 RadiaShadowTileMultiple = 64;
// 셰이더(Radia/RadiaShadowGrid.rsh)와 같은 여유다.
constexpr double RadiaShadowGridSlack = 4.0e-6;
// 버퍼 하나가 32 MB와 128 MB를 넘지 않게 하는 칸 수다. 넘치면 전역 거리장을 추적한다.
constexpr uint64 RadiaShadowMaxBlocks = uint64{1} << 22;
constexpr uint64 RadiaShadowMaxListed = uint64{1} << 25;
// 객체와 상관없이 두는 묶음 칸 수와, 객체마다의 칸 수다. 큰 객체 하나는 묶음 수천 개에 걸칠 수
// 있다.
constexpr uint64 RadiaShadowBaseBlocks = 16384;
constexpr uint64 RadiaShadowBlocksPerObject = 4;

Vec3d RadiaShadowFromView(const RadiaShadowGrid& grid, const Vec3d& position) noexcept {
    return Vec3d(Dot(grid.axisX, position), Dot(grid.axisY, position), Dot(grid.toLight, position));
}

double RadiaShadowTileSize(const RadiaShadowGrid& grid) noexcept {
    return 2.0 * grid.radius / static_cast<double>(grid.tilesPerSide);
}

Vec3d AbsoluteVector(const Vec3d& value) noexcept {
    return Vec3d(math::Abs(value.x), math::Abs(value.y), math::Abs(value.z));
}

shader::ShaderFloat4 RadiaShadowRow(const Vec3d& value, double w) noexcept {
    return shader::ShaderFloat4{static_cast<float>(value.x), static_cast<float>(value.y),
                                static_cast<float>(value.z), static_cast<float>(w)};
}

bool CastsRadiaShadow(const RenderLightDesc& desc) noexcept {
    return desc.castShadows && desc.diffuseScale > 0.0f && desc.indirectLightingScale > 0.0f &&
           desc.direction.LengthSquared() > 0.0;
}

} // namespace

RadiaShadowGrid MakeRadiaShadowGrid(const Vec3d& toLight, double radius, float tileSize) noexcept {
    RadiaShadowGrid grid;
    grid.toLight = toLight * (1.0 / toLight.Length());
    // 광원과 가장 덜 나란한 축에서 시작한다.
    const Vec3d up = math::Abs(grid.toLight.z) < 0.9 ? Vec3d(0.0, 0.0, 1.0) : Vec3d(1.0, 0.0, 0.0);
    const Vec3d side = Cross(up, grid.toLight);
    grid.axisX = side * (1.0 / side.Length());
    grid.axisY = Cross(grid.toLight, grid.axisX);
    grid.radius = radius;
    const double wanted = math::Min(radius / static_cast<double>(tileSize) + 1.0,
                                    static_cast<double>(RadiaShadowMaxTilesPerSide));
    const uint32 tiles = static_cast<uint32>(wanted);
    grid.tilesPerSide =
        (tiles + RadiaShadowTileMultiple - 1) / RadiaShadowTileMultiple * RadiaShadowTileMultiple;
    return grid;
}

void BuildRadiaShadowGrids(const RenderLightTable& lights, Span<const uint32> directional,
                           const RadiaLightingSettings& settings, double farthestExtent,
                           RadiaShadowGrids& out) noexcept {
    out = RadiaShadowGrids{};
    if (!settings.meshDistanceFields) {
        return;
    }

    const double radius = farthestExtent * math::Sqrt(3.0);
    uint32 nextTile = 0;
    for (uint32 index = 0; index < directional.Size(); ++index) {
        const RenderLightDesc& desc = lights.Desc(directional[index]);
        if (out.count == RadiaShadowGrids::MaxGrids || !CastsRadiaShadow(desc)) {
            continue;
        }

        RadiaShadowGrid grid = MakeRadiaShadowGrid(desc.direction, radius, settings.shadowTileSize);
        grid.light = index;
        grid.firstTile = nextTile;
        nextTile += grid.TileCount();
        out.grids[out.count++] = grid;
    }
}

void PackRadiaShadowGrid(const RadiaShadowGrid& grid, Span<shader::ShaderFloat4> out) noexcept {
    out[RadiaShadowGridAxisX] = RadiaShadowRow(grid.axisX, grid.radius);
    out[RadiaShadowGridAxisY] = RadiaShadowRow(grid.axisY, grid.tilesPerSide);
    out[RadiaShadowGridToLight] = RadiaShadowRow(grid.toLight, grid.firstTile);
    out[RadiaShadowGridLight] =
        shader::ShaderFloat4{static_cast<float>(grid.light), 0.0f, 0.0f, 0.0f};
}

RadiaShadowCapacity RadiaShadowCapacityOf(Span<const RadiaShadowGrid> grids, uint32 objectCount,
                                          uint32 objectsPerTile) noexcept {
    RadiaShadowCapacity capacity;
    for (const RadiaShadowGrid& grid : grids) {
        capacity.tiles += grid.TileCount();
    }

    const uint64 blocks =
        (RadiaShadowBlocksPerObject * objectCount + RadiaShadowBaseBlocks) * grids.Size();
    capacity.blocks = static_cast<uint32>(math::Min(blocks, RadiaShadowMaxBlocks));
    // 묶음마다 타일이 64개이므로 그보다 많이 적을 수 없다.
    const uint64 listed =
        math::Min(uint64{objectsPerTile} * capacity.tiles,
                  uint64{capacity.blocks} * RadiaShadowBlockTiles * RadiaShadowBlockTiles);
    capacity.listed = static_cast<uint32>(math::Min(listed, RadiaShadowMaxListed));
    return capacity;
}

RadiaShadowBox ProjectRadiaShadowBox(const RadiaShadowGrid& grid,
                                     Span<const shader::ShaderFloat4> objectRow,
                                     const Vec3d& cameraLocation) noexcept {
    const shader::ShaderFloat4& high = objectRow[DistanceFieldObjectCenterHigh];
    const shader::ShaderFloat4& worldX = objectRow[DistanceFieldObjectVolumeToWorld];
    const shader::ShaderFloat4& worldY = objectRow[DistanceFieldObjectVolumeToWorld + 1];
    const shader::ShaderFloat4& worldZ = objectRow[DistanceFieldObjectVolumeToWorld + 2];
    const shader::ShaderFloat4& extent = objectRow[DistanceFieldObjectVolumeExtent];
    RadiaShadowBox box;
    box.center = RadiaShadowFromView(
        grid, Vec3d(high.x, high.y, high.z) + Vec3d(worldX.w, worldY.w, worldZ.w) - cameraLocation);
    box.edges[0] = RadiaShadowFromView(grid, Vec3d(worldX.x, worldY.x, worldZ.x) *
                                                 static_cast<double>(extent.x));
    box.edges[1] = RadiaShadowFromView(grid, Vec3d(worldX.y, worldY.y, worldZ.y) *
                                                 static_cast<double>(extent.y));
    box.edges[2] = RadiaShadowFromView(grid, Vec3d(worldX.z, worldY.z, worldZ.z) *
                                                 static_cast<double>(extent.z));
    box.halfSize =
        AbsoluteVector(box.edges[0]) + AbsoluteVector(box.edges[1]) + AbsoluteVector(box.edges[2]);
    return box;
}

bool RadiaShadowTilesTouch(const RadiaShadowGrid& grid, const RadiaShadowBox& box, uint32 tileX,
                           uint32 tileY, uint32 tiles) noexcept {
    const double tileSize = RadiaShadowTileSize(grid);
    const double squareHalf = 0.5 * tileSize * tiles;
    const double deltaX = tileX * tileSize - grid.radius + squareHalf - box.center.x;
    const double deltaY = tileY * tileSize - grid.radius + squareHalf - box.center.y;
    const double widened = squareHalf + grid.radius * RadiaShadowGridSlack;
    bool touches = math::Abs(deltaX) <= box.halfSize.x + widened &&
                   math::Abs(deltaY) <= box.halfSize.y + widened;
    // 세 모서리의 수직이 나머지 분리축이다.
    for (const Vec3d& axis : box.edges) {
        const double normalX = -axis.y;
        const double normalY = axis.x;
        double reach = widened * (math::Abs(normalX) + math::Abs(normalY));
        for (const Vec3d& edge : box.edges) {
            reach += math::Abs(edge.x * normalX + edge.y * normalY);
        }

        touches = touches && math::Abs(deltaX * normalX + deltaY * normalY) <= reach;
    }

    return touches;
}

bool FindRadiaShadowTile(const RadiaShadowGrid& grid, const Vec3d& position,
                         uint32& tile) noexcept {
    const Vec3d local = RadiaShadowFromView(grid, position);
    if (math::Max(math::Abs(local.x), math::Abs(local.y)) >= grid.radius ||
        local.z <= -grid.radius) {
        return false;
    }

    const double tileSize = RadiaShadowTileSize(grid);
    const auto coordinate = [&](double value) noexcept {
        const double index = math::Max((value + grid.radius) / tileSize, 0.0);
        return math::Min(static_cast<uint32>(index), grid.tilesPerSide - 1);
    };
    tile = grid.firstTile + coordinate(local.y) * grid.tilesPerSide + coordinate(local.x);
    return true;
}

} // namespace rocks::render
