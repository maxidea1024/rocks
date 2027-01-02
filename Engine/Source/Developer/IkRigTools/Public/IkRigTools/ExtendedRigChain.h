#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>

namespace rocks {

// 템플릿보다 본이 많아 끝을 더 내린 사슬이다.
struct ExtendedRigChain {
    Name chain;
    // 더한 본의 수다.
    uint32 boneCount = 0;
};

} // namespace rocks
