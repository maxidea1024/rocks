#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 머티리얼의 수가 세대의 수와 다를 때 나누는 법이다(UE EMaterialDistributionMethod).
ROCKS_ENUM()
enum class PlantMaterialSpread : uint8 {
    // 차례대로 쓰고, 모자라면 마지막 것을 쓴다(UE Repeat).
    Clamp,
    // 모든 세대에 고르게 편다.
    Fit
};

} // namespace rocks::plant
