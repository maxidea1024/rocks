#pragma once

#include <Core/Math/Transform.h>

namespace rocks {

// rig를 한 번 풀 때 주는 것이다.
struct IkRigSolveInput {
    // 메시 컴포넌트의 world 변환이다. IkGoalSpace::World 목표에만 쓴다.
    Transform3d componentToWorld = Transform3d::Identity();
    // 거짓이면 솔버의 기억을 바꾸지 않는다. 화면에 쓰지 않는 평가에 쓴다.
    bool updatesMemory = true;
};

} // namespace rocks
