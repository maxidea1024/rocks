#pragma once

#include <Base/NumericLimits.h>
#include <Core/Result.h>

#include "PolyteVoxelMeasure.h"

// 잰 칸을 가려진 양에 맞는 수로 줄인다(Docs/Design/Polyte 10.3.4절).
namespace rocks::polyte_build {

struct Voxel {
    // 원본에서 잰 voxel이라는 뜻의 vertex 값이다.
    static constexpr uint32 Measured = NumericLimits<uint32>::Max();

    VoxelCell cell;
    VoxelMeasure measure;
    uint32 section = 0;
    // Measured가 아니면 measure.point 대신 이 정점(PolyteClusterSet)의 속성을 쓴다. 광선이 하나도
    // 맞지 않은 묶음에 남기는 voxel이다.
    uint32 vertex = Measured;
};

// 남은 수가 가림의 합과 같아질 때까지 가장 덜 가리는 voxel을 빼고, 그 가림을 이웃에 나눈다.
// voxels는 칸 차례로 정렬되어 있고, 끝난 뒤에도 그렇다. 뺀 칸은 dropped 끝에 더한다. voxels가 비어
// 있지 않으면 하나는 남는다. 오류: 할당 실패.
ROCKS_POLYTEBUILD_API Result<void> ThinVoxels(Array<Voxel>& voxels,
                                              Array<VoxelCell>& dropped) noexcept;

} // namespace rocks::polyte_build
