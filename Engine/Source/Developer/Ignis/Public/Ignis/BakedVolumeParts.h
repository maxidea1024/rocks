#pragma once

#include <Core/Math/Shapes.h>
#include <Ignis/BakedVolumePart.h>
#include <Ignis/LightBakeVolumeStatistics.h>

namespace rocks {

// 볼륨 라이트맵을 저장할 Level마다 나눈 것이다(Docs/Design/Ignis 14.18.8절). ReadBakedVolume이
// 채우고 BakePublishDesc::volume에 넘긴다.
struct ROCKS_IGNIS_API BakedVolumeParts {
    BakedVolumeParts() noexcept;
    BakedVolumeParts(BakedVolumeParts&&) noexcept = default;
    BakedVolumeParts& operator=(BakedVolumeParts&&) noexcept = default;

    // 볼륨을 굽지 않았다.
    bool IsEmpty() const noexcept {
        return indexCells.x == 0;
    }

    // world 범위(cm)와 색인의 칸 수다. 모든 몫이 같다.
    Box<double> bounds;
    IntVec3 indexCells;
    // 주 Level의 색인이다. 칸마다 RGBA8로 (벽돌 x, y, z, 벽돌이 덮는 칸 수)다. 다른 Level 몫의 칸은
    // 더 거친 벽돌을 가리킨다. 주 Level을 굽지 않았어도 저장된 것과 견줄 수 있게 만든다.
    Array<uint8> mainIndirection;
    // (level, levelInstance) 순서다.
    Array<BakedVolumePart> parts;
    LightBakeVolumeStatistics statistics;
};

} // namespace rocks
