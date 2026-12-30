#pragma once

#include <ControlRig/RigRotationMix.h>
#include <ControlRig/RigRotationOrder.h>
#include <Meta/Annotations.h>

namespace rocks {

// Rotation Constraint 노드의 속성이다(Docs/Design/ControlRig 13.4절).
ROCKS_STRUCT()
struct RigRotationConstraintProperties {
    ROCKS_GENERATED_BODY()

    // Initial에서 잰 간격을 지킨다. 끄면 부모와 겹친다.
    ROCKS_PROPERTY(Edit, Category = "Constraint", DisplayName = "Keep Offset")
    bool keepsOffset = true;
    ROCKS_PROPERTY(Edit, Category = "Constraint")
    RigRotationMix rotationMix = RigRotationMix::Average;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "X")
    bool followsX = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Y")
    bool followsY = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Z")
    bool followsZ = true;
    // 회전의 축 가운데 일부만 따를 때 각도를 나누는 차례다.
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Rotation Order")
    RigRotationOrder rotationOrder = RigRotationOrder::XZY;
};

} // namespace rocks
