#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 리본 면이 바라보는 방향이다(UE ENiagaraRibbonFacingMode —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeRibbonFacingMode : uint8 {
    // 화면을 본다.
    Screen = 0,
    // Particles.RibbonFacing을 면 방향으로 쓴다.
    Custom = 1,
    // Particles.RibbonFacing을 옆 방향으로 쓰고 면 방향은 거기서 계산한다(리본 비틀기는 받지
    // 않는다).
    CustomSideVector = 2,
};

} // namespace rocks
