#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 칠할 때 같은 섞기 묶음의 다른 layer를 함께 내리는 때다(Docs/Design/Terrain 8.10.2절 — UE
// ELandscapeWeightBlendPaintMode).
ROCKS_ENUM()
enum class TerrainExclusivePaintMode : uint8 {
    // Ctrl을 누른 동안만 내린다.
    RequiresCtrl ROCKS_ENUMERATOR(
        DisplayName = "Hold Ctrl",
        Help = "Lowers the other layers of the same blend group while Ctrl is held.") = 0,
    // Ctrl을 누르지 않은 동안 내린다.
    RequiresNoCtrl ROCKS_ENUMERATOR(
        DisplayName = "Don't Hold Ctrl",
        Help = "Lowers the other layers of the same blend group unless Ctrl is held.") = 1,
    Always ROCKS_ENUMERATOR(DisplayName = "Exclusive",
                            Help = "Always lowers the other layers of the same blend group.") = 2,
    Never ROCKS_ENUMERATOR(DisplayName = "Non-Exclusive",
                           Help = "Never changes the other layers.") = 3
};

} // namespace rocks
