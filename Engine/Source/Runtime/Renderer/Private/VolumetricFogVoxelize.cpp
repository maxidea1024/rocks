#include <Renderer/VolumetricFogVoxelize.h>

#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>
#include <Renderer/VolumetricFogGrid.h>

// 볼륨 머티리얼 voxel화의 CPU 몫이다(Docs/Design/Renderer 40.5i절 VF5).
namespace rocks::render {

namespace {

// UE ComputeZSliceFromDepth(int32 — 0 쪽 버림)다. log 인자가 0 이하면 slice 0이다.
int32 VoxelizeSliceFromDepth(double depth, const Vec3d& zParams) noexcept {
    const double argument = depth * zParams.x + zParams.y;
    if (!(argument > 0.0)) {
        return 0;
    }

    return static_cast<int32>(platform::PlatformMath::Log2(argument) * zParams.z);
}

} // namespace

VolumetricFogVoxelAtlas ComputeVolumetricFogVoxelAtlas(IntVec3 grid, uint32 maxWidth) noexcept {
    VolumetricFogVoxelAtlas atlas;
    if (grid.x <= 0 || grid.y <= 0 || grid.z <= 0) {
        return atlas;
    }

    atlas.tileSize = IntVec2(grid.x, grid.y);
    atlas.tilesPerRow = math::Max(maxWidth / static_cast<uint32>(grid.x), 1u);
    const uint32 rows = (static_cast<uint32>(grid.z) + atlas.tilesPerRow - 1) / atlas.tilesPerRow;
    const uint32 columns = math::Min(atlas.tilesPerRow, static_cast<uint32>(grid.z));
    atlas.extent = IntVec2(static_cast<int32>(columns) * grid.x, static_cast<int32>(rows) * grid.y);
    return atlas;
}

IntVec2 VolumetricFogVoxelTileOrigin(const VolumetricFogVoxelAtlas& atlas, uint32 slice) noexcept {
    if (atlas.tilesPerRow == 0) {
        return IntVec2(0, 0);
    }

    return IntVec2(static_cast<int32>(slice % atlas.tilesPerRow) * atlas.tileSize.x,
                   static_cast<int32>(slice / atlas.tilesPerRow) * atlas.tileSize.y);
}

VolumetricFogVoxelCell VolumetricFogVoxelCellAt(const VolumetricFogVoxelAtlas& atlas,
                                                IntVec2 texel) noexcept {
    VolumetricFogVoxelCell cell;
    if (atlas.tileSize.x <= 0 || atlas.tileSize.y <= 0) {
        return cell;
    }

    const uint32 column = static_cast<uint32>(texel.x / atlas.tileSize.x);
    const uint32 row = static_cast<uint32>(texel.y / atlas.tileSize.y);
    cell.slice = row * atlas.tilesPerRow + column;
    cell.cell = IntVec2(texel.x % atlas.tileSize.x, texel.y % atlas.tileSize.y);
    return cell;
}

VolumetricFogSliceRange ComputeVolumetricFogSliceRange(const VolumetricFogView& volume,
                                                       double centerViewDepth,
                                                       double radius) noexcept {
    VolumetricFogSliceRange range;
    if (!volume.enabled || volume.grid.z <= 0) {
        return range;
    }

    // UE처럼 near·far를 자른 뒤 그 사이 전부다(적어도 한 slice — 가시성은 호출자가 본다).
    const int32 last = volume.grid.z - 1;
    const int32 nearSlice =
        math::Clamp(VoxelizeSliceFromDepth(centerViewDepth - radius, volume.zParams), 0, last);
    const int32 farSlice =
        math::Clamp(VoxelizeSliceFromDepth(centerViewDepth + radius, volume.zParams), 0, last);
    range.empty = false;
    range.nearSlice = static_cast<uint32>(nearSlice);
    range.count = static_cast<uint32>(farSlice - nearSlice + 1);
    return range;
}

} // namespace rocks::render
