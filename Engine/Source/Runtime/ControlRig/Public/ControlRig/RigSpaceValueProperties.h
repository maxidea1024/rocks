#pragma once

#include <ControlRig/RigSpaceValueType.h>
#include <Meta/Annotations.h>

namespace rocks {

// To World Space와 To Rig Space 노드의 속성이다. 핀의 타입을 정한다.
ROCKS_STRUCT()
struct RigSpaceValueProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Space") RigSpaceValueType type = RigSpaceValueType::Position;
};

} // namespace rocks
