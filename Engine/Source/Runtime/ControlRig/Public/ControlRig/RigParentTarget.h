#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Switch Parent 노드가 따르게 할 곳이다(Docs/Design/ControlRig 9.5절). 저장하는 값이라 번호를
// 바꾸지 않는다.
ROCKS_ENUM()
enum class RigParentTarget : uint8 {
    // 핀이 가리키는 요소다.
    Parent = 0,
    // Initial에서 따르던 부모들이다. 가중도 되돌린다.
    Default = 1,
    // rig의 원점이다.
    Origin = 2
};

} // namespace rocks
