#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 리본 나눔(tessellation) 방식이다(UE ENiagaraRibbonTessellationMode —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeRibbonTessellationMode : uint8 {
    // 기본 나눔 값을 쓴다.
    Automatic = 0,
    // 사용자 나눔 값(tessellationFactor 등)을 쓴다.
    Custom = 1,
    // 나누지 않는다.
    Disabled = 2,
};

} // namespace rocks
