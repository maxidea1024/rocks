#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/Object.h>
#include <Object/ObjectRefArray.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyBag.h>
#include <StateTree/StateTreeCondition.h>
#include <StateTree/StateTreeConsideration.h>
#include <StateTree/StateTreeEventDesc.h>
#include <StateTree/StateTreeTask.h>
#include <StateTree/StateTreeTransition.h>
#include <StateTree/StateTreeTypes.h>
#include <Tags/Tag.h>

namespace rocks {

class StateTree;

// StateTree 상태다(UE UStateTreeState — Docs/Design/StateTree 3.5절). 에셋 하위 객체다. 부모는
// 저장하지 않는다 — 컴파일이 subTrees·children을 따라가며 정한다.
//
// 사용 예:
//   StateTreeState* state = ...;  // 쓰기 Borrow 안
//   state->selectionBehavior = StateTreeStateSelectionBehavior::TryEnterState;
//   registry.AddReference(access, stateHandle, state->tasks, taskHandle);
ROCKS_CLASS()
class ROCKS_STATETREE_API StateTreeState final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit StateTreeState(Allocator& allocator) noexcept
        : parameterOverrides(allocator), considerations(allocator), enterConditions(allocator),
          tasks(allocator), transitions(allocator), children(allocator) {
    }

    // 상태 id다(UE ID — 전환 대상·이름 표·기록 전환). 에셋 안에서 비지 않고 겹치지 않아야 한다.
    ROCKS_PROPERTY(Edit, Category = "State") Guid id;
    // 상태 이름이다(UE Name).
    ROCKS_PROPERTY(Edit, Category = "State") Name name;
    // 상태 태그다(UE Tag — 태그 시작 상태·조회).
    ROCKS_PROPERTY(Edit, Category = "State") tags::Tag tag;
    // 상태 종류다(UE Type).
    ROCKS_PROPERTY(Edit, Category = "State") StateTreeStateType type = StateTreeStateType::State;
    // 자식 선택 방식이다(UE SelectionBehavior). Linked·LinkedAsset 상태는 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "State")
    StateTreeStateSelectionBehavior selectionBehavior =
        StateTreeStateSelectionBehavior::TrySelectChildrenInOrder;
    // Linked 상태가 부르는 Subtree 상태의 id다(UE LinkedSubtree). 이 상태에 들어가면 그 Subtree가
    // 아래에서 돌고, Succeeded나 Failed로 끝나면 이 상태가 그 결과로 완료된다. 다른 종류의 상태는
    // 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "State") Guid linkedSubtree;
    // LinkedAsset 상태가 부르는 StateTree다(UE LinkedAsset). 이 상태에 들어가면 그 에셋의
    // evaluator와 전역 task가 시작하고 첫 상태가 아래에서 돈다. 전역 task나 상태가 Succeeded나
    // Failed로 끝나면 이 상태가 그 결과로 완료된다. 스키마 클래스가 이 에셋과 같아야 한다. 비어
    // 있으면 실행 쪽이 상태 태그로 채워야 선택된다(StateTreeInstanceData::SetLinkedOverrides).
    // 다른 종류의 상태는 쓰지 않는다.
    //   combat->type = StateTreeStateType::LinkedAsset;
    //   registry.SetReference(access, combatHandle, combat->linkedAsset, combatTree);
    ROCKS_PROPERTY(Edit, Category = "State") ObjectRef<StateTree> linkedAsset;
    // task 완료 방식이다(UE TasksCompletion).
    ROCKS_PROPERTY(Edit, Category = "State")
    StateTreeTaskCompletionType tasksCompletion = StateTreeTaskCompletionType::Any;
    // 켜기다(UE bEnabled — 꺼진 상태도 번호를 받는다).
    ROCKS_PROPERTY(Edit, Category = "State") bool enabled = true;
    // 자식을 바로 활성할 때 이 상태의 선행 조건을 검사한다(UE
    // bCheckPrerequisitesWhenActivatingChildDirectly).
    ROCKS_PROPERTY(Edit, Category = "State")
    bool checkPrerequisitesWhenActivatingChildDirectly = true;
    // 상태 매개변수의 binding id다(UE Parameters.ID). 매개변수가 있으면 비지 않고 겹치지 않아야
    // 한다.
    ROCKS_PROPERTY(Edit, Category = "State") Guid parametersId;
    // 상태 매개변수의 서술과 기본값이다(UE Parameters.Parameters). 이 상태와 자손 상태의 노드가
    // binding 소스로 쓴다.
    ROCKS_PROPERTY(Edit, Category = "State") PropertyBag parameters;
    // Linked·LinkedAsset 상태가 바꾼 매개변수의 서술 id다(UE Parameters.PropertyOverrides). 부르는
    // Subtree의 매개변수(LinkedAsset은 에셋의 전역 매개변수) 가운데 여기 든 것만 parameters의 값을
    // 쓰고, 나머지는 불리는 쪽의 기본값이다. binding은 어느 쪽 값이든 덮는다. 다른 종류의 상태는
    // 쓰지 않는다.
    ROCKS_PROPERTY(Edit, Category = "State") Array<Guid> parameterOverrides;
    // Tick마다 그 상태 task 앞에서 매개변수 binding을 다시 복사한다(UE
    // bCopyParameterBindingsOnTick).
    ROCKS_PROPERTY(Edit, Category = "State") bool copyParameterBindingsOnTick = false;
    // 이 상태가 활성일 때 tree의 tick 간격을 customTickRate로 정한다(UE bHasCustomTickRate). 활성
    // 상태 여럿이 정하면 가장 짧은 것이다. 스키마가 일정 tick을 허락할 때만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "State") bool hasCustomTickRate = false;
    // tick 간격(초)이다(UE CustomTickRate). 0은 frame마다다.
    ROCKS_PROPERTY(Edit, Category = "State") float customTickRate = 0.0f;
    // 이 상태에 들어가는 데 event가 필요한지다(UE bHasRequiredEventToEnter).
    ROCKS_PROPERTY(Edit, Category = "State") bool hasRequiredEventToEnter = false;
    // 그 event의 서술이다(UE RequiredEventToEnter). 이 상태와 자손 상태의 노드는
    // StateTreeEventSourceId(id)를 binding 소스로 하여 받은 event를 읽는다.
    ROCKS_PROPERTY(Edit, Category = "State") StateTreeEventDesc requiredEventToEnter;
    // 부모가 utility로 자식을 고를 때 considerations 식의 결과에 곱하는 값이다(UE Weight). 0
    // 이상이어야 한다.
    ROCKS_PROPERTY(Edit, Category = "State") float weight = 1.0f;
    // 이 상태의 utility 점수를 정하는 노드들이다(UE Considerations — 목록 순 식). 비면 점수가
    // 0이다. 부모의 선택 방식이 utility일 때만 쓴다.
    ROCKS_PROPERTY(Edit, Category = "State") ObjectRefArray<StateTreeConsideration> considerations;
    // 들어갈 때 검사하는 condition이다(UE EnterConditions — 목록 순 식).
    ROCKS_PROPERTY(Edit, Category = "State") ObjectRefArray<StateTreeCondition> enterConditions;
    // 상태 task다(UE Tasks).
    ROCKS_PROPERTY(Edit, Category = "State") ObjectRefArray<StateTreeTask> tasks;
    // 전환이다(UE Transitions).
    ROCKS_PROPERTY(Edit, Category = "State") ObjectRefArray<StateTreeTransition> transitions;
    // 자식 상태다(UE Children). Linked·LinkedAsset 상태의 자식은 쓰지 않는다. Subtree 자식은 이
    // 상태의 선택에 들지 않고 따로 부르는 묶음이 된다.
    ROCKS_PROPERTY(Edit, Category = "State") ObjectRefArray<StateTreeState> children;
};

} // namespace rocks
