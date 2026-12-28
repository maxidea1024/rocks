#pragma once

#include <ControlRig/RigControlAxis.h>
#include <ControlRig/RigControlRole.h>
#include <ControlRig/RigControlType.h>
#include <ControlRig/RigRotationOrder.h>
#include <Meta/Annotations.h>

namespace rocks {

// Add Control 노드의 속성이다(Docs/Design/ControlRig 9.9절). 값과 제한의 핀은 type이 정한다.
ROCKS_STRUCT()
struct RigAddControlProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Control") RigControlType type = RigControlType::Transform;
    ROCKS_PROPERTY(Edit, Category = "Control") RigControlRole role = RigControlRole::Animated;
    // Int, Float, Vec2 컨트롤이 움직이는 축이다.
    ROCKS_PROPERTY(Edit, Category = "Control") RigControlAxis primaryAxis = RigControlAxis::X;
    ROCKS_PROPERTY(Edit, Category = "Control")
    RigRotationOrder rotationOrder = RigRotationOrder::XYZ;
    // 값의 성분 모두에 최소를 건다. Bool에는 제한이 없다.
    ROCKS_PROPERTY(Edit, Category = "Limits") bool hasMinimum = false;
    ROCKS_PROPERTY(Edit, Category = "Limits") bool hasMaximum = false;
};

} // namespace rocks
