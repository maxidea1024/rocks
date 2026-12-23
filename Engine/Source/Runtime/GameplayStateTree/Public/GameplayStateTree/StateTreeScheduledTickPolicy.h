#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 할 일이 없는 tree를 재우는지다(UE EStateTreeComponentSchemaScheduledTickPolicy).
ROCKS_ENUM()
enum class StateTreeScheduledTickPolicy : uint8 {
    // CVar `state_tree.component.default_scheduled_tick_allowed`의 값이다.
    Default,
    // 재운다.
    Allowed,
    // 매 frame Tick한다.
    Denied
};

} // namespace rocks
