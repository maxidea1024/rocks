#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::plant {

// 내보낸 나무가 부딪치는 곳이다(Docs/Design/Foliage 19.6절 — UE EPVCollisionGeneration).
ROCKS_ENUM()
enum class PlantCollisionMode : uint8 {
    None,
    // 줄기만이다.
    TrunkOnly,
    // 모든 가지다.
    AllGenerations
};

} // namespace rocks::plant
