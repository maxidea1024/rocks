#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬을 곡선에 놓는 법이다(UE EControlRigCurveAlignment, Docs/Design/ControlRig 14.1절). 저장하는
// 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigChainAlignment : uint8 {
    // 마디를 늘이거나 줄여 곡선의 처음과 끝에 닿게 한다.
    Stretched = 0,
    // 마디의 길이를 지키고 곡선의 처음부터 놓는다.
    Front = 1
};

} // namespace rocks
