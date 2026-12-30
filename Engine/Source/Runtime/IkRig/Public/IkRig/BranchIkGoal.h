#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 갈라지는 사슬에서 관절 하나가 갈 자리다.
struct BranchIkGoal {
    uint32 joint = 0;
    Vec3d position;
};

} // namespace rocks
