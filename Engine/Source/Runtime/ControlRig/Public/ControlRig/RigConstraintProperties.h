#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// Position Constraint와 Scale Constraint 노드의 속성이다(Docs/Design/ControlRig 13.4절).
ROCKS_STRUCT()
struct RigConstraintProperties {
    ROCKS_GENERATED_BODY()

    // Initial에서 잰 간격을 지킨다. 끄면 부모와 겹친다.
    ROCKS_PROPERTY(Edit, Category = "Constraint", DisplayName = "Keep Offset")
    bool keepsOffset = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "X")
    bool followsX = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Y")
    bool followsY = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Z")
    bool followsZ = true;
};

} // namespace rocks
