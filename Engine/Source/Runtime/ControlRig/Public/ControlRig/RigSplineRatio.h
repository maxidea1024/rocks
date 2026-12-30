#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스플라인의 비율을 무엇으로 재는지다(Docs/Design/ControlRig 15.4절). 저장하는 값이라 번호를 바꾸지
// 않는다.
ROCKS_ENUM()
enum class RigSplineRatio : uint8 {
    // 표본의 번호다. 조절점 하나를 움직여도 먼 자리는 그대로다.
    Parameter = 0,
    // 스플라인을 따라 잰 길이다. 간격이 고르다.
    Length = 1
};

} // namespace rocks
