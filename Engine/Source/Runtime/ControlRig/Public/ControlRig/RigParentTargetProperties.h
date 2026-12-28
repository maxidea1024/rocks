#pragma once

#include <ControlRig/RigParentTarget.h>
#include <Meta/Annotations.h>

namespace rocks {

// Switch Parent 노드의 속성이다. Parent 핀은 target이 Parent일 때만 있다.
ROCKS_STRUCT()
struct RigParentTargetProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Parent") RigParentTarget target = RigParentTarget::Parent;
};

} // namespace rocks
