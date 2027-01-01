#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <WorldStreamingEditor/HlodCellSource.h>
#include <WorldStreamingEditor/StreamingCellPlan.h>

namespace rocks {

// 나눈 HLOD 셀 하나다(Docs/Design/Hlod 5.1절).
struct HlodCellPlan {
    explicit HlodCellPlan(Allocator& allocator) noexcept : cell(allocator), sources(allocator) {
    }

    // 셀 id다(StreamingCellId).
    Guid id;
    uint8 stage = 0;
    // grid는 입력 grids의 번호, rows는 입력 actors의 번호(entity 순)다. regions는 비어 있다.
    StreamingCellPlan cell;
    // cell.rows와 같은 차례의 소스다(entity 순).
    Array<HlodCellSource> sources;
};

} // namespace rocks
