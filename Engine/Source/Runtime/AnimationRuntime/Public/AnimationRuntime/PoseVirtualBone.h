#pragma once

#include <Base/Types.h>

namespace rocks {

// PoseSkeleton에 들어간 가상 본 하나다(Docs/Design/AnimationRuntime 3.3절 3). 세 번호 모두
// PoseSkeleton 본 번호다. source는 부모이기도 하다.
struct PoseVirtualBone {
    uint16 bone = 0;
    uint16 source = 0;
    uint16 target = 0;
};

} // namespace rocks
