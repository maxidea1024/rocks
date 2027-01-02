#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 고른 정점이 가진 본 하나다(Docs/Design/MeshModeling 7.6절).
struct EditSkinWeightsBoneAverage {
    uint32 bone = 0;
    // 그 본을 가진 고른 정점들만의 평균이다. 가중치가 0인 것도 센다.
    float weight = 0.0f;
};

} // namespace rocks::editor
