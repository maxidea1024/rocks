#pragma once

#include <Core/Math/IntVector.h>
#include <IgnisCore/Volume/BakeVolumeGrid.h>

namespace rocks::ignis {

// 볼륨 라이트맵의 벽돌 하나다.
struct BakeVolumeBrick {
    friend constexpr bool operator==(const BakeVolumeBrick&,
                                     const BakeVolumeBrick&) noexcept = default;

    // 낮은 쪽 꼭짓점의 색인 칸이다.
    IntVec3 cell;
    uint32 step = 0;
    // 이 벽돌을 가진 Level이다(BakeInstance::level). 단계 1과 2는 늘 주 Level(0)이다.
    uint32 level = 0;

    // 벽돌 안 표본점(x + y·4 + z·16)의 h₀ 단위 번호다.
    IntVec3 SampleAt(uint32 point) const noexcept {
        const int32 index = static_cast<int32>(point);
        const IntVec3 local(index % BakeVolumeBrickSize,
                            index / BakeVolumeBrickSize % BakeVolumeBrickSize,
                            index / (BakeVolumeBrickSize * BakeVolumeBrickSize));
        return cell * BakeVolumeBrickSize + local * BakeVolumeBrickCells(step);
    }
};

} // namespace rocks::ignis
