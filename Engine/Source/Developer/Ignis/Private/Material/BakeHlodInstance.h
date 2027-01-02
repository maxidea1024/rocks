#pragma once

#include "BakeSupplyInstance.h"

#include <Core/Containers/Span.h>

namespace rocks::bake_material {

// HLOD 용도의 공급이 읽는 소스 인스턴스 값이다(Docs/Design/Ignis 14.9.12절 "공급"). 인스턴스 묶음이
// 아닌 메시는 customData를 비운다.
struct BakeHlodInstance {
    BakeSupplyInstance surface;
    // PerInstanceCustomData다. 없는 번호는 노드의 기본값을 쓴다.
    Span<const float> customData;
    // 런타임이 그 인스턴스에 주는 PerInstanceRandom이다.
    float random = 0.0f;
};

} // namespace rocks::bake_material
