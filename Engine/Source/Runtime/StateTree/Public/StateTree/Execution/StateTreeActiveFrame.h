#pragma once

#include <Base/Types.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 활성 경로 안의 frame 하나다(Docs/Design/StateTree 10.9절). 첫 frame은 맨 위 상태에서, 그 뒤
// frame은 앞 frame의 연결 상태가 부른 Subtree에서 시작한다.
struct StateTreeActiveFrame {
    // frame 뿌리 상태다.
    StateTreeStateHandle rootState;
    // 경로에서 이 frame의 첫 상태 번호다.
    uint16 statesBegin = 0;
    // 이 frame이 든 실행 tree의 id다(10.10절). 연결 상태가 부른 Subtree는 앞 frame과 같다.
    uint32 tree = 0;
};

} // namespace rocks
