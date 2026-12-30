#pragma once

#include <Core/Math/Quaternion.h>

namespace rocks::detail {

// 목표 하나에서 게임이 주지 않은 값이다. MotionWarpingComponent의 목표 목록과 같은 순서로 둔다.
struct MotionWarpTargetState {
    // 마지막으로 읽은 World 방향이다. MotionWarpTarget::rotation은 이 값을 각도로 바꾼 것이다.
    Quatd rotation = Quatd::Identity();
    // MotionWarpOffsetSpace::TowardOwner의 축이다. 목표를 줄 때 정한다.
    Quatd ownerAxes = Quatd::Identity();
    // 없는 본이나 소켓이라고 알렸다.
    bool warnedMissingBone = false;
};

} // namespace rocks::detail
