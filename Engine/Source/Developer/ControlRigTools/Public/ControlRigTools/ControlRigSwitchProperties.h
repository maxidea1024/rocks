#pragma once

#include <Base/Types.h>
#include <ControlRigTools/ControlRigPinCountProperties.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 값에 따라 갈라지는 노드의 속성이다. 열거형을 고르면 열거자마다 출력이 하나이고, 비워 두면 0부터
// count - 1까지의 정수마다 하나다.
ROCKS_STRUCT()
struct ControlRigSwitchProperties {
    ROCKS_GENERATED_BODY()

    // 열거형의 전체 이름이다. 예: "rocks::RigSpace"
    ROCKS_PROPERTY(Edit, Category = "Switch") Name enumType;
    ROCKS_PROPERTY(Edit, Category = "Switch", Min = 1, Max = 64)
    int32 count = ControlRigPinCountProperties::DefaultCount;
};

} // namespace rocks
