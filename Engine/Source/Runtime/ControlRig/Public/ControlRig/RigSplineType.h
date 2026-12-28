#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 조절점으로 곡선을 만드는 법이다(UE ESplineType, Docs/Design/ControlRig 15.3절). 저장하는 값이라
// 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigSplineType : uint8 {
    // 모든 조절점을 지난다.
    Hermite = 0,
    // 고른 3차다. 열린 것은 처음과 끝의 점에만 닿고 더 매끈하다.
    BSpline = 1
};

} // namespace rocks
