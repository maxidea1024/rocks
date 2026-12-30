#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/TypeHash.h>

// voxel 격자의 칸 하나다(Docs/Design/Polyte 10.2절).
namespace rocks::polyte_build {

struct VoxelCell {
    int32 x = 0;
    int32 y = 0;
    int32 z = 0;

    constexpr bool operator==(const VoxelCell& other) const noexcept = default;

    // z, y, x 차례다.
    constexpr bool operator<(const VoxelCell& other) const noexcept {
        return z != other.z ? z < other.z : y != other.y ? y < other.y : x < other.x;
    }
};

// 크기가 size(cm)인 격자의 칸들이다.
struct VoxelCells {
    explicit VoxelCells(Allocator& allocator) noexcept : cells(allocator) {
    }

    double size = 0.0;
    Array<VoxelCell> cells;
};

} // namespace rocks::polyte_build

namespace rocks {

template <>
struct Hash<polyte_build::VoxelCell> {
    uint64 operator()(const polyte_build::VoxelCell& cell) const noexcept {
        const uint64 xy = static_cast<uint64>(static_cast<uint32>(cell.x)) |
                          static_cast<uint64>(static_cast<uint32>(cell.y)) << 32;
        return HashCombine(MixHash(xy), MixHash(static_cast<uint32>(cell.z)));
    }
};

} // namespace rocks
