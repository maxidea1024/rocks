#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 두 회전이 얼마나 먼지를 재는 법이다(Docs/Design/ControlRig 14.4절). 저장하는 값이라 번호를
// 바꾸지 않는다.
ROCKS_ENUM()
enum class RigRbfRotationDistance : uint8 {
    // 두 회전 사이의 각이다.
    ArcLength = 0,
    // 네 성분의 거리다. 각의 절반쯤이다.
    Euclidean = 1,
    // 비틀림을 빼고, 비트는 축이 가리키는 방향 사이의 각만 본다.
    SwingAngle = 2,
    // 비트는 축의 둘레로 돈 각만 본다.
    TwistAngle = 3
};

} // namespace rocks
