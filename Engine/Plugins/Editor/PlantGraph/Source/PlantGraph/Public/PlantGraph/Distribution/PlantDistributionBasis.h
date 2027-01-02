#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 곡선의 가로축이 되는 비율이다(UE EPVDistributionBasis).
ROCKS_ENUM()
enum class PlantDistributionBasis : uint8 {
    // 식물의 밑동에서 0, 모든 가지의 끝에서 1이다.
    Plant,
    // 가지마다 밑동에서 0, 끝에서 1이다.
    Branch
};

} // namespace rocks::plant
