#pragma once

#include <Core/Hash/ContentHash.h>

namespace rocks::ignis {

// 할당 파일 하나를 쓰거나 다시 쓴 결과다.
struct FinishedAllocation {
    ContentHash hash;
    uint32 coveredTexels = 0;
    uint32 invalidTexels = 0;
    // Baked…Layer bit다.
    uint32 layers = 0;
};

} // namespace rocks::ignis
