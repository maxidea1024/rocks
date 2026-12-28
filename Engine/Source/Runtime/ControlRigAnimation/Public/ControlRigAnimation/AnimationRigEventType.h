#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Control Rig 노드가 실행할 수 있는 이벤트다(Docs/Design/ControlRig 11.7절). 만들기는 필요할 때
// 저절로 하므로 없다. 번호는 저장하는 값이고 RigEvent와 같다.
ROCKS_ENUM()
enum class AnimationRigEventType : uint8 {
    // 컨트롤에서 자세를 만든다.
    Forward = 1,
    // 자세에서 컨트롤의 값을 되구한다.
    Backward = 2,
    Interaction = 3,
    // 이름을 붙인 이벤트다.
    Named = 4
};

} // namespace rocks
