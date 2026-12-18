#pragma once

#include "StateTreeSelectionResult.h"
#include "StateTreeTransitionRequest.h"

#include <Core/Containers/Span.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <StateTree/Execution/StateTreeExecutionContext.h>
#include <StateTree/Execution/StateTreeExecutionState.h>
#include <StateTree/Execution/StateTreeTasksCompletionStatus.h>
#include <StateTree/Execution/StateTreeTransitionResult.h>
#include <StateTree/StateTreeInstanceData.h>
#include <StateTree/StateTreeTemplate.h>

namespace rocks {

// TryFollowTransitions 따라가기 사슬의 깊이 상한이다(SRD33 — 서로 다른 follow 상태가 이어지는
// 선택 재귀의 stack을 묶는다).
inline constexpr uint32 StateTreeMaxFollowDepth = 16;

class StateTreeRuntimeCondition;
class StateTreeRuntimeEvaluator;
class StateTreeRuntimeTask;

// 실행기 본체다(UE FStateTreeExecutionContext의 실행 몫 — Docs/Design/StateTree 4장). 공개 문맥
// 호출 하나(Start·Stop·Tick)가 만들고 버린다. 실행 상태는 instance data에만 있고 이 객체는 한
// 호출 안의 전환 요청만 가진다. 구현은 기능별 파일이다(Core·Select·EnterExit·TickTasks·
// Transitions·Conditions).
class StateTreeExecutionCore {
public:
    // context의 data가 template을 가진 뒤에만 만든다.
    explicit StateTreeExecutionCore(StateTreeExecutionContext& context) noexcept;

    StateTreeRunStatus Start() noexcept;
    StateTreeRunStatus Stop(StateTreeRunStatus completion) noexcept;
    StateTreeRunStatus Tick(float deltaTime) noexcept;

    // node instance 자리와 그 형식이다(instance 없음은 nullptr·빈 TypeId). node가 지금 콜백 중인
    // 노드가 아니면 Fatal이다.
    void* NodeInstance(const StateTreeRuntimeNode& node, TypeId& type) noexcept;

private:
    // 선택 인자다(4.8절 1).
    struct SelectArgs {
        // 활성으로 보는 경로(frame 활성 경로 또는 TryFollowTransitions의 지금 선택)와 그 뿌리다.
        Span<const StateTreeActiveState> active;
        StateTreeStateHandle activeRoot;
        // active 앞 몇 개가 소스 경로인지다(0은 소스 없음).
        uint32 sourceCount = 0;
        StateTreeStateHandle target;
        StateTreeSelectionFallback fallback = StateTreeSelectionFallback::None;
        // ReselectedStateCreatesNewStates 규칙이다(ForceChanged 전환 — SRD23).
        bool reselectedCreatesNew = false;
    };

    // 걷기의 남은 인자다(UE FSelectStateInternalArguments — 4.8절 3의 P·A·S).
    struct WalkArgs {
        Span<const StateTreeStateHandle> path;
        Span<const StateTreeActiveState> active;
        Span<const StateTreeActiveState> source;
    };

    // 전환 판정 처리기다(4.11절 2 — task가 nullptr이면 상태 처리기).
    struct TransitionHandler {
        const StateTreeRuntimeTask* task = nullptr;
        uint32 activeIndex = 0;
        StateTreeTransitionPriority priority = StateTreeTransitionPriority::Normal;
    };

    // 상태 변화 condition event 종류다(4.12절 3).
    enum class ConditionEvent : uint8 {
        EnterState,
        ExitState,
        StateCompleted
    };

    // CallNode가 콜백 뒤 지금 노드 마커를 되돌리는 범위다.
    struct CurrentNodeRestore {
        StateTreeExecutionContext& context;
        const StateTreeRuntimeNode* previous;

        ~CurrentNodeRestore() noexcept {
            context.currentNode_ = previous;
        }
    };

    // 평가 범위 버퍼를 목록 하나가 쓰는 동안 잡는다. 이미 쓰는 중이면 Fatal이다(4.3절 — 평가는
    // 겹치지 않는다는 계약). 구현은 StateTreeExecutionConditions.cpp다.
    class EvaluationScopeLease {
    public:
        explicit EvaluationScopeLease(StateTreeInstanceData& data) noexcept;
        ~EvaluationScopeLease() noexcept;

        EvaluationScopeLease(const EvaluationScopeLease&) = delete;
        EvaluationScopeLease& operator=(const EvaluationScopeLease&) = delete;

    private:
        StateTreeInstanceData& data_;
    };

    // ---- StateTreeExecutionCore.cpp
    // 노드 콜백을 부른다(지금 노드 마커를 두고 되돌린다 — UE FNodeInstanceDataScope).
    template <class Call>
    auto CallNode(const StateTreeRuntimeNode& node, Call&& call) noexcept {
        CurrentNodeRestore restore{context_, context_.currentNode_};
        context_.currentNode_ = &node;
        return call();
    }

    void TickEvaluators(float deltaTime) noexcept;
    uint32 NextStateId() noexcept;
    void RequestStop(StateTreeRunStatus status) noexcept;
    StateTreeTasksCompletionStatus GlobalTasksStatus() noexcept;
    StateTreeTasksCompletionStatus StateTasksStatus(StateTreeStateHandle state) noexcept;
    const StateTreeCompactState& StateOf(StateTreeStateHandle state) const noexcept;
    const StateTreeRuntimeTask& TaskAt(uint32 nodeIndex) const noexcept;
    const StateTreeRuntimeCondition& ConditionAt(uint32 nodeIndex) const noexcept;
    const StateTreeRuntimeEvaluator& EvaluatorAt(uint32 nodeIndex) const noexcept;
    // 노드 번호가 들어가기를 받았는지다(activeNodeIndex 이하 — 4.10절 2).
    bool HasEntered(uint32 nodeIndex) const noexcept;

    // 로그 도움이다: 상태 이름(완료 handle·무효 포함), 경로 글, 들여쓰기, enum 이름.
    StringView StateNameOf(StateTreeStateHandle state) const noexcept;
    void AppendPath(FixedStringBuilder& out,
                    Span<const StateTreeActiveState> states) const noexcept;
    static StringView Indent(uint32 depth) noexcept;
    static StringView RunStatusName(StateTreeRunStatus status) noexcept;
    static StringView ChangeTypeName(StateTreeStateChangeType type) noexcept;

    // ---- StateTreeExecutionSelect.cpp (4.8절)
    bool SelectState(const SelectArgs& args, StateTreeSelectionResult& out) noexcept;
    bool SelectWalk(const SelectArgs& args, const WalkArgs& walk,
                    StateTreeSelectionResult& out) noexcept;
    bool SelectChildrenInOrder(const SelectArgs& args, const WalkArgs& next,
                               StateTreeStateHandle parent, StateTreeSelectionResult& out) noexcept;
    bool SelectFollowTransitions(StateTreeStateHandle state,
                                 StateTreeSelectionResult& out) noexcept;

    // ---- StateTreeExecutionEnterExit.cpp (4.9·4.10절 1·2)
    StateTreeRunStatus EnterState(const StateTreeSelectionResult& selection,
                                  StateTreeTransitionResult transition) noexcept;
    void ExitState(const StateTreeSelectionResult* selection,
                   StateTreeTransitionResult transition) noexcept;
    void StateCompleted() noexcept;
    StateTreeRunStatus StartGlobals(StateTreeTransitionResult transition) noexcept;
    void StopGlobals(StateTreeTransitionResult transition) noexcept;
    Result<void> PushStateSlots(StateTreeStateHandle state) noexcept;
    void PopStateSlots(StateTreeStateHandle state) noexcept;

    // ---- StateTreeExecutionTickTasks.cpp (4.10절 3)
    StateTreeRunStatus TickTasks(float deltaTime) noexcept;
    bool TickTaskRange(uint32 begin, uint32 count, StateTreeTasksCompletionStatus& status,
                       bool shouldTick, float deltaTime, uint32 depth) noexcept;

    // ---- StateTreeExecutionTransitions.cpp (4.11절)
    bool TriggerTransitions() noexcept;
    void TriggerStateTransitions(uint32 activeIndex) noexcept;
    void TriggerCompletionTransitions() noexcept;
    bool RequestTransition(uint32 sourceStateId, StateTreeStateHandle target,
                           StateTreeTransitionPriority priority,
                           StateTreeSelectionFallback fallback,
                           StateTreeTransitionChangeTypeRules rule) noexcept;

    // ---- StateTreeExecutionConditions.cpp (4.12절)
    bool TestConditions(uint32 begin, uint32 count) noexcept;
    bool MakeScopeInstances(uint32 begin, uint32 count, uint32& made) noexcept;
    void DestroyScopeInstances(uint32 begin, uint32 made) noexcept;
    // 평가 범위 instance 만들기가 실패하면(Error·requestedStop 뒤) 아무 condition도 부르지 않고
    // 거짓이다(4.12절 3).
    bool CallStateChangeConditions(StateTreeStateHandle state, ConditionEvent event,
                                   const StateTreeTransitionResult& transition,
                                   StateTreeRunStatus completionStatus) noexcept;

    StateTreeExecutionContext& context_;
    StateTreeInstanceData& data_;
    const StateTreeTemplate& templ_;
    StateTreeExecutionState& state_;
    // 이 호출의 전환 요청이다(Tick 전환 반복 — 4.7절 3).
    StateTreeTransitionRequest request_;
    // 지금 펼치는 TryFollowTransitions 상태들이다(바깥부터 — SRD33).
    StateTreeStateHandle followChain_[StateTreeMaxFollowDepth];
    uint32 followDepth_ = 0;
};

} // namespace rocks
