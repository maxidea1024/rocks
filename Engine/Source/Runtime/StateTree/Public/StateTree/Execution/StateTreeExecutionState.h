#pragma once

#include <Base/Types.h>
#include <StateTree/Execution/StateTreeExecutionFrame.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Execution/StateTreePendingTransitionRequest.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 실행기 갱신 단계다(UE EStateTreeUpdatePhase 중 SR1b 값 — Unset이 아니면 갱신 중이라 Stop을
// 미룬다).
enum class StateTreeUpdatePhase : uint8 {
    Unset,
    StartTree,
    StopTree,
    TickStateTree
};

// 실행 상태다(UE FStateTreeExecutionState 중 SR1b 칸 — Docs/Design/StateTree 4.3절).
// StateTreeInstanceData가 가지고 실행 문맥이 바꾼다.
struct StateTreeExecutionState {
    // tree 실행 상태다(시작 전·Stop 뒤 Unset).
    StateTreeRunStatus treeRunStatus = StateTreeRunStatus::Unset;
    // 마지막 task 결과다(UE 기본 Failed).
    StateTreeRunStatus lastTickStatus = StateTreeRunStatus::Failed;
    // 미룬 Stop의 결과다(Unset은 없음).
    StateTreeRunStatus requestedStop = StateTreeRunStatus::Unset;
    StateTreeUpdatePhase phase = StateTreeUpdatePhase::Unset;
    // 완료된 상태가 남았다(UE bHasPendingCompletedState).
    bool hasPendingCompletedState = false;
    // frame이 있다(Start가 만들고 완료 전환·Stop이 없앤다).
    bool hasFrame = false;
    // 들어가기 횟수다(로그용 — 넘치면 0부터).
    uint16 stateChangeCount = 0;
    // 상태 id 순번이다(0을 건너뛴다).
    uint32 uniqueIdGenerator = 0;
    StateTreeExecutionFrame frame;
    // 판정 밖에서 넣은 전환 요청이다(넣은 순서 — 5.4절 3·4, SRD38).
    StateTreePendingTransitionRequest pendingRequests[StateTreeMaxPendingTransitionRequests]{};
    uint32 pendingRequestCount = 0;
};

} // namespace rocks
