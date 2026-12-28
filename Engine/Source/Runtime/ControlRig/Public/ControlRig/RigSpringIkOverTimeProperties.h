#pragma once

#include <ControlRig/RigTargetKind.h>
#include <Meta/Annotations.h>

namespace rocks {

// Spring IK Over Time 노드의 속성이다(Docs/Design/ControlRig 14.2절).
ROCKS_STRUCT()
struct RigSpringIkOverTimeProperties {
    ROCKS_GENERATED_BODY()

    // 켜면 마디의 길이를 지킨다. 목표가 멀면 끝이 닿지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Solver", DisplayName = "Keep Lengths")
    bool keepsLengths = true;
    // Pole 핀의 뜻이다.
    ROCKS_PROPERTY(Edit, Category = "Pole", DisplayName = "Pole Kind")
    RigTargetKind poleKind = RigTargetKind::Direction;
    // 켜면 Pole Space 핀이 생기고, Pole의 값은 그 요소를 기준으로 한 것이다.
    ROCKS_PROPERTY(Edit, Category = "Pole", DisplayName = "Pole In Space")
    bool isPoleInSpace = false;
};

} // namespace rocks
