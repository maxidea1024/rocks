#pragma once

#include <ControlRig/RigModuleLevel.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모듈을 고르는 노드의 속성이다.
ROCKS_STRUCT()
struct RigModuleLevelProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Module") RigModuleLevel module = RigModuleLevel::This;
};

} // namespace rocks
