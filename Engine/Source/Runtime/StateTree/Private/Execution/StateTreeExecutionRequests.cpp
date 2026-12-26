#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>
#include <Tags/TagDictionary.h>

// 시작 상태 찾기, 전환 요청 API, FinishTask다(UE GetSelectStartStateInfo·RequestTransition·
// FinishTask — Docs/Design/StateTree 5.2·5.4·5.5절).
namespace rocks {

namespace {

// 우선순위 로그 이름이다(UE EStateTreeTransitionPriority 표시 이름).
StringView StateTreeRequestPriorityName(StateTreeTransitionPriority priority) noexcept {
    switch (priority) {
    case StateTreeTransitionPriority::Low:
        return "Low";
    case StateTreeTransitionPriority::Normal:
        return "Normal";
    case StateTreeTransitionPriority::Medium:
        return "Medium";
    case StateTreeTransitionPriority::High:
        return "High";
    case StateTreeTransitionPriority::Critical:
        return "Critical";
    default:
        return "None";
    }
}

} // namespace

bool StateTreeExecutionCore::FindStartState(const StateTreeStartParameters& parameters,
                                            StateTreeStateHandle& target,
                                            StateTreeStateHandle& root) noexcept {
    if (!parameters.startState.HasValue()) {
        target = StateTreeStateHandle::Root();
        root = StateTreeStateHandle::Root();
        return true;
    }

    // 빈 태그는 사전 없이도 못 찾음이다(UE 266 — 무효 태그). 사전 판정보다 먼저 본다.
    const StateTreeStartStateOverride& startState = parameters.startState.Value();
    const Span<const StateTreeCompactState> states = templ_->States();
    StateTreeStateHandle found;
    if (startState.tag.id != Guid{}) {
        if (startState.match == StateTreeStateTagMatch::Includes && context_.tags_ == nullptr) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) needs a tag dictionary to match the start state tag "
                       "({Code})",
                       templ_->AssetName(), ErrorCodeName(ErrorCode::NotReady));
            return false;
        }

        // 너비 우선 순서다(UE GetStateHandleFromGameplayTag). 상태 배열은 선순서라 같은 깊이만
        // 배열 순서로 훑으면 너비 우선의 그 깊이 순서와 같다 — 대기열이 필요 없다.
        uint32 deepest = 0;
        for (const StateTreeCompactState& state : states) {
            deepest = state.depth > deepest ? state.depth : deepest;
        }

        for (uint32 depth = 0; depth <= deepest && !found.IsValid(); ++depth) {
            for (usize index = 0; index < states.Size(); ++index) {
                if (states[index].depth == depth &&
                    StartStateTagMatches(startState, states[index])) {
                    found = StateTreeStateHandle{static_cast<uint16>(index)};
                    break;
                }
            }
        }
    }

    if (!found.IsValid()) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) start state could not be found. The overriding state "
                     "tag is either invalid or no state corresponds to that tag.",
                     templ_->AssetName());
        return false;
    }

    // frame 뿌리는 압축 부모를 따라 올라간 맨 위 상태다(UE 270–283 — 편집 부모가 아니다).
    target = found;
    root = found;
    while (StateOf(root).parent.IsValid()) {
        root = StateOf(root).parent;
    }

    return true;
}

bool StateTreeExecutionCore::StartStateTagMatches(
    const StateTreeStartStateOverride& startState,
    const StateTreeCompactState& state) const noexcept {
    if (state.tag.id == Guid{}) {
        return false;
    }

    if (startState.match == StateTreeStateTagMatch::MatchesExact) {
        return state.tag.id == startState.tag.id;
    }

    const tags::TagDictionary& dictionary = *context_.tags_;
    return dictionary.Matches(dictionary.FindById(state.tag.id),
                              dictionary.FindById(startState.tag.id));
}

void StateTreeExecutionCore::RequestTransitionFromContext(
    const StateTreeTransitionRequest& request) noexcept {
    if (!allowDirectTransitions_) {
        QueueRequest(request);
        return;
    }

    // 5.4절 2: 판정 함수 안. condition·함수 콜백 안이면 그 버퍼가 잡혀 있다(SRD37·10.7절).
    if (data_.evaluationScopeInUse_ || data_.functionScopeInUse_) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) can't request a transition while conditions, "
                   "considerations or property functions are evaluated",
                   templ_->AssetName());
        return;
    }

    Log::Debug(LogStateTree, "Request transition to '{Target}' at priority {Priority}",
               StateNameOf(request.targetState), StateTreeRequestPriorityName(request.priority));
    const uint32 sourceStateId = state_.activeStates.IdOf(context_.currentState_, CurrentTreeId());
    if (RequestTransition(sourceStateId, request.targetState, request.priority, request.fallback,
                          StateTreeTransitionChangeTypeRules::Default)) {
        ReportRequest(context_.currentState_, StateTreeIndex16{});
    }
}

void StateTreeExecutionCore::QueueRequest(const StateTreeTransitionRequest& request) noexcept {
    // 5.4절 3. Start가 첫 상태에 들어가기 전에는 frame이 활성 목록에 없다(UE 2236–2240).
    if (!state_.hasFrame || !state_.frameListed) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) can't request a transition without an active frame. "
                     "Start() must be called before requesting a transition.",
                     templ_->AssetName());
        return;
    }

    const StateTreeActiveStates& active = state_.activeStates;
    if (active.IsEmpty()) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) can't request a transition without an active state. "
                     "Start() must be called before requesting a transition.",
                     templ_->AssetName());
        return;
    }

    if (state_.pendingRequestCount == StateTreeMaxPendingTransitionRequests) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) has too many transition requests ({Count} pending). "
                   "Dropping request.",
                   templ_->AssetName(), state_.pendingRequestCount);
        return;
    }

    // 소스는 지금 콜백 중인 상태, 없으면 지금 tree의 첫 상태다(UE 2229–2230). 고르는 중인 tree에는
    // 아직 활성 상태가 없으므로 소비할 때 찾는다.
    const uint32 tree = CurrentTreeId();
    uint32 sourceStateId = active.IdOf(context_.currentState_, tree);
    if (sourceStateId == 0 && active.HasTree(tree)) {
        sourceStateId = active[active.Frames()[active.FirstFrameOf(tree)].statesBegin].id;
    }

    Log::Debug(LogStateTree, "Request transition to '{Target}' at priority {Priority}",
               StateNameOf(request.targetState), StateTreeRequestPriorityName(request.priority));
    state_.pendingRequests[state_.pendingRequestCount] =
        StateTreePendingTransitionRequest{sourceStateId, tree, request};
    ++state_.pendingRequestCount;
    data_.WakeFor(StateTreeTickReason::TransitionRequest);
}

void StateTreeExecutionCore::ConsumePendingRequests() noexcept {
    // 5.4절 4(UE 5781–5802): 넣은 순서대로, 소스가 남은 요청만. 성공과 상관없이 비운다.
    // 소비 중 선택 condition이 새 문맥으로 넣은 요청은 count 뒤에 붙는다 — 버리지 않고 다음
    // 판정으로 넘긴다(UE는 순회 중 추가라 정의되지 않음, SRD40).
    const uint32 count = state_.pendingRequestCount;
    for (uint32 index = 0; index < count; ++index) {
        const StateTreePendingTransitionRequest& pending = state_.pendingRequests[index];
        const StateTreeActiveStates& active = state_.activeStates;
        uint32 source = active.Num();
        if (pending.sourceStateId != 0) {
            source = active.IndexOfReverse(pending.sourceStateId);
        } else if (active.HasTree(pending.tree)) {
            source = active.Frames()[active.FirstFrameOf(pending.tree)].statesBegin;
        }

        if (source == active.Num()) {
            continue;
        }

        const TreeScope tree(*this, pending.tree);
        if (RequestTransition(active[source].id, pending.request.targetState,
                              pending.request.priority, pending.request.fallback,
                              StateTreeTransitionChangeTypeRules::Default)) {
            ReportRequest(active[source].state, StateTreeIndex16{});
        }
    }

    const uint32 added = state_.pendingRequestCount - count;
    for (uint32 index = 0; index < added; ++index) {
        state_.pendingRequests[index] = state_.pendingRequests[count + index];
    }

    state_.pendingRequestCount = added;
}

void StateTreeExecutionCore::FinishTask(const StateTreeRuntimeTask& task,
                                        StateTreeFinishTaskType type) noexcept {
    // 5.5절 2(UE ensure — SRD39).
    if (context_.currentNode_ != &task || !state_.hasFrame) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) FinishTask was called for task '{Node}' that is not "
                   "being processed",
                   templ_->AssetName(), task.NodeName());
        return;
    }

    const StateTreeTaskStatus status = type == StateTreeFinishTaskType::Succeeded
                                           ? StateTreeTaskStatus::Succeeded
                                           : StateTreeTaskStatus::Failed;
    const uint32 nodeIndex = task.NodeIndex();
    if (context_.currentState_.IsValid()) {
        const StateTreeCompactState& state = StateOf(context_.currentState_);
        const StateTreeActiveStates& active = state_.activeStates;
        StateTreeTasksCompletionStatus view =
            StateTasksStatus(active.IndexOf(context_.currentState_, CurrentTreeId()));
        const uint32 offset = nodeIndex - state.tasksBegin;
        const StateTreeTaskStatus previous = view.Status(offset);
        const StateTreeTaskStatus kept = view.SetStatusWithPriority(offset, status);
        MarkTaskFinished(task, view.IsCompleted(), previous, kept);
        return;
    }

    StateTreeTasksCompletionStatus view = GlobalTasksStatus();
    const uint32 offset = nodeIndex - templ_->GlobalTasksBegin();
    const StateTreeTaskStatus previous = view.Status(offset);
    const StateTreeTaskStatus kept = view.SetStatusWithPriority(offset, status);
    MarkTaskFinished(task, view.IsCompleted(), previous, kept);
}

void StateTreeExecutionCore::MarkTaskFinished(const StateTreeRuntimeTask& task, bool completed,
                                              StateTreeTaskStatus previous,
                                              StateTreeTaskStatus status) noexcept {
    if (completed) {
        state_.hasPendingCompletedState = true;
        data_.WakeFor(StateTreeTickReason::CompletedState);
    }

    BroadcastCompletion(task, previous, status);
}

} // namespace rocks
