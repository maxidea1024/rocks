#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// SolveBranchedIk이 관절마다 쓰는 작업 메모리다. 값은 부르는 사이에 이어지지 않는다.
struct BranchIkWork {
    // 자식들이 바라는 자리의 합과 그 수다. 목표가 있으면 목표의 자리다.
    Vec3d wanted;
    uint32 wantedCount = 0;
    uint32 childCount = 0;
    bool hasGoal = false;
    // 이 관절에서 끝나는 구간을 이미 굽혔다.
    bool isBent = false;
};

} // namespace rocks
