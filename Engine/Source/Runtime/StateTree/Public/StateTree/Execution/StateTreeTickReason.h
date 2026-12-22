#pragma once

#include <Base/Types.h>

namespace rocks {

// tree가 다음에 돌아야 하는 까닭이다(UE ETickReason — Docs/Design/StateTree 9.13절). 진단과
// StateTreeTickScheduler가 쓴다.
enum class StateTreeTickReason : uint8 {
    None,
    // 노드의 일정 요청이다.
    ScheduledTickRequest,
    // 스키마가 일정 tick을 허락하지 않는다.
    Forced,
    // 활성 상태가 tick 간격을 정했다.
    StateCustomTickRate,
    // 활성 상태나 전역의 task가 Tick을 바란다.
    TaskTicking,
    // 활성 상태에 지금 볼 전환이 있다.
    TransitionTicking,
    // 판정 밖에서 들어온 전환 요청이 있다.
    TransitionRequest,
    // 대기열에 event가 있다.
    Event,
    // 판정 밖에서 상태가 끝났다.
    CompletedState,
    // 지연 전환이 기다린다.
    DelayedTransition,
    // 활성 전환이 듣는 delegate를 알렸다.
    Delegate,
    // 갱신 밖에서 미룬 Stop이 있다.
    StopRequest
};

} // namespace rocks
