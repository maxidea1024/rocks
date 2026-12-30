#pragma once

#include <Base/Types.h>
#include <Core/Math/RandomStream.h>
#include <StateTree/Execution/StateTreeActiveStates.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Execution/StateTreePendingTransitionRequest.h>
#include <StateTree/Execution/StateTreeSharedEvent.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 시작 인자가 seed를 주지 않을 때의 실행 난수 seed다(SRD66 — UE는 시각을 쓴다).
inline constexpr uint64 StateTreeDefaultRandomSeed = 0x5354524e44454c59ull;

// 실행기 갱신 단계다(UE EStateTreeUpdatePhase 중 SR1b 값 — Unset이 아니면 갱신 중이라 Stop을
// 미룬다).
enum class StateTreeUpdatePhase : uint8 {
    Unset,
    StartTree,
    StopTree,
    TickStateTree,
    // 갱신 밖에서 약한 실행 문맥이 일하는 중이다(9.13절).
    External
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
    // frame이 있다(Start가 첫 frame을 만들고 완료 전환·Stop이 없앤다).
    bool hasFrame = false;
    // 첫 frame이 활성 목록에 올랐다(들어가기가 첫 상태를 넣을 때 — UE는 Start의 init frame을 임시
    // frame으로 두고 상태 들어가기에서 활성 frame에 넣는다. 그 전 요청은 frame 없음이다 — 5.4절 3).
    bool frameListed = false;
    // 들어가기 횟수다(로그용 — 넘치면 0부터).
    uint16 stateChangeCount = 0;
    // 상태 id 순번이다(0을 건너뛴다).
    uint32 uniqueIdGenerator = 0;
    // 실행 tree id 순번이다(0을 건너뛴다 — 10.10절).
    uint32 treeIdGenerator = 0;
    // 실행 난수다(UE RandomStream — Start가 새로 시작한다, 9.11절).
    RandomStream random{StateTreeDefaultRandomSeed};
    // 첫 frame의 뿌리 상태다(다른 맨 위 뿌리로 가는 전환이 바꾼다).
    StateTreeStateHandle rootState;
    // 모든 frame을 이은 활성 경로다(SRD81).
    StateTreeActiveStates activeStates;
    // 활성 상태가 들어갈 때 받은 event다(activeStates와 같은 번호, 없으면 빈 포인터 — SRD61).
    StateTreeSharedEvent stateEvents[StateTreeMaxActivePathStates];
    // 판정 밖에서 넣은 전환 요청이다(넣은 순서 — 5.4절 3·4, SRD38).
    StateTreePendingTransitionRequest pendingRequests[StateTreeMaxPendingTransitionRequests]{};
    uint32 pendingRequestCount = 0;
};

} // namespace rocks
