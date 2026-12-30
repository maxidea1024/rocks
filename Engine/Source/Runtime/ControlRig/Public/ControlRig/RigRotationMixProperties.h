#pragma once

#include <ControlRig/RigRotationMix.h>
#include <Meta/Annotations.h>

namespace rocks {

// Constrained Transform 노드의 속성이다(Docs/Design/ControlRig 13.4절).
ROCKS_STRUCT()
struct RigRotationMixProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Constraint")
    RigRotationMix rotationMix = RigRotationMix::Average;
};

} // namespace rocks
