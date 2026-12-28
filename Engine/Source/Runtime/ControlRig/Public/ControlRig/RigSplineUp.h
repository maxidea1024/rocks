#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sample Spline의 결과를 접선 둘레로 굴리는 기준이다(Docs/Design/ControlRig 15.4절). 저장하는
// 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigSplineUp : uint8 {
    // 표본의 회전을 따른다.
    Spline = 0,
    // Up 핀의 방향에 맞춘다.
    Direction = 1,
    // Up 핀의 자리로 가는 쪽에 맞춘다.
    Position = 2
};

} // namespace rocks
