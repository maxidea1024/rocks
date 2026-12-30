#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 클립 이벤트가 어느 단계로 났는지다(Docs/Design/EngineRuntime 38.10절 CM7e3, UE
// UAnimNotify::Notify· UAnimNotifyState::NotifyBegin·NotifyTick·NotifyEnd). 한 프레임 안의 차례는
// Triggered → Ended → Began → Ticked다(UE TriggerAnimNotifies).
ROCKS_ENUM(ScriptType)
enum class ClipEventPhase : uint8 {
    // 일반 이벤트(duration 0)가 걸렸다.
    Triggered = 0,
    // 구간 이벤트가 시작했다.
    Began = 1,
    // 활성 구간 이벤트가 이번 프레임에도 걸렸다.
    Ticked = 2,
    // 구간 이벤트가 끝났다(구간을 벗어남·클립 바뀜·단일 노드 끝).
    Ended = 3,
};

} // namespace rocks
