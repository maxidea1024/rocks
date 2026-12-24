#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 리본 단면 모양이다(UE ENiagaraRibbonShapeMode —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeRibbonShapeMode : uint8 {
    // 카메라를 보는 평면 하나다(기본).
    Plane = 0,
    // 축 둘레 180도에 고르게 돌린 평면 여럿이다.
    MultiPlane = 1,
    // 관이다(정점 수에 따라 삼각형에서 원기둥까지).
    Tube = 2,
    // 사용자 단면(customVertices)이다.
    Custom = 3,
};

} // namespace rocks
