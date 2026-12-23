#pragma once

#include <Base/Types.h>

namespace rocks {

// 스트리밍을 막고 기다릴 셀의 범위다(World::BlockTillStreamed —
// Docs/Design/WorldStreaming 4.7.3절). 큰 값이 작은 값의 셀을 모두 담는다.
enum class StreamingBlockScope : uint8 {
    // StreamingGrid::blockOnSlowStreaming 격자의 셀만 기다린다.
    SlowCells,
    // 지금 바라는 셀을 모두 기다린다.
    AllCells
};

} // namespace rocks
