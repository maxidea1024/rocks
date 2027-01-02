#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 식물이 물체를 만났을 때 하는 일이다(Docs/Design/Foliage 16.9절 — UE EPVCollisionType).
ROCKS_ENUM()
enum class PlantColliderMode : uint8 {
    // 가지가 물체의 면을 따라 비켜 간다.
    Avoid,
    // 물체 밖으로 나가는 자리에서 자른다.
    TrimOutside,
    // 물체 안으로 들어가는 자리에서 자른다.
    TrimInside
};

} // namespace rocks::plant
