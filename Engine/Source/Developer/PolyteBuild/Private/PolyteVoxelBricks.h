#pragma once

#include <PolyteBuild/PolyteBrick.h>

#include "PolyteVoxelThin.h"

// voxel을 brick으로 묶는다(Docs/Design/Polyte 10.3.6절).
namespace rocks::polyte_build {

struct VoxelBricks {
    explicit VoxelBricks(Allocator& allocator) noexcept : bricks(allocator), voxels(allocator) {
    }

    // 섹션 차례다. firstVoxel은 voxels 안 자리다.
    Array<PolyteBrick> bricks;
    // brick 차례로, brick 안에서는 칸 번호 차례로 놓은 voxel의 번호다.
    Array<uint32> voxels;
};

// 섹션이 다른 voxel은 다른 brick에 든다. 오류: 할당 실패.
ROCKS_POLYTEBUILD_API Result<void> BuildVoxelBricks(Span<const Voxel> voxels,
                                                    VoxelBricks& out) noexcept;

} // namespace rocks::polyte_build
