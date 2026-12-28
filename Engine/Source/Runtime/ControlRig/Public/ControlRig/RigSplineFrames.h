#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스플라인의 표본이 접선 둘레로 얼마나 굴러 있는지 정하는 법이다(Docs/Design/ControlRig 15.3절).
// 저장하는 값이라 번호를 바꾸지 않는다.
ROCKS_ENUM()
enum class RigSplineFrames : uint8 {
    // 조절점의 Y축에 맞춘다(UE와 같다). 접선이 그 축을 지나면 반 바퀴 돈다.
    UpAxis = 0,
    // 첫 조절점의 틀을 접선이 도는 만큼만 돌리며 옮긴다. 스플라인 안에서는 튀지 않는다.
    Carried = 1
};

} // namespace rocks
