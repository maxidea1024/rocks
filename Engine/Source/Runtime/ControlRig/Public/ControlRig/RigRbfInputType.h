#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// RBF Interpolate 노드가 견주는 값의 타입이다(Docs/Design/ControlRig 14.4절). 저장하는 값이라
// 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigRbfInputType : uint8 {
    Quaternion = 0,
    Vector = 1
};

} // namespace rocks
