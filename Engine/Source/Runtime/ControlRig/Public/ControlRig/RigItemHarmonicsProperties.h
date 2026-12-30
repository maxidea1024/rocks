#pragma once

#include <ControlRig/RigRotationOrder.h>
#include <Meta/Annotations.h>

namespace rocks {

// Item Harmonics 노드의 속성이다(Docs/Design/ControlRig 14.2절).
ROCKS_STRUCT()
struct RigItemHarmonicsProperties {
    ROCKS_GENERATED_BODY()

    // 축마다의 각을 돌리는 차례다.
    ROCKS_PROPERTY(Edit, Category = "Wave", DisplayName = "Rotation Order")
    RigRotationOrder rotationOrder = RigRotationOrder::YZX;
};

} // namespace rocks
