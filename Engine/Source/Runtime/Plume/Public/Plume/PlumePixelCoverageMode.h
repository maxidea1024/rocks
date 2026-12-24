#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 1픽셀보다 작은 sprite의 처리 방식이다(UE ENiagaraRendererPixelCoverageMode —
// Docs/Design/Plume 10.3절).
ROCKS_ENUM()
enum class PlumePixelCoverageMode : uint8 {
    // 프로젝트 기본값과 머티리얼 반투명 여부로 정한다.
    Automatic = 0,
    // 보정하지 않는다.
    Disabled = 1,
    // 크기만 보정하고 색은 그대로다.
    Enabled = 2,
    // 크기를 보정하고 RGBA에 coverage를 곱한다.
    EnabledRgba = 3,
    // 크기를 보정하고 RGB에 coverage를 곱한다.
    EnabledRgb = 4,
    // 크기를 보정하고 알파에만 coverage를 곱한다.
    EnabledA = 5,
};

} // namespace rocks
