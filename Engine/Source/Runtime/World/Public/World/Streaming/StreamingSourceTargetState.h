#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 스트리밍 소스가 고른 셀을 어디까지 올리는지다(UE EStreamingSourceTargetState — Docs/Design/
// WorldStreaming 2.6.1절).
ROCKS_ENUM(ScriptType)
enum class StreamingSourceTargetState : uint8 {
    // 읽어 준비만 한다(World에 편입하지 않는다).
    Loaded = 0,
    // World에 편입한다.
    Activated = 1
};

} // namespace rocks
