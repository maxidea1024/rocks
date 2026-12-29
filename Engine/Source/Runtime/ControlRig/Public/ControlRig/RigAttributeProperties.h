#pragma once

#include <ControlRig/RigAttributeType.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 속성을 읽고 쓰는 노드의 속성이다. 핀의 타입을 정한다.
ROCKS_STRUCT()
struct RigAttributeProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Attribute") RigAttributeType type = RigAttributeType::Float;
};

} // namespace rocks
