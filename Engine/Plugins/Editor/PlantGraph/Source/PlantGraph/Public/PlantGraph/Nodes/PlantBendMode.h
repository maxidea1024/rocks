#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// Gravity 노드가 가지를 휘는 방향이다(Docs/Design/Foliage 15.4절 — UE EGravityMode).
ROCKS_ENUM()
enum class PlantBendMode : uint8 {
    // 정한 방향이다. 처음에는 아래다.
    Gravity,
    // 자란 때의 밝은 쪽이다. 성장 자료가 있어야 한다.
    Phototropic
};

} // namespace rocks::plant
