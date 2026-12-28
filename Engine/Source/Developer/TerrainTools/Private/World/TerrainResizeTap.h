#pragma once

#include <Base/Types.h>

namespace rocks {

// 새 정점 하나가 읽는 옛 샘플 하나와 그 몫이다(TerrainResizeSampler).
struct TerrainResizeTap {
    // TerrainResizeSampler::Components의 번호다.
    int32 slot = 0;
    // 그 component 평면의 정점 번호다.
    int32 index = 0;
    uint32 weight = 0;
};

} // namespace rocks
