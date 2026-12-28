#pragma once

#include <ControlRig/RigRotationOrder.h>
#include <ControlRig/RigTargetKind.h>
#include <Meta/Annotations.h>

namespace rocks {

// Aim Constraint 노드의 속성이다(Docs/Design/ControlRig 13.5절).
ROCKS_STRUCT()
struct RigAimConstraintProperties {
    ROCKS_GENERATED_BODY()

    // Initial에서 잰 간격을 지킨다. 끄면 부모와 겹친다.
    ROCKS_PROPERTY(Edit, Category = "Constraint", DisplayName = "Keep Offset")
    bool keepsOffset = true;
    // Up 핀의 뜻이다.
    ROCKS_PROPERTY(Edit, Category = "Up", DisplayName = "Up Kind")
    RigTargetKind upKind = RigTargetKind::Direction;
    // 켜면 Up Space 핀이 생기고, 값은 그 요소를 기준으로 한 것이다.
    ROCKS_PROPERTY(Edit, Category = "Up", DisplayName = "Up In Space")
    bool isUpInSpace = false;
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
