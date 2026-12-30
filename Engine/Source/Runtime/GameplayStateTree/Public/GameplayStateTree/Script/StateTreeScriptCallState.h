#pragma once

#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class StateTreeExecutionContext;
class StateTreeRuntimeNode;
class StateTreeScriptHost;

// 스크립트 노드 객체의 호출 상태다(UE UStateTreeNodeBlueprintBase의 WeakExecutionContext와
// UStateTreeTaskBlueprintBase의 RunStatus — Docs/Design/StateTree 13.6절). 실행 노드가 채우고
// 비운다.
struct StateTreeScriptCallState {
    // 노드가 도는 동안의 실행 문맥이다. 나간 뒤에는 무효다.
    StateTreeWeakExecutionContext context;
    // condition과 consideration을 평가하는 동안의 문맥이다. 고르는 중인 상태는 아직 활성이 아니라
    // 약한 문맥으로 이어 갈 수 없다. 평가가 끝나면 null이다.
    StateTreeExecutionContext* evaluation = nullptr;
    // 이 객체를 쓰는 실행 노드다(로그의 이름). 객체를 버리면 null이다.
    const StateTreeRuntimeNode* node = nullptr;
    // 같은 실행 노드에 스크립트의 함수가 묻는 자리다. context나 evaluation이 유효할 때만 쓴다.
    const StateTreeScriptHost* host = nullptr;
    // task의 결과다. 들어갈 때 Running이고 FinishTask가 바꾼다.
    StateTreeRunStatus runStatus = StateTreeRunStatus::Unset;
    // EnterState나 Tick의 재정의를 부르는 중인지다(UE bIsProcessingEnterStateOrTick).
    bool collectsStatus = false;
};

} // namespace rocks
