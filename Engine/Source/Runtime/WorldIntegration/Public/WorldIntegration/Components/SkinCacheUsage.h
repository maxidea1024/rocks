#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// LOD 하나의 GPU skin cache 사용이다(UE ESkinCacheUsage — 값 그대로, Docs/Design/EngineRuntime
// 38.3절). 렌더(RS12)가 읽는다.
ROCKS_ENUM()
enum class SkinCacheUsage : uint8 {
    // 전역·하위 설정을 따른다.
    Auto = 0,
    // skin cache를 쓴다.
    Enabled = 1,
    // skin cache를 쓰지 않는다(메시가 ray tracing을 켜면 그 갱신에는 쓴다 — UE 주석).
    Disabled = 255,
};

} // namespace rocks
