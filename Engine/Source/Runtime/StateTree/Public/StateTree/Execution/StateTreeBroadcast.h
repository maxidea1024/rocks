#pragma once

#include <Base/Types.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// OnDelegate 전환이 볼 알림 하나다(Docs/Design/StateTree 9.12절). dispatcher 번호는 tree 안의
// 번호다.
struct StateTreeBroadcast {
    // 실행 tree의 id다.
    uint32 tree = 0;
    StateTreeIndex16 dispatcher;

    friend constexpr bool operator==(const StateTreeBroadcast&,
                                     const StateTreeBroadcast&) noexcept = default;
};

} // namespace rocks
