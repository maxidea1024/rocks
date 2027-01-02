#pragma once

#include <Base/Types.h>

namespace rocks {

// 정점에서 본까지의 거리를 재는 법이다(UE ESkinBindingType).
enum class MeshBindType : uint8 {
    // 곧은 거리다. 빠르지만 가까이 붙은 다른 부분의 본도 따른다.
    DirectDistance,
    // 메시 안을 지나는 거리다. 옆구리에 붙은 팔이 몸통을 끌고 가지 않는다.
    GeodesicVoxel
};

} // namespace rocks
