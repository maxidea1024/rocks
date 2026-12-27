#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 구간의 끝에서 메시가 있어야 할 World 자리와, 있게 될 방향이다(Docs/Design/MotionWarping 2.3절의
// G와 E). 막히거나 속도 제한에 걸리면 자리에 닿지 못할 수 있다.
struct MotionWarpGoal {
    Vec3d location;
    Quatd rotation = Quatd::Identity();
};

} // namespace rocks
