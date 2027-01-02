#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 가지의 머티리얼을 고르는 값이다(UE EUVMaterialMode).
ROCKS_ENUM()
enum class PlantMaterialMode : uint8 {
    Generation,
    // 늙은 가지가 첫 머티리얼이다.
    Age,
    // 굵은 가지가 첫 머티리얼이다.
    Radius
};

} // namespace rocks::plant
