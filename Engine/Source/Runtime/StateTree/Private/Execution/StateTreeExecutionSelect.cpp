#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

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
    StateTreeActiveState target;
};

StateTreeSelectionMark StateTreeMarkSelection(const StateTreeSelectionResult& out) noexcept {
    return StateTreeSelectionMark{out.states.Num(), out.target};
}

void StateTreeRestoreSelection(StateTreeSelectionResult& out,
                               const StateTreeSelectionMark& mark) noexcept {
    out.states.Truncate(mark.count);
    out.target = mark.target;
}

} // namespace

bool StateTreeExecutionCore::SelectState(const SelectArgs& args,
                                         StateTreeSelectionResult& out) noexcept {
    if (!args.target.IsValid() || args.target.IsCompletionState() ||
        args.target.index >= templ_.States().Size()) {
        return false;
    }

    // 4.8절 2: 대상에서 frame 뿌리까지 올라간 경로를 뒤집는다(UE GetStatesListToState).
    StateTreeStateHandle path[StateTreeMaxActiveStates];
    uint32 depth = 0;
    for (StateTreeStateHandle at = args.target; at.IsValid(); at = StateOf(at).parent) {
        if (depth == StateTreeMaxActiveStates) {
            Log::Error(LogStateTree, "State Tree ({Asset}) state '{State}' is too deep to select",
                       templ_.AssetName(), StateNameOf(args.target));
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

    out = StateTreeSelectionResult{};
    out.rootState = path[0];
    const SelectionPathScope pathScope{selectionPath_, selectionPath_};
    selectionPath_ = &out.states;
    const bool sameRoot = path[0] == args.activeRoot;
    // 새 뿌리는 활성 상태와 소스를 보지 않는다(모두 Changed로 나간다 — 4.8절 6).
    WalkArgs walk;
    walk.path = Span<const StateTreeStateHandle>(path, depth);
    if (sameRoot) {
        walk.active = args.active;
        walk.source = args.active.Left(args.sourceCount);
    }

    bool selected = SelectWalk(args, walk, out);

    // 4.8절 4: fallback(UE 6858–6885).
    if (!selected && args.fallback == StateTreeSelectionFallback::NextSelectableSibling &&
        depth >= 2 && sameRoot) {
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

    out.newRoot = !state_.hasFrame || out.rootState != state_.frame.rootState;
    return true;
}

bool StateTreeExecutionCore::SelectWalk(const SelectArgs& args, const WalkArgs& walk,
                                        StateTreeSelectionResult& out) noexcept {
    const StateTreeStateHandle next = walk.path[0];
    const StateTreeCompactState& state = StateOf(next);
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
    const usize parametersMark = selectedParameters_.Size();

    // 4.8절 3 소스 공통 조상(UE SelectStateFromSourceInternal — 선택 규칙 Default 고정, SRD23).
    if (!walk.source.IsEmpty() && walk.path.Size() > 1 && next == walk.source[0].state) {
        const bool completed = StateTasksStatus(next).IsCompleted();
        const bool isTransitionSource = walk.source.Size() == 1;
        if (!(isTransitionSource && completed)) {
            const StateTreeActiveState common = walk.source[0];
            if (!out.states.Push(common)) {
                return false;
            }

            WalkArgs inner;
            inner.path = walk.path.Mid(1);
            inner.active = walk.active.Mid(1);
            inner.source = walk.source.Mid(1);
            bool selected = SelectWalk(args, inner, out);
            // CompletedStateBeforeTransitionSourceFailsTransition: 소스 앞의 완료된 상태가 선택에
            // 그대로 남으면 실패다(TryFollowTransitions가 그 상태를 빼면 성공).
            if (selected && completed) {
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
                StateTreeRestoreSelection(out, mark);
                TruncateSelectedParameters(parametersMark);
            }

            return selected;
        }
    }

    // 4.8절 3 보통 길.
    const bool isTarget = walk.path.Size() <= 1;
    const bool inActive = !walk.active.IsEmpty() && walk.active[0].state == next;
    bool createNew = !inActive || StateTasksStatus(next).IsCompleted();
    if (args.reselectedCreatesNew) {
        createNew = createNew || isTarget;
    }

    const StateTreeActiveState selectedState =
        createNew ? StateTreeActiveState{next, NextStateId()} : walk.active[0];
    if (!out.states.Push(selectedState)) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) reached the maximum depth selecting '{State}'",
                   templ_.AssetName(), StateNameOf(next));
        return false;
    }

    if (isTarget && out.target.id == 0) {
        out.target = selectedState;
    }

    // 8.6절: enter condition과 자손의 매개변수가 새 값을 읽도록 먼저 복사한다(UE 7162–7203).
    if (!PrepareSelectedParameters(selectedState)) {
        StateTreeRestoreSelection(out, mark);
        TruncateSelectedParameters(parametersMark);
        return false;
    }

    if (isTarget || state.checkPrerequisitesWhenActivatingChildDirectly) {
        if (!TestConditions(next, state.enterConditionsBegin, state.enterConditionsNum)) {
            StateTreeRestoreSelection(out, mark);
            TruncateSelectedParameters(parametersMark);
            return false;
        }
    }

    WalkArgs inner;
    inner.active = createNew ? Span<const StateTreeActiveState>() : walk.active.Mid(1);
    bool selected = false;
    if (!isTarget) {
        inner.path = walk.path.Mid(1);
        selected = SelectWalk(args, inner, out);
    } else {
        switch (state.selectionBehavior) {
        case StateTreeStateSelectionBehavior::TryEnterState:
            selected = true;
            break;
        case StateTreeStateSelectionBehavior::TrySelectChildrenInOrder:
            selected = SelectChildrenInOrder(args, inner, next, out);
            break;
        case StateTreeStateSelectionBehavior::TryFollowTransitions:
            selected = SelectFollowTransitions(next, out);
            break;
        default:
            // 다른 선택 방식은 컴파일이 막는다(SRD18).
            selected = false;
            break;
        }
    }

    if (!selected) {
        StateTreeRestoreSelection(out, mark);
        TruncateSelectedParameters(parametersMark);
    }

    return selected;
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
        const StateTreeStateHandle childHandle{static_cast<uint16>(child)};
        WalkArgs childWalk;
        childWalk.path = Span<const StateTreeStateHandle>(&childHandle, 1);
        childWalk.active = next.active;
        if (SelectWalk(args, childWalk, out)) {
            return true;
        }
    }

    return false;
}

bool StateTreeExecutionCore::SelectFollowTransitions(StateTreeStateHandle state,
                                                     StateTreeSelectionResult& out) noexcept {
    // 사슬이 가득이면 이 상태를 펼치지 않는다(SRD33).
    if (followDepth_ == StateTreeMaxFollowDepth) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) follow transitions from '{State}' are nested deeper "
                     "than {Limit}.",
                     templ_.AssetName(), StateNameOf(state), StateTreeMaxFollowDepth);
        return false;
    }

    followChain_[followDepth_++] = state;
    const StateTreeCompactState& compact = StateOf(state);
    const Span<const StateTreeCompactTransition> transitions = templ_.Transitions();
    StateTreeTransitionPriority chosen = StateTreeTransitionPriority::None;
    bool selected = false;
    for (uint32 offset = 0; offset < compact.transitionsNum; ++offset) {
        const StateTreeCompactTransition& transition =
            transitions[static_cast<uint32>(compact.transitionsBegin) + offset];
        if (!transition.transitionEnabled || transition.priority <= chosen ||
            StateTreeTriggerHasAny(transition.trigger,
                                   StateTreeTransitionTrigger::OnStateCompleted) ||
            !transition.state.IsValid() || transition.state.IsCompletionState()) {
            continue;
        }

        // 선택 반복 막기(UE: 이미 선택에 있는 대상, Rocks: 펼치는 사슬의 상태도 — SRD33).
        bool loop = false;
        for (uint32 index = 0; index < out.states.Num(); ++index) {
            if (out.states[index].state == transition.state) {
                loop = true;
                break;
            }
        }

        for (uint32 index = 0; !loop && index < followDepth_; ++index) {
            loop = followChain_[index] == transition.state;
        }

        if (loop) {
            char storage[StateTreeSelectPathTextBytes];
            FixedStringBuilder prior{Span<char>(storage)};
            AppendPath(prior, out.states.View());
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) loop detected when trying to select state "
                         "'{Target}' from '{State}'. Prior states: {Path}.",
                         templ_.AssetName(), StateNameOf(transition.state), StateNameOf(state),
                         prior.View());
            continue;
        }

        if (!TestConditions(state, transition.conditionsBegin, transition.conditionsNum)) {
            continue;
        }

        // 지금 선택을 활성으로 보고 마지막 선택 상태를 소스로 다시 고른다(UE SelectState).
        const StateTreeSelectionResult copy = out;
        SelectArgs followArgs;
        followArgs.active = copy.states.View();
        followArgs.activeRoot = copy.rootState;
        followArgs.sourceCount = copy.states.Num();
        followArgs.target = transition.state;
        followArgs.fallback = transition.fallback;
        followArgs.reselectedCreatesNew = transition.changeTypeTargetStateRule ==
                                          StateTreeTransitionChangeTypeRules::ForceChanged;
        StateTreeSelectionResult followed;
        if (SelectState(followArgs, followed)) {
            // 대상은 바깥 걷기가 정한 것(follow 상태 자신)을 둔다(UE TargetState는 한 번만).
            const StateTreeActiveState target = copy.target;
            out = followed;
            out.target = target.id != 0 ? target : followed.target;
            chosen = transition.priority;
            selected = true;
        } else {
            out = copy;
        }
    }

    --followDepth_;
    return selected;
}

} // namespace rocks
