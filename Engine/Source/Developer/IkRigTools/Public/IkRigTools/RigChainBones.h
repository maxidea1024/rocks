#pragma once

#include <Base/Types.h>

namespace rocks {

// 사슬이 될 본의 범위다. start는 end의 조상이거나 같은 본이다. 번호는 IkHierarchy의 것이다.
struct RigChainBones {
    uint32 start = 0;
    uint32 end = 0;

    friend bool operator==(const RigChainBones&, const RigChainBones&) noexcept = default;
};

} // namespace rocks
