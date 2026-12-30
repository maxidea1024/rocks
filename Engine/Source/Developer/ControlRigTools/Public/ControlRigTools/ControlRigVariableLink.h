#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 다른 rig의 함수가 쓰는 변수를 이 rig의 변수에 잇는다(Docs/Design/ControlRig 16.4절).
ROCKS_STRUCT()
struct ControlRigVariableLink {
    ROCKS_GENERATED_BODY()

    // 함수가 든 rig의 변수다.
    ROCKS_PROPERTY(Edit, Category = "Variable") Name inner;
    // 부르는 쪽의 변수다. 타입이 같아야 한다.
    ROCKS_PROPERTY(Edit, Category = "Variable") Name outer;
};

} // namespace rocks
