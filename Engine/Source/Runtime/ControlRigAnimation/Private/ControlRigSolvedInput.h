#pragma once

#include <Core/Math/Transform.h>

namespace rocks::detail {

// 마지막으로 풀 때 요소 하나에 넣은 것이다(Docs/Design/ControlRig 12.5절). 커브면 curve만 쓴다.
struct ControlRigSolvedInput {
    Transform3d place;
    double curve = 0.0;
    bool isSolved = false;
};

} // namespace rocks::detail
