#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모듈의 공개 변수가 다른 변수에서 값을 받게 한다(Docs/Design/ControlRig 18.5절).
ROCKS_STRUCT()
struct ControlRigModuleBinding {
    ROCKS_GENERATED_BODY()

    // 값을 받는 이 모듈의 변수다.
    ROCKS_PROPERTY(Edit, Category = "Binding") Name variable;
    // 값을 주는 모듈이다. 비면 조립 rig 자신의 변수다.
    ROCKS_PROPERTY(Edit, Category = "Binding") Name sourceModule;
    ROCKS_PROPERTY(Edit, Category = "Binding") Name sourceVariable;
};

} // namespace rocks
