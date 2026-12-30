#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 요소를 모두 고르는 노드의 속성이다(Docs/Design/ControlRig 18.3절).
ROCKS_STRUCT()
struct RigItemScopeProperties {
    ROCKS_GENERATED_BODY()

    // 끄면 조립 rig의 모듈 안에서 자기 모듈의 요소와 바탕의 요소만 고른다. 보통 rig에서는 같다.
    ROCKS_PROPERTY(Edit, Category = "Items", DisplayName = "Whole Rig") bool isWholeRig = false;
};

} // namespace rocks
