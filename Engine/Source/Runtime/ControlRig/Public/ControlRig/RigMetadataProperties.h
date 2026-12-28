#pragma once

#include <ControlRig/RigMetadataType.h>
#include <Meta/Annotations.h>

namespace rocks {

// 메타데이터를 읽고 쓰는 노드의 속성이다. 핀의 타입을 정한다.
ROCKS_STRUCT()
struct RigMetadataProperties {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Metadata") RigMetadataType type = RigMetadataType::Float;
};

} // namespace rocks
