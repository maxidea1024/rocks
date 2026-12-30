#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 감각이 자극을 언제 알리는지다(UE EAISenseNotifyType — Docs/Design/AiRuntime 9.8절).
ROCKS_ENUM()
enum class AiSenseNotifyType : uint8 {
    // 감지할 때마다 알린다.
    OnEveryPerception = 0,
    // 감지됨과 감지 안 됨이 바뀔 때만 알린다(sight).
    OnPerceptionChange = 1,
};

} // namespace rocks
