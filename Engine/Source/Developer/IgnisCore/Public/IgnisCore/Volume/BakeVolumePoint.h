#pragma once

#include <Core/Math/Vector3.h>
#include <IgnisCore/Volume/BakeVolumeBrick.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>

namespace rocks::ignis {

// 볼륨 라이트맵의 표본점 하나다.
struct BakeVolumePoint {
    // world 격자 번호다. 표본열의 seed가 된다.
    BakeVolumeGridPoint gridPoint;
    // 장면 원점 기준 자리(cm)다.
    Vec3d position;
    // 이 점을 가진 벽돌의 표본 간격(cm)이다. 표본마다 자리를 이 절반까지 흔든다.
    double spacing = 0.0;
};

// brick 안 표본점 index(x + y·4 + z·16)다.
//
// 예: const BakeVolumePoint point = BakeVolumePointOf(tree.grid, tree.bricks[0], 5);
inline BakeVolumePoint BakeVolumePointOf(const BakeVolumeGrid& grid, const BakeVolumeBrick& brick,
                                         uint32 index) noexcept {
    const IntVec3 sample = brick.SampleAt(index);
    return BakeVolumePoint{.gridPoint = grid.GridPointAt(sample),
                           .position = grid.PointAt(sample),
                           .spacing = grid.cellSize * BakeVolumeBrickCells(brick.step)};
}

} // namespace rocks::ignis
