#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 모든 셀의 목록을 이은 배열에서 셀 하나의 몫이다(Docs/Design/WorldStreaming 3.12.3절).
ROCKS_STRUCT()
struct StreamingCellRange {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY() uint32 first = 0;
    ROCKS_PROPERTY() uint32 count = 0;
};

} // namespace rocks
