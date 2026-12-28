#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Math Constant 노드가 내는 수다(Docs/Design/ControlRig 10.2절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigMathConstant : uint8 {
    Pi = 0,
    HalfPi = 1,
    TwoPi = 2,
    // 자연 로그의 밑이다.
    E = 3
};

} // namespace rocks
