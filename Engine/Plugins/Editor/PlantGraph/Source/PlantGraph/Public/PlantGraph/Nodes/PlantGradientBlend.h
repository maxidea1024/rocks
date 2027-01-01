#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 식물을 따라 걸리는 배율과 가지를 따라 걸리는 배율을 섞는 법이다(Docs/Design/Foliage 15.4절 — UE
// EPVGradientBlendMode).
ROCKS_ENUM()
enum class PlantGradientBlend : uint8 {
    // 곱한다.
    Multiply,
    // 더하고 -1과 1 사이로 자른다.
    Add,
    // 작은 쪽이다.
    Min,
    // 큰 쪽이다.
    Max,
    // branchGradientBias만큼 가지 쪽으로 기운다.
    Lerp
};

} // namespace rocks::plant
