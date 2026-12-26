#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>

// 상태 선택이다(UE SelectState·SelectStateInternal·SelectStateFromSourceInternal·
// TrySelectChildrenInOrder·TryFollowTransitions — Docs/Design/StateTree 4.8절). 선택은 활성 상태를
// 바꾸지 않는다.
namespace rocks {

namespace {

// 로그 경로 글 버퍼 크기다(잘리면 잘린 채로 쓴다).
constexpr usize StateTreeSelectPathTextBytes = 256;

// 걷기 하나가 넣은 것을 실패 때 되돌리는 마커다(UE FCleanUpOnExit — target도 되돌린다, SRD32).
struct StateTreeSelectionMark {
    uint32 count;
    uint32 frameCount;
    StateTreeActiveState target;
};

StateTreeSelectionMark StateTreeMarkSelection(const StateTreeSelectionResult& out) noexcept {
    return StateTreeSelectionMark{out.states.Num(), static_cast<uint32>(out.states.Frames().Size()),
                                  out.target};
}

void StateTreeRestoreSelection(StateTreeSelectionResult& out,
                               const StateTreeSelectionMark& mark) noexcept {
    for (uint32 index = mark.count; index < out.states.Num(); ++index) {
        out.events[index] = nullptr;
    }

    out.states.Truncate(mark.count, mark.frameCount);
    out.target = mark.target;
}

} // namespace

StateTreeExecutionCore::SelectionScratchMark
StateTreeExecutionCore::MarkSelectionScratch() const noexcept {
    return SelectionScratchMark{selectedParameters_.Size(), droppedEvents_.Size(),
                                data_.trees_.Size()};
}

void StateTreeExecutionCore::RestoreSelectionScratch(const SelectionScratchMark& mark) noexcept {
    // 전역 노드가 멈추며 고른 상태의 임시 매개변수를 쓸 수 있으므로 tree를 먼저 닫는다. 같은
    // 까닭으로 선택 경로는 부른 쪽이 이 뒤에 되돌린다.
    while (data_.trees_.Size() > mark.trees) {
        DiscardTree(data_.trees_[data_.trees_.Size() - 1]->id, StateTreeRunStatus::Stopped);
    }

    static_cast<void>(selectedParameters_.TryRemoveAt(mark.parameters, selectedParameters_.Size() -
                                                                           mark.parameters));
    static_cast<void>(
        droppedEvents_.TryRemoveAt(mark.droppedEvents, droppedEvents_.Size() - mark.droppedEvents));
}

bool StateTreeExecutionCore::SelectState(const SelectArgs& args,
                                         StateTreeSelectionResult& out) noexcept {
    if (!args.target.IsValid() || args.target.IsCompletionState() ||
        args.target.index >= templ_->States().Size()) {
        return false;
    }

    // 4.8절 2: 대상에서 frame 뿌리까지 올라간 경로를 뒤집는다(UE GetStatesListToState).
    StateTreeStateHandle path[StateTreeMaxActiveStates];
    uint32 depth = 0;
    for (StateTreeStateHandle at = args.target; at.IsValid(); at = StateOf(at).parent) {
        if (depth == StateTreeMaxActiveStates) {
            Log::Error(LogStateTree, "State Tree ({Asset}) state '{State}' is too deep to select",
                       templ_->AssetName(), StateNameOf(args.target));
            return false;
        }

        path[depth] = at;
        ++depth;
    }

    for (uint32 index = 0; index < depth / 2; ++index) {
        const StateTreeStateHandle swapped = path[index];
        path[index] = path[depth - 1 - index];
        path[depth - 1 - index] = swapped;
    }

    // 10.9절 선택 1: 대상의 frame을 소스의 frame에서 위로 찾는다. 더 깊은 frame은 보지 않는다.
    // 대상은 지금 tree의 상태라 그 tree의 첫 frame까지만 본다(10.10절).
    const Span<const StateTreeActiveFrame> frames = args.active.Frames();
    uint32 frame = args.sourceCount != 0 ? args.active.FrameOf(args.sourceCount - 1) : 0;
    // 따라가던 전환이 다른 에셋까지 들어갔으면 소스가 더 깊은 tree에 있다.
    while (!frames.IsEmpty() && frames[frame].tree != tree_->id) {
        if (frame == 0) {
            platform::Fatal("StateTree transition target is not in an active tree");
        }

        --frame;
    }

    bool frameFound = frames.IsEmpty() ? path[0] == state_.rootState : false;
    while (!frames.IsEmpty()) {
        frameFound = frames[frame].rootState == path[0];
        if (frameFound || args.active.IsTreeRoot(frame)) {
            break;
        }

        --frame;
    }

    out = StateTreeSelectionResult{};
    const SelectionScope selectionScope{selection_, selection_};
    selection_ = &out;
    // 앞 frame들은 그대로 남는다. 뿌리를 찾지 못했으면 tree의 첫 frame을 바꾼다(SRD90).
    out.states = args.active;
    out.states.KeepFrames(frame);
    const uint32 kept = out.states.Num();
    for (uint32 index = 0; index < kept && !args.activeEvents.IsEmpty(); ++index) {
        out.events[index] = args.activeEvents[index];
    }

    // 새 뿌리는 그 frame의 활성 상태와 소스를 보지 않는다(모두 Changed로 나간다 — 4.8절 6).
    WalkArgs walk;
    walk.path = Span<const StateTreeStateHandle>(path, depth);
    if (frameFound) {
        const Span<const StateTreeActiveState> active = args.active.View();
        walk.active = active.Mid(kept);
        walk.source = active.Left(args.sourceCount).Mid(kept);
    }

    if (!out.states.PushFrame(path[0], tree_->id)) {
        platform::Fatal("StateTree selection has too many frames");
    }

    bool selected = SelectWalk(args, walk, out);

    // 4.8절 4: fallback(UE 6858–6885 — 대상의 frame을 찾았을 때만, SRD83).
    if (!selected && args.fallback == StateTreeSelectionFallback::NextSelectableSibling &&
        depth >= 2 && frameFound) {
        const StateTreeCompactState& parent = StateOf(path[depth - 2]);
        for (uint32 sibling = StateOf(path[depth - 1]).childrenEnd; sibling < parent.childrenEnd;
             sibling = StateOf(path[depth - 1]).childrenEnd) {
            path[depth - 1] = StateTreeStateHandle{static_cast<uint16>(sibling)};
            SelectArgs siblingArgs = args;
            siblingArgs.target = path[depth - 1];
            if (SelectWalk(siblingArgs, walk, out)) {
                selected = true;
                break;
            }
        }
    }

    if (!selected) {
        out = StateTreeSelectionResult{};
        return false;
    }

    out.newRoot = !state_.hasFrame || out.states.Frames()[0].rootState != state_.rootState;
    return true;
}

bool StateTreeExecutionCore::SelectWalk(const SelectArgs& args, const WalkArgs& walk,
                                        StateTreeSelectionResult& out) noexcept {
    const StateTreeStateHandle next = walk.path[0];
    const StateTreeCompactState& state = StateOf(next);
    const StateTreeDebugPhaseScope phase(*this, StateTreeDebugPhase::StateSelection, next);
    if (!state.enabled) {
        Log::Trace(LogStateTree, "Ignoring disabled state '{State}'", StateNameOf(next));
        return false;
    }

    if (state.selectionBehavior == StateTreeStateSelectionBehavior::None) {
        Log::Trace(LogStateTree, "Ignoring state '{State}' with selection behavior None",
                   StateNameOf(next));
        return false;
    }

    const StateTreeSelectionMark mark = StateTreeMarkSelection(out);
    const SelectionScratchMark scratchMark = MarkSelectionScratch();

    // 4.8절 3 소스 공통 조상(UE SelectStateFromSourceInternal).
    const bool createsForCompleted = StateTreeHasRule(
        args.rules, StateTreeStateSelectionRules::CompletedTransitionStatesCreateNewStates);
    if (!walk.source.IsEmpty() && walk.path.Size() > 1 && next == walk.source[0].state) {
        const bool completed = createsForCompleted && IsActiveCompleted(walk.source[0]);
        const bool isTransitionSource = walk.source.Size() == 1;
        if (!(isTransitionSource && completed)) {
            const StateTreeActiveState common = walk.source[0];
            const uint32 commonIndex = out.states.Num();
            if (!out.states.Push(common)) {
                return false;
            }

            // 그대로 남는 상태는 event를 다시 보지 않는다(9.7절). 소스 경로는 활성 경로의
            // 앞부분이라 선택과 번호가 같다.
            if (!args.activeEvents.IsEmpty()) {
                out.events[commonIndex] = args.activeEvents[commonIndex];
            }

            WalkArgs inner;
            inner.path = walk.path.Mid(1);
            inner.active = walk.active.Mid(1);
            inner.source = walk.source.Mid(1);
            bool selected = SelectWalk(args, inner, out);
            // CompletedStateBeforeTransitionSourceFailsTransition: 소스 앞의 완료된 상태가 선택에
            // 그대로 남으면 실패다(TryFollowTransitions가 그 상태를 빼면 성공).
            if (selected && completed &&
                StateTreeHasRule(args.rules,
                                 StateTreeStateSelectionRules::
                                     CompletedStateBeforeTransitionSourceFailsTransition)) {
                for (uint32 index = 0; index < out.states.Num(); ++index) {
                    if (out.states[index] == common) {
                        Log::Trace(LogStateTree,
                                   "Selection fails because state '{State}' is completed",
                                   StateNameOf(next));
                        selected = false;
                        break;
                    }
                }
            }

            if (!selected) {
                RestoreSelectionScratch(scratchMark);
                StateTreeRestoreSelection(out, mark);
            }

            return selected;
        }
    }

    // 4.8절 3 보통 길.
    const bool isTarget = walk.path.Size() <= 1;
    const bool inActive = !walk.active.IsEmpty() && walk.active[0].state == next;
    const bool createsForReselected =
        StateTreeHasRule(args.rules, StateTreeStateSelectionRules::ReselectedStateCreatesNewStates);
    const bool createNew = !inActive || (createsForReselected && isTarget) ||
                           (createsForCompleted && IsActiveCompleted(walk.active[0]));

    const StateTreeActiveState selectedState =
        createNew ? StateTreeActiveState{next, NextStateId()} : walk.active[0];
    if (!out.states.Push(selectedState)) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) reached the maximum depth selecting '{State}'",
                   templ_->AssetName(), StateNameOf(next));
        return false;
    }

    if (isTarget && out.target.id == 0) {
        out.target = selectedState;
    }

    // 8.6절: enter condition과 자손의 매개변수가 새 값을 읽도록 먼저 복사한다(UE 7162–7203).
    if (!PrepareSelectedParameters(selectedState)) {
        RestoreSelectionScratch(scratchMark);
        StateTreeRestoreSelection(out, mark);
        return false;
    }

    WalkArgs inner;
    inner.path = walk.path.Mid(1);
    inner.active = createNew ? Span<const StateTreeActiveState>() : walk.active.Mid(1);

    // 9.7절: event마다 enter condition과 자식 걷기를 다시 한다. 상태 id와 매개변수 복사는 한
    // 번이다.
    const uint32 entered = out.states.Num() - 1;
    const StateTreeSelectionMark enteredMark = StateTreeMarkSelection(out);
    const SelectionScratchMark enteredScratchMark = MarkSelectionScratch();
    EventCandidates candidates = StateEvents(args, next, isTarget);
    while (NextEvent(candidates, out.events[entered])) {
        if (SelectEntered(args, inner, next, out)) {
            return true;
        }

        RestoreSelectionScratch(enteredScratchMark);
        StateTreeRestoreSelection(out, enteredMark);
    }

    RestoreSelectionScratch(scratchMark);
    StateTreeRestoreSelection(out, mark);
    return false;
}

bool StateTreeExecutionCore::SelectEntered(const SelectArgs& args, const WalkArgs& inner,
                                           StateTreeStateHandle entered,
                                           StateTreeSelectionResult& out) noexcept {
    const StateTreeCompactState& state = StateOf(entered);
    const bool isTarget = inner.path.IsEmpty();
    if ((isTarget || state.checkPrerequisitesWhenActivatingChildDirectly) &&
        !TestConditions(entered, state.enterConditionsBegin, state.enterConditionsNum,
                        StateTreeDebugPhase::EnterConditions)) {
        return false;
    }

    if (!isTarget) {
        return SelectWalk(args, inner, out);
    }

    const uint32 depth = out.states.Num();
    const auto selected = out.states.Last().id;
    if (!SelectBehavior(args, inner, entered, out)) {
        return false;
    }

    // 더 깊이 가지 않았으면 이 상태가 선택의 끝이다. 전환을 따라갔으면 그 선택이 알렸고, 같은
    // 상태로 돌아왔어도 id가 다르다.
    if (out.states.Num() == depth && out.states.Last().id == selected) {
        ReportState(StateTreeDebugEventType::Selected, entered);
    }

    return true;
}

bool StateTreeExecutionCore::SelectBehavior(const SelectArgs& args, const WalkArgs& inner,
                                            StateTreeStateHandle entered,
                                            StateTreeSelectionResult& out) noexcept {
    const StateTreeCompactState& state = StateOf(entered);
    const StateTreeDebugPhaseScope phase(*this, StateTreeDebugPhase::TrySelectBehavior, entered);
    if (state.type == StateTreeStateType::Linked) {
        return SelectLinked(args, inner, entered, out);
    }

    if (state.type == StateTreeStateType::LinkedAsset) {
        return SelectLinkedAsset(args, inner, entered, out);
    }

    switch (state.selectionBehavior) {
    case StateTreeStateSelectionBehavior::TryEnterState:
        return true;
    case StateTreeStateSelectionBehavior::TrySelectChildrenInOrder:
        return SelectChildrenInOrder(args, inner, entered, out);
    case StateTreeStateSelectionBehavior::TrySelectChildrenAtRandom:
        return SelectChildrenAtRandom(args, inner, entered, out);
    case StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility:
        return SelectChildrenWithHighestUtility(args, inner, entered, out);
    case StateTreeStateSelectionBehavior::TrySelectChildrenAtRandomWeightedByUtility:
        return SelectChildrenWeightedByUtility(args, inner, entered, out);
    case StateTreeStateSelectionBehavior::TryFollowTransitions:
        return SelectFollowTransitions(args, entered, out);
    default:
        // None은 SelectWalk가 걸렀고 모르는 값은 컴파일이 막는다.
        return false;
    }
}

bool StateTreeExecutionCore::SelectChild(const SelectArgs& args, const WalkArgs& next,
                                         StateTreeStateHandle child,
                                         StateTreeSelectionResult& out) noexcept {
    WalkArgs childWalk;
    childWalk.path = Span<const StateTreeStateHandle>(&child, 1);
    childWalk.active = next.active;
    return SelectWalk(args, childWalk, out);
}

bool StateTreeExecutionCore::SelectLinked(const SelectArgs& args, const WalkArgs& next,
                                          StateTreeStateHandle linked,
                                          StateTreeSelectionResult& out) noexcept {
    const StateTreeStateHandle subtree = StateOf(linked).linkedState;
    for (const StateTreeActiveFrame& frame : out.states.Frames()) {
        if (frame.tree == tree_->id && frame.rootState == subtree) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) state '{State}' can't recursively enter subtree "
                       "'{Target}'",
                       templ_->AssetName(), StateNameOf(linked), StateNameOf(subtree));
            return false;
        }
    }

    // 넣은 frame은 실패하면 부른 쪽(SelectWalk)이 되돌린다.
    if (!out.states.PushFrame(subtree, tree_->id)) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state '{State}' can't enter subtree '{Target}': more than "
                   "{Limit} subtrees would be active",
                   templ_->AssetName(), StateNameOf(linked), StateNameOf(subtree),
                   StateTreeMaxActiveFrames - 1);
        return false;
    }

    return SelectChild(args, next, subtree, out);
}

bool StateTreeExecutionCore::SelectChildrenInOrder(const SelectArgs& args, const WalkArgs& next,
                                                   StateTreeStateHandle parent,
                                                   StateTreeSelectionResult& out) noexcept {
    const StateTreeCompactState& state = StateOf(parent);
    // 자식이 없으면 이 상태를 고른다(UE TrySelectChildrenInOrder).
    if (state.childrenBegin == state.childrenEnd) {
        return true;
    }

    for (uint32 child = state.childrenBegin; child < state.childrenEnd;
         child = StateOf(StateTreeStateHandle{static_cast<uint16>(child)}).childrenEnd) {
        if (SelectChild(args, next, StateTreeStateHandle{static_cast<uint16>(child)}, out)) {
            return true;
        }
    }

    return false;
}

bool StateTreeExecutionCore::SelectFollowTransitions(const SelectArgs& args,
                                                     StateTreeStateHandle state,
                                                     StateTreeSelectionResult& out) noexcept {
    // 사슬이 가득이면 이 상태를 펼치지 않는다(SRD33).
    if (followDepth_ == StateTreeMaxFollowDepth) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) follow transitions from '{State}' are nested deeper "
                     "than {Limit}.",
                     templ_->AssetName(), StateNameOf(state), StateTreeMaxFollowDepth);
        return false;
    }

    followChain_[followDepth_++] = FollowedState{tree_->id, state};
    const StateTreeCompactState& compact = StateOf(state);
    const Span<const StateTreeCompactTransition> transitions = templ_->Transitions();
    StateTreeTransitionPriority chosen = StateTreeTransitionPriority::None;
    bool selected = false;
    for (uint32 offset = 0; offset < compact.transitionsNum; ++offset) {
        const StateTreeIndex16 transitionIndex{
            static_cast<uint16>(static_cast<uint32>(compact.transitionsBegin) + offset)};
        const StateTreeCompactTransition& transition = transitions[transitionIndex.value];
        if (!transition.transitionEnabled || transition.priority <= chosen ||
            StateTreeTriggerHasAny(transition.trigger,
                                   StateTreeTransitionTrigger::OnStateCompleted) ||
            !transition.state.IsValid() || transition.state.IsCompletionState() ||
            !transition.delay.IsEmpty()) {
            continue;
        }

        // 선택 반복 막기(UE: 이미 선택에 있는 대상, Rocks: 펼치는 사슬의 상태도 — SRD33).
        bool loop = out.states.IdOf(transition.state, tree_->id) != 0;
        for (uint32 index = 0; !loop && index < followDepth_; ++index) {
            loop = followChain_[index].tree == tree_->id &&
                   followChain_[index].state == transition.state;
        }

        if (loop) {
            char storage[StateTreeSelectPathTextBytes];
            FixedStringBuilder prior{Span<char>(storage)};
            AppendPath(prior, out.states);
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) loop detected when trying to select state "
                         "'{Target}' from '{State}'. Prior states: {Path}.",
                         templ_->AssetName(), StateNameOf(transition.state), StateNameOf(state),
                         prior.View());
            continue;
        }

        if (transition.trigger == StateTreeTransitionTrigger::OnDelegate &&
            !IsProcessingBroadcast(transition.requiredDelegate)) {
            continue;
        }

        // 9.7절: 바깥 요청이 event를 가졌으면 그것 하나를(서술은 다시 보지 않는다 — UE
        // GetTriggerTransitionEvent), 아니면 대기열의 맞는 event를 차례로 쓴다.
        const bool onEvent = transition.trigger == StateTreeTransitionTrigger::OnEvent;
        EventCandidates candidates = onEvent && args.event.Get() == nullptr
                                         ? QueuedEvents(transition.requiredEvent)
                                         : EventCandidates::Single(onEvent ? args.event : nullptr);
        StateTreeSharedEvent event;
        while (NextEvent(candidates, event)) {
            ReportTransition(StateTreeDebugEventType::Evaluating, state, transitionIndex,
                             transition.state, transition.priority);
            if (!TestTransitionConditions(state, transition, event) ||
                !FollowTransition(transition, event, out)) {
                continue;
            }

            if (onEvent && transition.consumeEventOnSelect) {
                static_cast<void>(ConsumeEvent(event));
            }

            chosen = transition.priority;
            selected = true;
            break;
        }
    }

    --followDepth_;
    return selected;
}

bool StateTreeExecutionCore::FollowTransition(const StateTreeCompactTransition& transition,
                                              const StateTreeSharedEvent& event,
                                              StateTreeSelectionResult& out) noexcept {
    // 지금 선택을 활성으로 보고 마지막 선택 상태를 소스로 다시 고른다(UE SelectState).
    SelectArgs args{out.states};
    args.sourceCount = out.states.Num();
    args.targetTree = tree_->id;
    args.target = transition.state;
    args.fallback = transition.fallback;
    args.rules = StateTreeRulesForTransition(templ_->StateSelectionRules(),
                                             transition.changeTypeTargetStateRule);
    args.event = event;
    args.activeEvents = Span<const StateTreeSharedEvent>(out.events, out.states.Num());
    StateTreeSelectionResult followed;
    const SelectionScratchMark mark = MarkSelectionScratch();
    if (!SelectState(args, followed)) {
        return false;
    }

    if (!KeepDroppedEvents(out, followed)) {
        RestoreSelectionScratch(mark);
        return false;
    }

    // 대상은 바깥 걷기가 정한 것(follow 상태 자신)을 둔다(UE TargetState는 한 번만).
    if (out.target.id != 0) {
        followed.target = out.target;
    }

    out = Move(followed);
    return true;
}

} // namespace rocks
