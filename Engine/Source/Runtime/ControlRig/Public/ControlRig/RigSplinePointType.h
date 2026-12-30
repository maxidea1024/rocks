#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Make Spline의 Points 핀의 타입이다(Docs/Design/ControlRig 15.2절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigSplinePointType : uint8 {
    // 조절점의 회전과 크기도 표본으로 옮긴다.
    Transform = 0,
    // 자리만 있다. 회전은 항등이고 크기는 1이다.
    Vec3 = 1
};

} // namespace rocks
