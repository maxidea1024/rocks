#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 자라다 휘어 땅에 닿은 가지의 일이다(UE EPVHitGroundBehaviour). 땅은 그 식물의 밑동 높이다.
ROCKS_ENUM()
enum class PlantGroundContact : uint8 {
    // 그 가지와 그 아래를 없앤다.
    Remove,
    // 땅을 따라 눕는다.
    Lie,
    Ignore
};

} // namespace rocks::plant
