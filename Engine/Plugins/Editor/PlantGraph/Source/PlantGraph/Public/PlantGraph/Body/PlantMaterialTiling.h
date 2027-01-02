#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 머티리얼의 그림을 가지를 따라 놓는 법이다(UE EYTextureMode).
ROCKS_ENUM()
enum class PlantMaterialTiling : uint8 {
    // 굵기에 맞춰 되풀이한다.
    Tile,
    // 가지 하나에 그림 하나다.
    Fit
};

} // namespace rocks::plant
