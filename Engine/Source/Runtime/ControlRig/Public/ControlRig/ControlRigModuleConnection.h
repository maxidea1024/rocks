#pragma once

#include <ControlRig/ControlRigTarget.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모듈의 커넥터 하나가 이은 요소들이다(Docs/Design/ControlRig 18.5절).
ROCKS_STRUCT()
struct ControlRigModuleConnection {
    ROCKS_GENERATED_BODY()

    explicit ControlRigModuleConnection(Allocator& allocator) noexcept : targets(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Connection") Name connector;
    ROCKS_PROPERTY(Edit, Category = "Connection") Array<ControlRigTarget> targets;
};

} // namespace rocks
