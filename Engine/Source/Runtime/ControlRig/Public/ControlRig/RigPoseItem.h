#pragma once

#include <ControlRig/RigElementRef.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Transform.h>

namespace rocks {

// 요소 하나의 자세를 담은 것이다. 이것의 배열이 rig의 pose다(Docs/Design/ControlRig 9.10절). 같은
// 요소가 여럿이면 뒤의 것이 이긴다.
struct RigPoseItem {
    RigElementRef element;
    // 담을 때의 부모 기준이다. 컨트롤이면 오프셋을 섞지 않은 값이다.
    Transform3d local;
    Transform3d global;
    // 컨트롤이 기억한 각도다. 쓸 때 회전을 내는 각도 가운데 이것에 가장 가까운 것을 고른다. 370°가
    // 10°로 돌아오지 않게 한다. 각도가 없는 요소면 쓰지 않는다.
    Rotator<double> angles;
    // 커브의 값이다. hasCurveValue가 거짓이면 0이다.
    double curveValue = 0.0;
    bool hasCurveValue = false;
};

} // namespace rocks
