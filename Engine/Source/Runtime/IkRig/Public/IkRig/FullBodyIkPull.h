#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <IkRig/FullBodyIkGoal.h>

namespace rocks {

// SolveFullBodyIk에서 노드 하나가 가야 할 자리다.
struct FullBodyIkPull {
    uint32 node = 0;
    Vec3d position;
    // 단위여야 한다.
    Quatd rotation;
    // settings.goal은 보지 않는다.
    FullBodyIkGoal settings;
};

} // namespace rocks
