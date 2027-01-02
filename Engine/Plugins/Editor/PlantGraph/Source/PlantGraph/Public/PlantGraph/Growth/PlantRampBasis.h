#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 곡선의 가로축이 되는 길이다(UE EPVRampBasis).
ROCKS_ENUM()
enum class PlantRampBasis : uint8 {
    // 밑동에서 잰 길이 ÷ plantLength다.
    Plant,
    // 줄기에서 잰 길이 ÷ branchLength다.
    Branch
};

} // namespace rocks::plant
