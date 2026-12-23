#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <StateTree/StateTreeCompactEventDesc.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

// template 상태 하나다(UE FCompactStateTreeState 중 SR1 칸 — Docs/Design/StateTree 3.8절).
// 컴파일이 채우고 바뀌지 않는다. 범위는 template 배열(Nodes·Transitions·States) 번호다.
struct StateTreeCompactState {
    Name name;
    tags::Tag tag;
    // frame 안 부모다(frame 뿌리는 무효).
    StateTreeStateHandle parent;
    // Linked 상태가 부르는 Subtree다(그 밖의 종류는 무효).
    StateTreeStateHandle linkedState;
    // LinkedAsset 상태가 부르는 에셋의 StateTreeTemplate::LinkedAssets() 번호다(에셋이 비었거나
    // 다른 종류면 무효).
    StateTreeIndex16 linkedAssetIndex;
    // 자식 범위 [childrenBegin, childrenEnd)다(childrenEnd는 다음 형제 번호).
    uint16 childrenBegin = 0;
    uint16 childrenEnd = 0;
    uint16 enterConditionsBegin = 0;
    uint16 considerationsBegin = 0;
    uint16 transitionsBegin = 0;
    uint16 tasksBegin = 0;
    // 매개변수 자리(StateParameterData)와 그 기본값 테이블 번호다.
    StateTreeDataHandle parameterDataHandle;
    StateTreeIndex16 parameterTemplateIndex;
    // 매개변수가 대상인 입력 복사 묶음이다(없으면 무효 — UE ParameterBindingsBatch).
    StateTreeIndex16 parameterBindingsBatch;
    // 들어가는 데 필요한 event다(hasRequiredEvent일 때만 — 9.3절).
    StateTreeCompactEventDesc requiredEventToEnter;
    // 완료 mask(시작 bit만큼 민 값)·mask 번호(uint32 배열)·mask 안 첫 bit다.
    uint32 completionTasksMask = 0;
    uint8 completionTasksMaskBufferIndex = 0;
    uint8 completionTasksMaskBitsOffset = 0;
    StateTreeTaskCompletionType completionTasksControl = StateTreeTaskCompletionType::Any;
    uint8 enterConditionsNum = 0;
    uint8 considerationsNum = 0;
    uint8 transitionsNum = 0;
    uint8 tasksNum = 0;
    uint8 enabledTasksNum = 0;
    // 활성 자리 수다(매개변수 + task).
    uint8 instanceDataNum = 0;
    uint8 depth = 0;
    StateTreeStateType type = StateTreeStateType::State;
    StateTreeStateSelectionBehavior selectionBehavior =
        StateTreeStateSelectionBehavior::TrySelectChildrenInOrder;
    bool enabled = true;
    // 상태 태그로 부를 에셋을 바꿀 수 있는 LinkedAsset 상태다(태그가 있고 매개변수에 binding이
    // 없다 — 10.11절, UE bCanOverrideLinkedAssetAtRuntime).
    bool canOverrideLinkedAsset = false;
    bool checkPrerequisitesWhenActivatingChildDirectly = true;
    // Tick마다 그 상태 task 앞에서 매개변수 묶음을 다시 복사한다(UE bCopyParameterBindingsOnTick).
    bool copyParameterBindingsOnTick = false;
    // 이 상태가 tick 간격(customTickRate초 — 0은 frame마다)을 정한다(9.13절).
    bool hasCustomTickRate = false;
    // 들어가는 데 event가 필요한지와, 전환 요청이 성공하면 그 event를 대기열에서 빼는지다.
    bool hasRequiredEvent = false;
    bool consumeEventOnSelect = false;
    // enter condition 중 상태 변화 event를 받는 것이 있다.
    bool hasStateChangeConditions = false;
    // 켜진 전환의 trigger 마커다.
    bool hasTickTriggerTransitions = false;
    bool hasCompletedTriggerTransitions = false;
    bool hasSucceededTriggerTransitions = false;
    bool hasFailedTriggerTransitions = false;
    bool hasEventTriggerTransitions = false;
    bool hasDelegateTriggerTransitions = false;
    // 실행 마커다(UE UpdateRuntimeFlags — 4.13절): 켜진 task 중 Tick을 부르는 것·event가 있을 때만
    // Tick을 부르는 것·전환 판정을 부르는 것이 있음, 일정 tick이 필요함(늘·event가 있을 때만 —
    // SR3d가 쓴다).
    bool hasTickTasks = false;
    bool hasTickTasksOnlyOnEvents = false;
    bool hasTransitionTasks = false;
    bool cachedRequestTick = false;
    bool cachedRequestTickOnlyOnEvents = false;
    // enter condition 평가 범위 instance 요구(byte 크기·정렬)다.
    uint32 enterConditionScopeSize = 0;
    uint32 enterConditionScopeAlignment = 1;
    // consideration 평가 범위 instance 요구다.
    uint32 considerationScopeSize = 0;
    uint32 considerationScopeAlignment = 1;
    // utility 점수에 곱하는 값이다(10.3절).
    float weight = 1.0f;
    float customTickRate = 0.0f;
};

} // namespace rocks
