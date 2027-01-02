#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 고른 정점의 가중치를 끌어 고치는 법이다(Docs/Design/MeshModeling 7.4절).
ROCKS_ENUM()
enum class EditSkinWeightsFloodMode : uint8 {
    // 끈 값을 더한다.
    Add,
    // 끈 값을 곱한다.
    Multiply
};

} // namespace rocks::editor
