#pragma once

#include <Base/Types.h>

namespace rocks::detail {

// 상태마다의 셀 수다. Unloaded는 세지 않는다.
struct StreamingCellCounts {
    uint32 loading = 0;
    uint32 loaded = 0;
    uint32 activated = 0;
    uint32 failed = 0;
};

} // namespace rocks::detail
