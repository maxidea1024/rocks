#pragma once

#include <Base/Types.h>

namespace rocks {

// rig를 실행하는 때다(Docs/Design/ControlRig 4.2절). 번호는 저장하는 값이라 바꾸지 않는다.
enum class RigEvent : uint8 {
    // 메시에 맞춰 요소를 더하거나 뺀다. 계층의 구조를 바꿀 수 있는 유일한 이벤트다.
    Construction = 0,
    // 매 프레임 컨트롤에서 자세를 만든다.
    Forward = 1,
    // 자세에서 컨트롤의 값을 되구한다.
    Backward = 2,
    // 편집기에서 컨트롤을 끄는 동안 Forward보다 먼저 돈다.
    Interaction = 3,
    // 게임이나 다른 이벤트가 이름으로 부른다.
    Named = 4
};

inline constexpr uint32 RigEventCount = 5;

} // namespace rocks
