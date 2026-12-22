#pragma once

#include <Base/Types.h>

namespace rocks {

// 일정 tick 요청 하나의 번호다(UE FScheduledTickHandle — Docs/Design/StateTree 9.13절). 노드가
// instance data에 두고 요청을 바꾸거나 지울 때 쓴다. 그 instance data 안에서만 뜻이 있고, 요청이
// 지워지거나 새로 Start하면 다시 쓰이지 않는다.
struct StateTreeScheduledTickHandle {
    uint32 value = 0;

    constexpr bool IsValid() const noexcept {
        return value != 0;
    }

    constexpr bool operator==(const StateTreeScheduledTickHandle&) const noexcept = default;
};

} // namespace rocks
