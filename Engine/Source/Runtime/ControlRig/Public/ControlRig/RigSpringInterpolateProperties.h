#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// Spring Interpolate와 Spring Rotation 노드의 속성이다(Docs/Design/ControlRig 14.3절).
ROCKS_STRUCT()
struct RigSpringInterpolateProperties {
    ROCKS_GENERATED_BODY()

    // 켜면 Current 핀이 생기고 스프링이 거기서 출발한다. 노드는 속도만 기억한다.
    ROCKS_PROPERTY(Edit, Category = "Spring", DisplayName = "Use Current")
    bool usesCurrent = false;
};

} // namespace rocks
