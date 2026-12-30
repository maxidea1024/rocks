#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>

namespace rocks::editor {

// 미리 보기의 그래프들에서 Layer 노드 하나의 자리다(Docs/Design/AnimationGraph 27.4절). 이름을
// 바꿔도, 다른 그래프를 골라도 같다.
struct AnimationGraphLayerPlace {
    // 노드가 든 그래프의 묶음이다(AnimationGraphPreviewValues). 0은 창의 그래프다.
    uint32 outer = 0;
    Guid node{};

    bool operator==(const AnimationGraphLayerPlace&) const noexcept = default;
};

} // namespace rocks::editor
