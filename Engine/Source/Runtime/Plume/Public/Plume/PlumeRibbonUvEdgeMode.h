#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 리본 끝 UV 처리다(UE ENiagaraRibbonUVEdgeMode —
// Docs/Design/Plume/10-Renderers/10.14-Pu7RibbonMeshLight.ko.md 10.14.2절).
ROCKS_ENUM()
enum class PlumeRibbonUvEdgeMode : uint8 {
    // 끝 UV가 정규화 나이로 구간을 따라 부드럽게 옮겨 간다(0–1 밖 값이 나와 clamp 텍스처에 맞음).
    SmoothTransition = 0,
    // 앞쪽 끝은 0, 뒤쪽 끝은 1로 고정한다.
    Locked = 1,
};

} // namespace rocks
