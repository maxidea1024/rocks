#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// Spiral이 마디마다 도는 각이다(UE EPVGrowthPhyllotaxyFormation).
ROCKS_ENUM()
enum class PlantSpiralForm : uint8 {
    // 180도다.
    Distichous,
    // 120도다.
    Tristichous,
    // 144도다.
    Pentastichous,
    // 135도다.
    Octastichous,
    // 0도다. additionalAngle로 정한다.
    Parastichous
};

} // namespace rocks::plant
