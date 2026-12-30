#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 막는 물체를 고르는 방법이다(UE ESmartObjectTraceType — Docs/Design/SmartObject 5.2절).
ROCKS_ENUM()
enum class SmartObjectTraceKind : uint8 {
    // trace 채널에 Block으로 답하는 것이다.
    Channel,
    // 고른 object 종류인 것이다.
    ObjectTypes,
    // 충돌 profile의 채널과 응답으로 고른다.
    Profile
};

} // namespace rocks
