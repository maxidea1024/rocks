#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 눈이 줄기를 돌며 놓이는 꼴이다(Docs/Design/Foliage 16.7절 — UE EPVGrowthPhyllotaxyType).
ROCKS_ENUM()
enum class PlantPhyllotaxyType : uint8 {
    // 하나씩, 반 바퀴마다다.
    Alternate,
    // 마주 보는 둘이 같은 쪽에 난다.
    Opposite,
    // 마주 보는 둘이 마디마다 직각으로 어긋난다.
    Decussate,
    // 여럿이 둘러 난다.
    Whorled,
    // 하나씩, PlantSpiralForm의 각마다다.
    Spiral
};

} // namespace rocks::plant
