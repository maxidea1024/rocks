#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 두 방향을 섞는 곡선의 가로축이다(UE EPVAimVectorBlendAttribute).
ROCKS_ENUM()
enum class PlantOrientationBasis : uint8 {
    // 식물의 밑동에서 0, 모든 가지의 끝에서 1이다.
    PlantGradient,
    // 위의 값을 놓일 수 있는 범위에서 0–1로 늘인 것이다.
    PlantGradientNormalized,
    // 가지의 밑동에서 0, 끝에서 1이다.
    BranchGradient,
    // 위의 값을 놓일 수 있는 범위에서 0–1로 늘인 것이다.
    BranchGradientNormalized,
    // 돌릴 방향이 아래면 0, 위면 1이다.
    Upwardness
};

} // namespace rocks::plant
