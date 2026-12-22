#pragma once

#include <StateTree/Execution/StateTreeActiveStates.h>
#include <StateTree/Execution/StateTreeSharedEvent.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// 상태 선택 결과다(UE FSelectStateResult 중 SR1b 칸 — Docs/Design/StateTree 4.8절). 활성 상태를
// 바꾸지 않는 임시 결과이고 나가기·들어가기가 적용한다.
struct StateTreeSelectionResult {
    // 선택 경로의 frame 뿌리다.
    StateTreeStateHandle rootState;
    // 뿌리가 활성 frame 뿌리와 다르다(SRD22 — 적용이 frame 뿌리를 바꾼다).
    bool newRoot = false;
    // 뿌리부터 고른 상태(handle·id)다.
    StateTreeActiveStates states;
    // 선택이 상태에 준 event다(states와 같은 번호). 필요 event가 없는 상태와 소스 공통 조상으로
    // 그대로 남는 상태는 비어 있다. TryFollowTransitions로 이어진 선택은 앞 선택의 event를 이어
    // 가진다. 대상 앞에서 유지되는 상태의 것은 소비만 되고 활성 칸으로 가지 않는다(9.7절).
    StateTreeSharedEvent events[StateTreeMaxActiveStates];
    // 걷기가 처음 닿은 선택 대상이다(id 0은 아직 없음 — UE SelectionResult.TargetState).
    StateTreeActiveState target;
};

} // namespace rocks
