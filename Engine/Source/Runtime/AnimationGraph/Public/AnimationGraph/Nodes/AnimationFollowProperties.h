#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 부드럽게 따라가는 값 노드의 속성이다(Docs/Design/AnimationGraph 14.10절).
ROCKS_STRUCT()
struct AnimationFollowProperties {
    ROCKS_GENERATED_BODY()

    // 거짓이면 남은 거리에 비례해 다가간다. 참이면 1초에 Speed만큼 간다.
    ROCKS_PROPERTY(Edit, Category = "Follow", DisplayName = "Constant Speed")
    bool constantSpeed = false;
};

} // namespace rocks
