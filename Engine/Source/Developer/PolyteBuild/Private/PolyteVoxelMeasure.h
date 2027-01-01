#pragma once

#include <PolyteBuild/PolyteVoxelSettings.h>

#include "PolyteSggx.h"
#include "PolyteVoxelCell.h"
#include "PolyteVoxelSource.h"

// 칸 하나가 원본을 얼마나 가리고 법선이 어떻게 흩어졌는지 잰다(Docs/Design/Polyte 10.3.3절, UE
// FCluster::Voxelize).
namespace rocks::polyte_build {

struct VoxelMeasure {
    // 센 광선 가운데 맞은 비율이다. 0이면 나머지 값에 뜻이 없다.
    double coverage = 0.0;
    // 센 광선 수로 나눈 것이다.
    SggxMatrix shape;
    // 맞은 자리 가운데 고르게 뽑은 하나다. 색과 UV를 여기서 읽는다.
    SurfacePoint point;
};

// 광선이 칸에 고르게 가도록 칸 번호로 섞은 표본을 쓴다. 같은 입력이면 결과가 같다.
ROCKS_POLYTEBUILD_API VoxelMeasure MeasureVoxel(const VoxelSource& source,
                                                const PolyteVoxelSettings& settings,
                                                const VoxelCell& cell, double size) noexcept;

// 칸 번호와 seed로 정한 [0, 1) 값이다.
double VoxelRandom(const VoxelCell& cell, uint32 seed) noexcept;

} // namespace rocks::polyte_build
