#pragma once

#include <ControlRig/RigElementKey.h>
#include <ControlRig/RigElementKind.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 커넥터가 이은 요소 하나를 에셋에 적은 것이다(Docs/Design/ControlRig 18.5절).
ROCKS_STRUCT()
struct ControlRigTarget {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Target") RigElementKind kind = RigElementKind::Socket;
    // 전체 이름이다. 예: spine/chest
    ROCKS_PROPERTY(Edit, Category = "Target") Name name;

    RigElementKey Key() const noexcept {
        return {kind, name};
    }
};

} // namespace rocks
