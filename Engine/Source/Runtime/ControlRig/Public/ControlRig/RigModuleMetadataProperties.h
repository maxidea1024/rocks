#pragma once

#include <ControlRig/RigMetadataType.h>
#include <ControlRig/RigModuleLevel.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모듈의 메타데이터를 읽고 쓰는 노드의 속성이다. type이 핀의 타입을 정한다.
ROCKS_STRUCT()
struct RigModuleMetadataProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Metadata") RigMetadataType type = RigMetadataType::Float;

    ROCKS_PROPERTY(Edit, Category = "Metadata") RigModuleLevel module = RigModuleLevel::This;
};

} // namespace rocks
