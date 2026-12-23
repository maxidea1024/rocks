#pragma once

#include <Base/Types.h>

namespace rocks::ignis {

// 작업 단위 안의 줄 구간 [begin, end)다. 0이 단위 사각형의 첫 줄이다.
struct BakeRowRange {
    uint32 begin = 0;
    uint32 end = 0;
};

} // namespace rocks::ignis
