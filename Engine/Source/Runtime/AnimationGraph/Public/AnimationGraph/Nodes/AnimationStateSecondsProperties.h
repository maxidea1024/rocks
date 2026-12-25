#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 지금 상태에 머문 시간을 읽는 노드의 속성이다(Docs/Design/AnimationGraph 16.7절).
ROCKS_STRUCT()
struct AnimationStateSecondsProperties {
    ROCKS_GENERATED_BODY()

    // 상태 기계의 이름이다. 조건에서는 비워도 되고, 그때는 그 조건을 가진 상태 기계다.
    ROCKS_PROPERTY(Edit, Category = "State", DisplayName = "State Machine") Name machine;
};

} // namespace rocks
