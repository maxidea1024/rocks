#pragma once

#include <ControlRig/RigTargetKind.h>
#include <Meta/Annotations.h>

namespace rocks {

// Chain Reach 노드의 속성이다(Docs/Design/ControlRig 14.2절).
ROCKS_STRUCT()
struct RigChainReachProperties {
    ROCKS_GENERATED_BODY()

    // Target 핀의 뜻이다.
    ROCKS_PROPERTY(Edit, Category = "Target", DisplayName = "Target Kind")
    RigTargetKind targetKind = RigTargetKind::Position;
    // 켜면 Target Space 핀이 생기고, 값은 그 요소를 기준으로 한 것이다.
    ROCKS_PROPERTY(Edit, Category = "Target", DisplayName = "Target In Space")
    bool isTargetInSpace = false;
};

} // namespace rocks
