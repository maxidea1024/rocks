#pragma once

#include <Base/Types.h>

namespace rocks {

// 스트리밍 판정이 셀에 바라는 상태다(UE EWorldPartitionRuntimeCellState —
// Docs/Design/WorldStreaming 4.4.1절). 값의 순서가 뜻이다: 큰 쪽이 더 많이 올린 상태다.
enum class StreamingCellTarget : uint8 {
    // 읽지 않는다.
    Unloaded = 0,
    // 읽어 준비만 한다(World에 편입하지 않는다).
    Loaded = 1,
    // World에 편입한다.
    Activated = 2
};

} // namespace rocks
