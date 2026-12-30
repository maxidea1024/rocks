#pragma once

#include <Base/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeDelegateListener.h>
#include <StateTree/StateTreeEventDesc.h>
#include <StateTree/StateTreeStateLink.h>
#include <StateTree/StateTreeTypes.h>

namespace rocks {

// StateTree 전환이다(UE FStateTreeTransition — Docs/Design/StateTree 3.5절). condition 목록
// (ObjectRefArray)을 가진 struct는 배열 원소가 될 수 없어 에셋 하위 객체로 둔다.
//
// 사용 예:
//   StateTreeTransition* transition = ...;  // 쓰기 Borrow 안
//   transition->trigger = StateTreeTransitionTrigger::OnStateSucceeded;
//   transition->state.linkType = StateTreeTransitionType::NextState;
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeTransition final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeTransition(Allocator& allocator) noexcept : conditions(allocator) {
    }

    // 전환 id다(UE ID — 이름 표·기록 전환). 에셋 안에서 비지 않고 겹치지 않아야 한다.
    ROCKS_PROPERTY(Edit, Category = "Transition") Guid id;
    // trigger다(UE Trigger).
    ROCKS_PROPERTY(Edit, Category = "Transition")
    StateTreeTransitionTrigger trigger = StateTreeTransitionTrigger::OnStateCompleted;
    // OnEvent 전환이 기다리는 event다(UE RequiredEvent). 다른 trigger에서는 쓰지 않는다. 이 전환의
    // condition은 StateTreeEventSourceId(id)를 binding 소스로 하여 받은 event를 읽는다.
    ROCKS_PROPERTY(Edit, Category = "Transition") StateTreeEventDesc requiredEvent;
    // OnDelegate 전환이 듣는 자리다(UE DelegateListener). 대상 경로가 {id, delegateListener}인
    // 에셋 binding으로 dispatcher나 task의 끝남에 잇는다(9.12절). 값은 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Transition") StateTreeDelegateListener delegateListener;
    // 대상이다(UE State).
    ROCKS_PROPERTY(Edit, Category = "Transition") StateTreeStateLink state;
    // 우선순위다(UE Priority — 완료 계열 trigger는 컴파일이 None으로 바꾼다).
    ROCKS_PROPERTY(Edit, Category = "Transition")
    StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal;
    // 지연이다(UE bDelayTransition·DelayDuration·DelayRandomVariance — 초). 켜면 trigger와
    // condition이 맞은 때부터 delayDuration ± delayRandomVariance 사이의 시간을 기다린 뒤 전환한다.
    // 기다리는 동안 상태를 떠나면 취소되고, 시간이 지나면 condition을 다시 보지 않는다. 둘 다
    // 0–655.35초이고 0.01초 단위다. 완료 계열 trigger에서는 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Transition") bool delayTransition = false;
    ROCKS_PROPERTY(Edit, Category = "Transition") float delayDuration = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Transition") float delayRandomVariance = 0.0f;
    // 전환 condition이다(UE Conditions — 목록 순 식).
    ROCKS_PROPERTY(Edit, Category = "Transition") ObjectRefArray<StateTreeCondition> conditions;
    // 이미 활성인 대상 상태의 변화 규칙이다(UE ReactivateTargetState).
    ROCKS_PROPERTY(Edit, Category = "Transition")
    StateTreeTransitionChangeTypeRules reactivateTargetState =
        StateTreeTransitionChangeTypeRules::Default;
    // 켜기다(UE bTransitionEnabled).
    ROCKS_PROPERTY(Edit, Category = "Transition") bool transitionEnabled = true;
};

} // namespace rocks
