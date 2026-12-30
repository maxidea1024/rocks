#pragma once

#include <Base/Types.h>

namespace rocks {

// Target Layers의 줄이 가리키는 것이다(Docs/Design/Terrain 8.10.5절 — UE
// ELandscapeToolTargetType).
enum class TerrainLayerTarget : uint8 {
    Height,
    Visibility,
    Weight
};

} // namespace rocks
