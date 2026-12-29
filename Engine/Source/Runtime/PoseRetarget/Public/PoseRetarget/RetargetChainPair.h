#pragma once

#include <Base/Types.h>

namespace rocks {

// 짝지은 두 사슬이다. 값은 각 뼈대의 RetargetSkeleton::Chains의 번호다.
struct RetargetChainPair {
    uint32 source = 0;
    uint32 target = 0;
};

} // namespace rocks
