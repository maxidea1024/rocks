#pragma once

#include <ControlRig/ControlRigModuleBinding.h>
#include <ControlRig/ControlRigModuleConnection.h>
#include <ControlRig/ControlRigModuleValue.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class ControlRig;

// 조립 rig에 끼운 모듈 하나다(Docs/Design/ControlRig 18.5절). ControlRig::modules의 원소로만 둔다.
ROCKS_STRUCT()
struct ControlRigModuleEntry {
    ROCKS_GENERATED_BODY()

    explicit ControlRigModuleEntry(Allocator& allocator) noexcept
        : values(allocator), bindings(allocator), connections(allocator) {
    }

    // 조립 rig 안에서 하나뿐이다. 요소와 변수의 전체 이름의 앞에 붙는다. 예: arm_l/hand
    ROCKS_PROPERTY(Edit, Category = "Module") Name name;
    // 부모 모듈의 이름이다. 비면 뿌리다.
    ROCKS_PROPERTY(Edit, Category = "Module") Name parent;
    // 커넥터가 있는 rig다.
    ROCKS_PROPERTY(Edit, Category = "Module") ObjectRef<ControlRig> rig;
    ROCKS_PROPERTY(Edit, Category = "Module", MaxElements = 4096)
    Array<ControlRigModuleValue> values;
    ROCKS_PROPERTY(Edit, Category = "Module", MaxElements = 4096)
    Array<ControlRigModuleBinding> bindings;
    ROCKS_PROPERTY(Edit, Category = "Module", MaxElements = 4096)
    Array<ControlRigModuleConnection> connections;
};

} // namespace rocks
