#pragma once

#include <IgnisCore/Volume/BakeVolumeTree.h>

namespace rocks::ignis {

// 나무 안 벽돌의 순서다: 단계 내림차순, 칸의 z, y, x.
inline bool BakeVolumeBrickLess(const BakeVolumeBrick& left,
                                const BakeVolumeBrick& right) noexcept {
    if (left.step != right.step) {
        return left.step > right.step;
    }

    if (left.cell.z != right.cell.z) {
        return left.cell.z < right.cell.z;
    }

    return left.cell.y != right.cell.y ? left.cell.y < right.cell.y : left.cell.x < right.cell.x;
}

} // namespace rocks::ignis
