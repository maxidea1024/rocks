#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 노드가 고르는 축이다(Docs/Design/ControlRig 10.5절). 저장하는 값이라 번호를 바꾸지 않는다. 방향을
// 보지 않는 노드에서는 Negative가 같은 축이다.
ROCKS_ENUM()
enum class RigAxis : uint8 {
    X = 0,
    Y = 1,
    Z = 2,
    NegativeX = 3,
    NegativeY = 4,
    NegativeZ = 5
};

} // namespace rocks
