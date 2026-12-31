#include "PolyteVoxelBricks.h"

#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Math/MathUtility.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_voxel_bricks {

constexpr int32 Side = PolyteBrickSide;
constexpr uint32 BrickCells = PolyteBrickSide * PolyteBrickSide * PolyteBrickSide;

struct Item {
    uint32 section = 0;
    // 4칸 격자에 맞춘 자리다. 음수도 내림이다.
    VoxelCell block;
    uint32 voxel = 0;
};

VoxelCell BlockOf(const VoxelCell& cell) noexcept {
    return VoxelCell{cell.x & ~(Side - 1), cell.y & ~(Side - 1), cell.z & ~(Side - 1)};
}

} // namespace polyte_voxel_bricks

} // namespace

Result<void> BuildVoxelBricks(Span<const Voxel> voxels, VoxelBricks& out) noexcept {
    using namespace polyte_voxel_bricks;
    Allocator& allocator = out.bricks.GetAllocator();
    out.bricks.Clear();
    out.voxels.Clear();
    Array<Item> items(allocator);
    HashMap<VoxelCell, uint32> places(allocator);
    Array<uint8> taken(allocator);
    if (!items.TryReserve(voxels.Size()) || !out.voxels.TryReserve(voxels.Size()) ||
        !places.Reserve(voxels.Size()) || !FillArray(taken, voxels.Size(), uint8{0})) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < voxels.Size(); ++index) {
        const Voxel& voxel = voxels[index];
        (void)items.TryPushBack(Item{voxel.section, BlockOf(voxel.cell), index});
        if (auto placed = places.Insert(voxel.cell, index); !placed) {
            return Result<void>::Failure(placed.Error());
        }
    }

    algo::Sort(items.View(), [](const Item& a, const Item& b) noexcept {
        return a.section != b.section ? a.section < b.section
               : a.block == b.block   ? a.voxel < b.voxel
                                      : a.block < b.block;
    });
    for (usize first = 0; first < items.Size();) {
        usize end = first;
        VoxelCell origin;
        bool found = false;
        for (; end < items.Size() && items[end].section == items[first].section &&
               items[end].block == items[first].block;
             ++end) {
            if (taken[items[end].voxel] != 0) {
                continue;
            }

            // 비어 있는 앞쪽 줄은 버리고 옆 묶음의 칸으로 채운다.
            const VoxelCell& cell = voxels[items[end].voxel].cell;
            origin = found ? VoxelCell{math::Min(origin.x, cell.x), math::Min(origin.y, cell.y),
                                       math::Min(origin.z, cell.z)}
                           : cell;
            found = true;
        }

        const uint32 section = items[first].section;
        first = end;
        if (!found) {
            continue;
        }

        PolyteBrick brick;
        brick.x = origin.x;
        brick.y = origin.y;
        brick.z = origin.z;
        brick.firstVoxel = static_cast<uint32>(out.voxels.Size());
        brick.section = static_cast<uint16>(section);
        for (uint32 cell = 0; cell < BrickCells; ++cell) {
            const VoxelCell place{origin.x + static_cast<int32>(cell % 4),
                                  origin.y + static_cast<int32>(cell / 4 % 4),
                                  origin.z + static_cast<int32>(cell / 16)};
            const uint32* voxel = places.Find(place);
            if (voxel == nullptr || taken[*voxel] != 0 || voxels[*voxel].section != section) {
                continue;
            }

            taken[*voxel] = 1;
            brick.mask |= uint64{1} << cell;
            (void)out.voxels.TryPushBack(*voxel);
        }

        if (!out.bricks.TryPushBack(brick)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::polyte_build
