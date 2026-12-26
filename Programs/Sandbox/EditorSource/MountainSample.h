#pragma once

#include "MountainLayer.h"

#include <Base/Types.h>

namespace sandbox::mountain {

// 화면 격자 한 칸이 본 지형이다. 픽셀이 아니라 충돌과 병합 결과에서 얻는다.
struct MountainSample {
    // MountainLayer 번호마다 weight다(0–255).
    rocks::uint8 weights[MountainLayerCount] = {};
    // 카메라 광선이 지형에 닿았는지다. 아니면 하늘이다.
    bool ground = false;
};

} // namespace sandbox::mountain
