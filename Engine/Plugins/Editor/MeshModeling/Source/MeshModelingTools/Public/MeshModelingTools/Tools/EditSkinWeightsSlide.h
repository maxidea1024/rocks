#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 패널의 숫자를 끄는 동안 고치는 법이다(Docs/Design/MeshModeling 7.4절, 7.6절).
enum class EditSkinWeightsSlide : uint8 {
    // 지금 본에 끈 값을 더한다.
    Add,
    // 지금 본에 끈 값을 곱한다.
    Multiply,
    // 본 하나의 평균을 끈 값으로 옮긴다. 정점 사이의 차이는 남는다.
    Scale
};

} // namespace rocks::editor
