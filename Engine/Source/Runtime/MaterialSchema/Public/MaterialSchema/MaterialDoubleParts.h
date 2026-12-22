#pragma once

#include <Base/Types.h>

namespace rocks::material {

// Double 값(LWC)의 tile + offset 쌍이다(Docs/Design/MaterialSystem 6.9절 — 값 = tile ×
// MaterialDoubleTileSize + offset). 생성 원문 MaterialDouble.rsh의 MaterialDouble과 같은
// 표현이다. SplitMaterialDouble이 만든다.
struct MaterialDoubleParts {
    float tile = 0.0f;
    float offset = 0.0f;
};

} // namespace rocks::material
