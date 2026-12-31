#pragma once

#include <ControlRig/RigRotationMix.h>
#include <ControlRig/RigRotationOrder.h>
#include <Meta/Annotations.h>

namespace rocks {

// Parent Constraint 노드의 속성이다(Docs/Design/ControlRig 13.4절).
ROCKS_STRUCT()
struct RigParentConstraintProperties {
    ROCKS_GENERATED_BODY()

    // Initial에서 잰 간격을 지킨다. 끄면 부모와 겹친다.
    ROCKS_PROPERTY(Edit, Category = "Constraint", DisplayName = "Keep Offset")
    bool keepsOffset = true;
    ROCKS_PROPERTY(Edit, Category = "Constraint")
    RigRotationMix rotationMix = RigRotationMix::Average;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Translation X")
    bool followsTranslationX = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Translation Y")
    bool followsTranslationY = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Translation Z")
    bool followsTranslationZ = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Rotation X")
    bool followsRotationX = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Rotation Y")
    bool followsRotationY = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Rotation Z")
    bool followsRotationZ = true;
    // 회전의 축 가운데 일부만 따를 때 각도를 나누는 차례다.
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Rotation Order")
    RigRotationOrder rotationOrder = RigRotationOrder::XZY;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Scale X")
    bool followsScaleX = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Scale Y")
    bool followsScaleY = true;
    ROCKS_PROPERTY(Edit, Category = "Axes", DisplayName = "Scale Z")
    bool followsScaleZ = true;
};

} // namespace rocks
