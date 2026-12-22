#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 월드 층이 여럿인 셀의 원하는 상태를 합치는 법이다(UE EWorldPartitionDataLayersLogicOperator —
// Docs/Design/WorldStreaming 2.1절).
ROCKS_ENUM()
enum class WorldLayerOperator : uint8 {
    // 층 하나라도 켜졌으면 켠다(층 상태의 최댓값).
    Or = 0,
    // 층이 모두 켜졌을 때만 켠다(층 상태의 최솟값).
    And = 1
};

} // namespace rocks
