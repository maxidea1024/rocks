#pragma once

#include <ControlRig/RigNoiseType.h>
#include <Meta/Annotations.h>

namespace rocks {

// Noise 노드의 속성이다. 핀의 타입을 정한다.
ROCKS_STRUCT()
struct RigNoiseProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Noise") RigNoiseType type = RigNoiseType::Float;
};

} // namespace rocks
