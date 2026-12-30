#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// Set Parent Weights 노드의 속성이다.
ROCKS_STRUCT()
struct RigParentWeightProperties {
    ROCKS_GENERATED_BODY()

    // 참이면 가중이 이동, 회전, 크기마다 따로다. 가중의 핀이 Vec3가 된다.
    ROCKS_PROPERTY(Edit, Category = "Parent", DisplayName = "Per Component")
    bool isPerComponent = false;
};

} // namespace rocks
