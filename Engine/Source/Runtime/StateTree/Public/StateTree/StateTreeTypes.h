#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// StateTree 공용 enum·handle이다(Docs/Design/StateTree 3.3절). enum 값과 순서는 UE 그대로이고 UE
// deprecated 값은 들이지 않는다.

// frame 하나에 동시에 설 수 있는 상태 수다(UE FStateTreeActiveStates::MaxStates). 깊이가 이 값
// 이상인 상태는 컴파일 Error다.
inline constexpr uint32 StateTreeMaxActiveStates = 8;

// 활성 경로(이어진 모든 frame)의 상태 수와 frame 수 상한이다(Docs/Design/StateTree 10.9절 —
// SRD82). 넘는 선택은 Error 뒤 실패한다.
inline constexpr uint32 StateTreeMaxActivePathStates = 32;
inline constexpr uint32 StateTreeMaxActiveFrames = 8;

// condition·consideration 식 들여쓰기 상한이다(UE UE::StateTree::MaxExpressionIndent).
inline constexpr uint32 StateTreeMaxExpressionIndent = 4;

// 한 완료 묶음(전역 task 또는 상태 하나)의 task 수 상한이다(UE
// FStateTreeTasksCompletionStatus::MaxNumberOfTasksPerGroup).
inline constexpr uint32 StateTreeMaxTasksPerGroup = 32;

// 상태 수 상한이다. 번호가 특별 handle 값(0xFFFC–0xFFFF)에 닿지 않는다(3.7절 1 — SRD21).
inline constexpr uint32 StateTreeMaxStates = 0xFFFC;

// template 하나의 문맥 data와 외부 data 서술 수의 상한이다(Docs/Design/StateTree 6.5절 — SRD44).
// 넘으면 컴파일 Error다.
inline constexpr uint32 StateTreeMaxDataViews = 64;

// 실행 문맥 하나가 담는 view 수와, 외부 data를 모으는 template 수의 상한이다(10.10절 — SRD88).
// 도는 모든 에셋이 나눠 쓴다. 문맥이 고정 칸으로 가져 실행 중 할당이 없다. 넘으면 그 에셋을 부르지
// 못한다(Error).
inline constexpr uint32 StateTreeMaxContextDataViews = 128;
inline constexpr uint32 StateTreeMaxExternalDataSets = 16;

// 실행 결과다(UE EStateTreeRunStatus).
ROCKS_ENUM(ScriptType)
enum class StateTreeRunStatus : uint8 {
    Running,
    Stopped,
    Succeeded,
    Failed,
    Unset
};

// 상태 종류다(UE EStateTreeStateType).
ROCKS_ENUM()
enum class StateTreeStateType : uint8 {
    State,
    Group,
    Linked,
    LinkedAsset,
    Subtree
};

// 다른 상태의 묶음을 부르는 종류인지다. 선택 방식이 고정이고 자식을 쓰지 않는다.
constexpr bool StateTreeIsLinkedType(StateTreeStateType type) noexcept {
    return type == StateTreeStateType::Linked || type == StateTreeStateType::LinkedAsset;
}

// 자식 선택 방식이다(UE EStateTreeStateSelectionBehavior). Utility 둘은 자식의 점수(weight ×
// considerations 식)로 고른다(Docs/Design/StateTree 10.4절).
ROCKS_ENUM()
enum class StateTreeStateSelectionBehavior : uint8 {
    None,
    TryEnterState,
    TrySelectChildrenInOrder,
    TrySelectChildrenAtRandom,
    TrySelectChildrenWithHighestUtility,
    TrySelectChildrenAtRandomWeightedByUtility,
    TryFollowTransitions
};

// 두 값을 견주는 연산자다(UE UE::StateTree::EComparisonOperator — 비교 condition의 `left (연산자)
// right`).
ROCKS_ENUM()
enum class StateTreeComparisonOperator : uint8 {
    Less,
    LessOrEqual,
    Equal,
    NotEqual,
    GreaterOrEqual,
    Greater
};

// task 묶음의 완료 방식이다(UE EStateTreeTaskCompletionType).
ROCKS_ENUM()
enum class StateTreeTaskCompletionType : uint8 {
    All,
    Any
};

// 전환 trigger다(UE EStateTreeTransitionTrigger — bit 값). OnStateCompleted는 Succeeded | Failed다.
// OnEvent와 OnDelegate는 다른 trigger와 섞을 수 없다.
ROCKS_ENUM(Flags)
enum class StateTreeTransitionTrigger : uint8 {
    None = 0,
    OnStateSucceeded = 1,
    OnStateFailed = 2,
    OnStateCompleted = 3,
    OnTick = 4,
    OnEvent = 8,
    OnDelegate = 16
};

// trigger 두 값이 bit 하나라도 같이 가지는지다(UE EnumHasAnyFlags).
constexpr bool StateTreeTriggerHasAny(StateTreeTransitionTrigger trigger,
                                      StateTreeTransitionTrigger mask) noexcept {
    return (static_cast<uint8>(trigger) & static_cast<uint8>(mask)) != 0;
}

// 어느 task 결과를 알릴지다(UE ETaskCompletionCondition — StateTreePropertyBinding::completion).
// None은 task의 끝남이 아닌 보통 binding이다. Fails는 Failed와 Stopped다.
ROCKS_ENUM()
enum class StateTreeTaskCompletionCondition : uint8 {
    None,
    Succeeds,
    Fails,
    Completes
};

// 전환 대상 종류다(UE EStateTreeTransitionType).
ROCKS_ENUM()
enum class StateTreeTransitionType : uint8 {
    None,
    Succeeded,
    Failed,
    GotoState,
    Parent,
    NextState,
    NextSelectableState,
    NextParent,
    NextSelectableParent
};

// 전환 우선순위다(UE EStateTreeTransitionPriority — 값 비교가 우선순위다).
ROCKS_ENUM(ScriptType)
enum class StateTreeTransitionPriority : uint8 {
    None,
    Low,
    Normal,
    Medium,
    High,
    Critical
};

// condition·consideration 식 연산이다(UE EStateTreeExpressionOperand). Copy는 컴파일이 첫 항에만
// 쓰고 편집 값으로는 받지 않는다. consideration에서 And는 작은 값, Or는 큰 값, Multiply는 곱이다.
// Multiply는 consideration 전용이라 condition에서 컴파일 Error다.
ROCKS_ENUM()
enum class StateTreeExpressionOperand : uint8 {
    Copy,
    And,
    Or,
    Multiply
};

// condition 평가 방식이다(UE EStateTreeConditionEvaluationMode).
ROCKS_ENUM()
enum class StateTreeConditionEvaluationMode : uint8 {
    Evaluated,
    ForcedTrue,
    ForcedFalse
};

// 전환 대상 선택이 실패했을 때 대신 고를 것이다(UE EStateTreeSelectionFallback).
ROCKS_ENUM()
enum class StateTreeSelectionFallback : uint8 {
    None,
    NextSelectableSibling
};

// 이미 활성인 대상 상태로 전환할 때의 변화 규칙이다(UE EStateTreeTransitionChangeTypeRules).
ROCKS_ENUM()
enum class StateTreeTransitionChangeTypeRules : uint8 {
    ForceChanged,
    ForceSustained,
    Default
};

// 상태 변화 종류다(UE EStateTreeStateChangeType).
ROCKS_ENUM(ScriptType)
enum class StateTreeStateChangeType : uint8 {
    None,
    Changed,
    Sustained
};

// task 끝내기 결과다(UE EStateTreeFinishTaskType).
ROCKS_ENUM()
enum class StateTreeFinishTaskType : uint8 {
    Failed,
    Succeeded
};

// 상태를 고르는 규칙이다(UE EStateTreeStateSelectionRules — bit 값). 스키마의 StateSelectionRules가
// 정하고 컴파일이 template에 옮긴다(Docs/Design/StateTree 10.12절).
enum class StateTreeStateSelectionRules : uint8 {
    // 활성 상태는 완료되었어도 그대로 이어진다(UE 5.6의 동작).
    None = 0,
    // 전환의 소스나 대상(과 그 자손)이 완료된 상태면 새 상태로 다시 들어간다. 이 규칙이 없으면 이어
    // 쓰는 상태의 완료를 지우기만 한다.
    CompletedTransitionStatesCreateNewStates = 1,
    // 소스보다 위의 완료된 상태가 그대로 남는 전환은 실패한다. 없으면 완료가 뜻한 전환이 한 Tick
    // 늦을 수 있다. CompletedTransitionStatesCreateNewStates와 함께일 때만 뜻이 있다.
    CompletedStateBeforeTransitionSourceFailsTransition = 2,
    // 이미 활성인 대상과 그 자손도 새 상태로 다시 들어간다. 전환의 ForceChanged·ForceSustained가 그
    // 전환에서 이 규칙을 켜고 끈다.
    ReselectedStateCreatesNewStates = 4,
    Default = CompletedTransitionStatesCreateNewStates |
              CompletedStateBeforeTransitionSourceFailsTransition
};

constexpr StateTreeStateSelectionRules operator|(StateTreeStateSelectionRules left,
                                                 StateTreeStateSelectionRules right) noexcept {
    return static_cast<StateTreeStateSelectionRules>(static_cast<uint8>(left) |
                                                     static_cast<uint8>(right));
}

// rules가 rule의 bit를 모두 가지는지다.
constexpr bool StateTreeHasRule(StateTreeStateSelectionRules rules,
                                StateTreeStateSelectionRules rule) noexcept {
    return (static_cast<uint8>(rules) & static_cast<uint8>(rule)) == static_cast<uint8>(rule);
}

// 전환의 변화 규칙 change를 tree의 규칙 rules에 얹은 것이다(UE
// FCompactStateTransition::GetStateSelectionRulesForTransition).
constexpr StateTreeStateSelectionRules
StateTreeRulesForTransition(StateTreeStateSelectionRules rules,
                            StateTreeTransitionChangeTypeRules change) noexcept {
    constexpr StateTreeStateSelectionRules Reselected =
        StateTreeStateSelectionRules::ReselectedStateCreatesNewStates;
    switch (change) {
    case StateTreeTransitionChangeTypeRules::ForceChanged:
        return rules | Reselected;
    case StateTreeTransitionChangeTypeRules::ForceSustained:
        return static_cast<StateTreeStateSelectionRules>(static_cast<uint8>(rules) &
                                                         ~static_cast<uint8>(Reselected));
    case StateTreeTransitionChangeTypeRules::Default:
        break;
    }

    return rules;
}

// 실행 노드 종류다(template 노드 배열 자리 — 3.6절).
enum class StateTreeNodeKind : uint8 {
    Task,
    Condition,
    Evaluator,
    Consideration,
    PropertyFunction
};

// 상태에 들어가기를 받지 않고 평가만 하는 노드인지다. 이 노드의 instance는 목록(함수는 복사 묶음)
// 하나를 평가하는 동안만 산다.
constexpr bool StateTreeIsEvaluationNode(StateTreeNodeKind kind) noexcept {
    return kind == StateTreeNodeKind::Condition || kind == StateTreeNodeKind::Consideration ||
           kind == StateTreeNodeKind::PropertyFunction;
}

// 상태 handle이다(UE FStateTreeStateHandle — template 상태 배열 번호와 특별 값).
//
// 사용 예:
//   const StateTreeStateHandle target = transition.state;
//   if (target.IsValid() && !target.IsCompletionState()) { ... templ.States()[target.index] ... }
struct StateTreeStateHandle {
    static constexpr uint16 InvalidIndex = 0xFFFF;
    static constexpr uint16 SucceededIndex = 0xFFFE;
    static constexpr uint16 FailedIndex = 0xFFFD;
    static constexpr uint16 StoppedIndex = 0xFFFC;

    uint16 index = InvalidIndex;

    static constexpr StateTreeStateHandle Invalid() noexcept {
        return StateTreeStateHandle{InvalidIndex};
    }

    static constexpr StateTreeStateHandle Succeeded() noexcept {
        return StateTreeStateHandle{SucceededIndex};
    }

    static constexpr StateTreeStateHandle Failed() noexcept {
        return StateTreeStateHandle{FailedIndex};
    }

    static constexpr StateTreeStateHandle Stopped() noexcept {
        return StateTreeStateHandle{StoppedIndex};
    }

    static constexpr StateTreeStateHandle Root() noexcept {
        return StateTreeStateHandle{0};
    }

    constexpr bool IsValid() const noexcept {
        return index != InvalidIndex;
    }

    // Succeeded·Failed·Stopped다.
    constexpr bool IsCompletionState() const noexcept {
        return index == SucceededIndex || index == FailedIndex || index == StoppedIndex;
    }

    friend constexpr bool operator==(StateTreeStateHandle, StateTreeStateHandle) noexcept = default;
};

// 16 bit 번호다(UE FStateTreeIndex16 — 0xFFFF 무효).
struct StateTreeIndex16 {
    static constexpr uint16 InvalidValue = 0xFFFF;

    uint16 value = InvalidValue;

    constexpr bool IsValid() const noexcept {
        return value != InvalidValue;
    }

    friend constexpr bool operator==(StateTreeIndex16, StateTreeIndex16) noexcept = default;
};

// 8 bit 번호다(UE FStateTreeIndex8 — 0xFF 무효).
struct StateTreeIndex8 {
    static constexpr uint8 InvalidValue = 0xFF;

    uint8 value = InvalidValue;

    constexpr bool IsValid() const noexcept {
        return value != InvalidValue;
    }

    friend constexpr bool operator==(StateTreeIndex8, StateTreeIndex8) noexcept = default;
};

// 실행 데이터 자리 종류다(UE EStateTreeDataSourceType 중 SR1a가 쓰는 것 — 3.3절). 나머지 종류는
// 그 단계가 더한다(저장하지 않는 실행 값이다).
enum class StateTreeDataSourceType : uint8 {
    None,
    // evaluator·전역 task의 전역 자리다.
    GlobalInstanceData,
    // 활성 상태 task의 자리다.
    ActiveInstanceData,
    // 상태 매개변수 자리다(StateTreeCompactParameters).
    StateParameterData,
    // Subtree의 매개변수다. 연결 상태가 불렀으면 그 연결 상태의 묶음이고, 아니면 자기
    // 자리다(10.9절).
    SubtreeParameterData,
    // 전역 매개변수 묶음이다(번호 없음 — instance data의 GlobalParameters).
    GlobalParameterData,
    // condition·consideration이 평가하는 동안만 사는 자리다.
    EvaluationScopeInstanceData,
    // 스키마가 정한 문맥 data다(6.3절 — 실행 문맥이 받은 view).
    ContextData,
    // 노드가 linker로 연결한 외부 data다(6.4절 — 수집기가 채운 view).
    ExternalData,
    // 상태가 들어갈 때 받은 event다(9.4절 — 번호 없음, state가 그 상태).
    StateEventData,
    // 지금 평가하는 OnEvent 전환의 event다(9.4절 — 번호는 template 전환 번호).
    TransitionEventData
};

// 실행 데이터 자리 handle이다(UE FStateTreeDataHandle). state는 활성 자리·매개변수 자리·상태
// event의 상태다.
struct StateTreeDataHandle {
    StateTreeDataSourceType source = StateTreeDataSourceType::None;
    uint16 index = 0;
    StateTreeStateHandle state;

    constexpr bool IsValid() const noexcept {
        return source != StateTreeDataSourceType::None;
    }

    friend constexpr bool operator==(const StateTreeDataHandle&,
                                     const StateTreeDataHandle&) noexcept = default;
};

} // namespace rocks
