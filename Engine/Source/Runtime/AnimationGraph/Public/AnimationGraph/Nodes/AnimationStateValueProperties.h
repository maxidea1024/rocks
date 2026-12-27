#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 상태 하나의 가중이나 남은 시간을 읽는 노드의 속성이다(Docs/Design/AnimationGraph 16.7절).
ROCKS_STRUCT()
struct AnimationStateValueProperties {
    ROCKS_GENERATED_BODY()

    // 상태 기계의 이름이다. 조건에서는 비워도 되고, 그때는 그 조건을 가진 상태 기계다.
    ROCKS_PROPERTY(Edit, Category = "State", DisplayName = "State Machine") Name machine;
    // 비우면 지금 상태다.
    ROCKS_PROPERTY(Edit, Category = "State") Name state;
};

} // namespace rocks
