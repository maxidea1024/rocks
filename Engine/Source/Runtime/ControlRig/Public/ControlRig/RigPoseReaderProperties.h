#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// Spherical Pose Reader 노드의 속성이다(Docs/Design/ControlRig 14.4절).
ROCKS_STRUCT()
struct RigPoseReaderProperties {
    ROCKS_GENERATED_BODY()

    // 켜면 Space 핀이 생기고, 부모 대신 그 요소를 기준으로 잰다.
    ROCKS_PROPERTY(Edit, Category = "Space", DisplayName = "In Space")
    bool isInSpace = false;
};

} // namespace rocks
