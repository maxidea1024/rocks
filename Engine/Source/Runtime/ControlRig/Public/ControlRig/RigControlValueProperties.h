#pragma once

#include <ControlRig/RigControlValueType.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컨트롤의 값이나 제한을 다루는 노드의 속성이다. 핀의 타입을 정한다.
ROCKS_STRUCT()
struct RigControlValueProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Control")
    RigControlValueType type = RigControlValueType::Float;
};

} // namespace rocks
