#pragma once

#include <ControlRig/RigRandomType.h>
#include <Meta/Annotations.h>

namespace rocks {

// Random 노드의 속성이다. 핀의 타입을 정한다.
ROCKS_STRUCT()
struct RigRandomProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Random") RigRandomType type = RigRandomType::Float;
};

} // namespace rocks
