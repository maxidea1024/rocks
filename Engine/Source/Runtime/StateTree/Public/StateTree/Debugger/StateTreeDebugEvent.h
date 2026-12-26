#pragma once

#include <Base/Types.h>
#include <Object/ObjectHandle.h>
#include <StateTree/Debugger/StateTreeDebugEventKind.h>
#include <StateTree/Debugger/StateTreeDebugEventType.h>
#include <StateTree/Debugger/StateTreeDebugPhase.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

class StateTreeInstanceData;
class StateTreeTemplate;
class TypeLease;
struct StateTreeEvent;

// 도는 StateTree에서 일어난 일 하나다(UE StateTree trace 사건 — Docs/Design/StateTree 14.2절).
// StateTreeDebugObserver가 받는다. 종류(kind)가 쓰지 않는 칸은 기본값이다.
//
// 수명: 포인터가 가리키는 것은 OnStateTreeEvent 호출 동안만 산다. 남기려면 값으로 복사한다.
//
// 사용 예:
//   if (event.kind == StateTreeDebugEventKind::State &&
//       event.type == StateTreeDebugEventType::Entered) {
//       Log::Info(LogGame, "entered {State}", event.templ->StateName(event.state));
//   }
struct StateTreeDebugEvent {
    StateTreeDebugEventKind kind = StateTreeDebugEventKind::Instance;
    StateTreeDebugEventType type = StateTreeDebugEventType::Unset;
    // Phase의 단계다.
    StateTreeDebugPhase phase = StateTreeDebugPhase::Unset;
    // Task의 결과와 Instance Pop의 결과다.
    StateTreeRunStatus status = StateTreeRunStatus::Unset;
    // Transition의 우선순위다.
    StateTreeTransitionPriority priority = StateTreeTransitionPriority::None;
    // 사건의 상태다. 노드면 노드를 가진 상태(전역 노드는 무효), 전환이면 소스 상태다.
    StateTreeStateHandle state;
    // Transition의 대상이다(완료 handle일 수 있다).
    StateTreeStateHandle target;
    // templ의 노드 번호다.
    StateTreeIndex16 node;
    // templ의 전환 번호다. 에셋의 전환이 아니면(task의 요청, 완료 뒤 뿌리로 돌아가기) 무효다.
    StateTreeIndex16 transition;
    float score = 0.0f;
    // 실행의 번호다. Start마다 process 안에서 새로 준다.
    uint64 instance = 0;
    // 이 실행을 노드로 돌리는 실행의 번호다(없으면 0 — RunParallel).
    uint64 host = 0;
    // StateTreeInstanceData::SetDebugWorldTime의 값이다(초).
    double worldTime = 0.0;
    // 실행의 주인이다(StateTreeObjectAccess::Owner). 객체 접근이 없으면 빈 handle이다.
    ObjectHandle owner;
    // 위 번호들의 template이다. 부른 에셋(LinkedAsset) 안이면 그 에셋의 것이다.
    const StateTreeTemplate* templ = nullptr;
    // 사건을 낸 실행이다. 읽기만 한다. 활성 경로는 data->ExecutionState().activeStates이고
    // 상태마다의 template은 data->TemplateOf(tree)다.
    const StateTreeInstanceData* data = nullptr;
    // 노드의 instance다. 평가 범위 instance를 만들지 않은 condition과 instance 없는 노드는
    // nullptr이다. instanceType은 instanceValue가 있으면 늘 있다.
    const TypeLease* instanceType = nullptr;
    const void* instanceValue = nullptr;
    // EventSent·EventConsumed의 event다.
    const StateTreeEvent* event = nullptr;
};

} // namespace rocks
