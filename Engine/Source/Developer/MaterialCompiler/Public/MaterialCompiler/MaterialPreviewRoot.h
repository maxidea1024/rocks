#pragma once

#include <Base/Types.h>

namespace rocks::material {

// 미리보는 노드의 값을 출력 노드의 어디에 잇는가다(Docs/Design/MaterialEditor 12.5b절 MED49 — UE
// ConnectToPreviewMaterial).
enum class MaterialPreviewRoot : uint8 {
    // 색으로 바꿔 Emissive Color에 잇는다. 모든 값이 된다.
    Color,
    // 속성 집합을 Attributes에 그대로 잇는다. traits의 useMaterialAttributes가 켜져 있어야 한다.
    Attributes,
    // 표면을 Surface에 그대로 잇는다.
    Surface
};

} // namespace rocks::material
