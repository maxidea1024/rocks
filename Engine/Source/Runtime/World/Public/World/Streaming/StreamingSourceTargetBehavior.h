#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// StreamingSource::targetGrids의 뜻이다(UE EStreamingSourceTargetBehavior — Docs/Design/
// WorldStreaming 2.6.1절).
ROCKS_ENUM(ScriptType)
enum class StreamingSourceTargetBehavior : uint8 {
    // 목록의 격자만 고른다. 목록이 비면 모든 격자다.
    Include = 0,
    // 목록의 격자를 뺀 나머지를 고른다.
    Exclude = 1
};

} // namespace rocks
