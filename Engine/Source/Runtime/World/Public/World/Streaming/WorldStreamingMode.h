#pragma once

#include <Base/Types.h>

namespace rocks {

// World가 스트리밍 셀을 고르는 방식이다(World::SetStreamingMode —
// Docs/Design/WorldStreaming 4.9절).
enum class WorldStreamingMode : uint8 {
    // 스트리밍 소스 둘레의 셀만 고른다.
    BySources,
    // 층 상태가 허락하는 셀을 모두 고른다. 원격 플레이어가 어디에 있어도 되게 하는 listen 서버의
    // 방식이다.
    AllCells,
    // AllCells와 같되 StreamingGrid::clientOnlyVisible 격자의 셀은 고르지 않는다. 전용 서버의
    // 방식이다.
    AllCellsWithoutClientOnly
};

} // namespace rocks
