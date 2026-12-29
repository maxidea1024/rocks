#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 요소를 찾는 노드가 고르는 종류다(Docs/Design/ControlRig 9.7절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigElementFilter : uint8 {
    All = 0,
    Bone = 1,
    Pivot = 2,
    Control = 3,
    Curve = 4,
    Socket = 5
};

} // namespace rocks
