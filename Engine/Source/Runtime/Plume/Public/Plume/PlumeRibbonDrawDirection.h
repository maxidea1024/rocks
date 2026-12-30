#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 리본 그리기 방향이다(UE ENiagaraRibbonDrawDirection —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeRibbonDrawDirection : uint8 {
    // 앞(새 입자)에서 뒤로 그린다.
    FrontToBack = 0,
    // 뒤에서 앞으로 그린다.
    BackToFront = 1,
};

} // namespace rocks
