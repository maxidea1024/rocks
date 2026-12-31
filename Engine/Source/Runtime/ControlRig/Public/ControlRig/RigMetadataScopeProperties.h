#pragma once

#include <ControlRig/RigMetadataScope.h>
#include <Meta/Annotations.h>

namespace rocks {

// 태그의 노드와, 타입을 고르지 않는 메타데이터 노드의 속성이다(Docs/Design/ControlRig 18.9절).
ROCKS_STRUCT()
struct RigMetadataScopeProperties {
    ROCKS_GENERATED_BODY()

    // Named면 핀 Module이 생긴다.
    ROCKS_PROPERTY(Edit, Category = "Metadata") RigMetadataScope scope = RigMetadataScope::Module;
};

} // namespace rocks
