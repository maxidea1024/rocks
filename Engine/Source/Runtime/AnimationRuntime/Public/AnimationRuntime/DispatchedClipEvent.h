#pragma once

#include <AnimationRuntime/QueuedClipEvent.h>

namespace rocks {

// 처리기에 넘길 클립 이벤트 하나다(Docs/Design/AnimationRuntime 8.3절). 구간 이벤트는 instanceId로
// 시작·진행·끝을 짝짓는다(UE FAnimNotifyEventReference::NotifyInstanceID — 1부터, 끝난 뒤 다시
// 시작하면 새 값). 일반 이벤트는 instanceId 0이다. instanceId는 그 ClipEventStateTracker 안에서만
// 유일하다(UE는 프로세스 전역 수 — 8.3절 차이). 여러 인스턴스에 걸친 상태의 키는 (인스턴스,
// instanceId)다.
struct DispatchedClipEvent {
    QueuedClipEvent event;
    uint64 instanceId = 0;
};

} // namespace rocks
