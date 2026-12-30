#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Mirror 도구가 지형의 어느 쪽을 어느 쪽으로 옮기는지다(Docs/Design/Terrain 8.9.7절 — UE
// ELandscapeMirrorOperation, 값도 같다). 앞이 소스, 뒤가 도착이다. Rotate는 뒤집는 대신 180도 돌려
// 옮긴다: 선을 따라간 방향도 거꾸로 된다.
ROCKS_ENUM()
enum class TerrainMirrorOperation : uint8 {
    MinusXToPlusX ROCKS_ENUMERATOR(DisplayName = "-X to +X") = 0,
    PlusXToMinusX ROCKS_ENUMERATOR(DisplayName = "+X to -X") = 1,
    MinusYToPlusY ROCKS_ENUMERATOR(DisplayName = "-Y to +Y") = 2,
    PlusYToMinusY ROCKS_ENUMERATOR(DisplayName = "+Y to -Y") = 3,
    RotateMinusXToPlusX ROCKS_ENUMERATOR(DisplayName = "Rotate -X to +X") = 4,
    RotatePlusXToMinusX ROCKS_ENUMERATOR(DisplayName = "Rotate +X to -X") = 5,
    RotateMinusYToPlusY ROCKS_ENUMERATOR(DisplayName = "Rotate -Y to +Y") = 6,
    RotatePlusYToMinusY ROCKS_ENUMERATOR(DisplayName = "Rotate +Y to -Y") = 7
};

} // namespace rocks
