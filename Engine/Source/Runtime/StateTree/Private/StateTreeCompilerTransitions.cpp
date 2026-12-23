#include "StateTreeCompilerInternal.h"
#include "StateTreeLog.h"

#include <StateTree/Runtime/StateTreeRuntimeCondition.h>
#include <StateTree/StateTreeCondition.generated.h>
#include <StateTree/StateTreeTransition.generated.h>

// StateTree 컴파일의 enter condition·전환·condition 식이다(UE CreateStateTransitions·
// CreateStateEnterConditions·ResolveTransitionStateAndFallback·CreateConditions —
// Docs/Design/StateTree 3.7절 5·6).
namespace rocks {

namespace {

// template 전환 번호 상한이다(16 bit — 0xFFFF는 무효 번호).
constexpr usize StateTreeMaxTransitions = StateTreeIndex16::InvalidValue;

constexpr StringView StateTreeUnnamedTransitionText = "(unnamed transition)";

// 완료 계열 trigger다(UE EnumHasAnyFlags(Trigger, OnStateCompleted)).
bool StateTreeIsCompletionTrigger(StateTreeTransitionTrigger trigger) noexcept {
    return StateTreeTriggerHasAny(trigger, StateTreeTransitionTrigger::OnStateCompleted);
}

} // namespace

Result<void> StateTreeCompiler::CreateStateTransitions() noexcept {
    // 전환이 뒤 상태의 필요 event와 견주므로 모든 상태의 서술을 먼저 만든다.
    auto events = CreateStateEvents();
    if (!events) {
        return events;
    }

    for (usize index = 0; index < stateBuilds_.Size(); ++index) {
        const uint16 stateIndex = static_cast<uint16>(index);
        const StateBuild& build = stateBuilds_[index];
        const StateTreeState& state = *build.source.object;
        const DiagnosticPlace where{stateIndex, ObjectHandle{}};

        uint16 enterBegin = 0;
        uint8 enterCount = 0;
        auto enter = CreateConditions(stateIndex, state.enterConditions.View(), where, enterBegin,
                                      enterCount);
        if (!enter) {
            return Result<void>::Failure(enter.Error());
        }

        StateTreeCompactState& compact = template_->states_[index];
        compact.enterConditionsBegin = enterBegin;
        compact.enterConditionsNum = enterCount;
        // UE 1458–1470: enter condition 중 상태 변화 event를 받는 것이 있다.
        compact.hasStateChangeConditions = enter.Value();

        compact.transitionsBegin = static_cast<uint16>(template_->transitions_.Size());
        usize transitionCount = 0;
        for (const ObjectHandle handle : state.transitions.View()) {
            if (handle.IsNull()) {
                Log::Warning(LogStateTree,
                             "State Tree ({Asset}) state ({State}) has a missing transition",
                             AssetName(), StateLabel(stateIndex).View());
                continue;
            }

            if (transitionCount == MaxListItems) {
                Log::Error(LogStateTree,
                           "State Tree ({Asset}) {Where} has more than {Limit} "
                           "transitions",
                           AssetName(), WhereText(where).View(), MaxListItems);
                Fail(ErrorCode::CapacityExceeded);
                break;
            }

            auto created = CreateTransition(stateIndex, handle);
            if (!created) {
                return created;
            }

            transitionCount = template_->transitions_.Size() - compact.transitionsBegin;
        }

        template_->states_[index].transitionsNum = static_cast<uint8>(transitionCount);
    }

    return EndStage();
}

Result<void> StateTreeCompiler::CreateTransition(uint16 stateIndex, ObjectHandle handle) noexcept {
    // 전환 객체 하나가 두 자리에 놓이면 Error다(UE는 struct 값이라 생기지 않는다 — SRD20).
    auto used = usedObjects_.Add(handle);
    if (!used) {
        return Result<void>::Failure(used.Error());
    }

    if (used.Value() == InsertOutcome::AlreadyPresent) {
        Log::Error(LogStateTree, "State Tree ({Asset}) transition ({Transition}) is used twice",
                   AssetName(), ObjectLabel(handle, StateTreeUnnamedTransitionText).View());
        Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    // 전환 번호가 넘치면 이어 갈 번호가 없으므로 바로 멈춘다.
    const usize index = template_->transitions_.Size();
    if (index >= StateTreeMaxTransitions) {
        Log::Error(LogStateTree, "State Tree ({Asset}) has more than {Limit} transitions",
                   AssetName(), StateTreeMaxTransitions);
        Fail(ErrorCode::CapacityExceeded);
        return EndStage();
    }

    auto opened = Open<StateTreeTransition>(handle);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    const StateTreeTransition& transition = *opened.Value().object;
    const DiagnosticPlace where{stateIndex, handle};
    CheckTransitionSupported(transition, where);

    StateTreeCompactTransition compact;
    compact.trigger = transition.trigger;
    compact.priority = transition.priority;
    compact.changeTypeTargetStateRule = transition.reactivateTargetState;
    compact.transitionEnabled = transition.transitionEnabled;
    // 완료 계열은 지연을 쓰지 않으므로 값을 보지 않는다(UE는 옮긴 뒤 지운다).
    if (transition.delayTransition && !StateTreeIsCompletionTrigger(transition.trigger)) {
        SetTransitionDelay(transition, where, compact);
    }

    // UE는 완료 계열의 지연을 지우기 전에, 값이 0이어도 bDelayTransition만 보고 알린다.
    if (transition.delayTransition && template_->states_[stateIndex].selectionBehavior ==
                                          StateTreeStateSelectionBehavior::TryFollowTransitions) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) {Where}: Transition to '{Target}' with delay will be "
                     "ignored during state selection.",
                     AssetName(), WhereText(where).View(), TargetLabel(transition.state).View());
    }

    if (StateTreeIsCompletionTrigger(transition.trigger)) {
        compact.priority = StateTreeTransitionPriority::None;
        if (transition.state.linkType == StateTreeTransitionType::None) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Where}: State completion transition to '{Target}' "
                       "must have transition to valid state, 'None' not accepted.",
                       AssetName(), WhereText(where).View(), TargetLabel(transition.state).View());
            Fail(ErrorCode::InvalidArgument);
        }
    }

    // 풀지 못했으면 컴파일이 이미 실패했다. 나머지 진단을 위해 이어 간다.
    if (const auto target = ResolveLink(stateIndex, transition.state, where)) {
        compact.state = target.Value().state;
        compact.fallback = target.Value().fallback;
    }

    if (transition.trigger == StateTreeTransitionTrigger::OnEvent) {
        auto event = CreateTransitionEvent(transition, where, compact);
        if (!event) {
            return event;
        }
    }

    // 상태 마커는 켜진 전환만 모은다(UE 1737–1742).
    if (transition.transitionEnabled) {
        StateTreeCompactState& state = template_->states_[stateIndex];
        const StateTreeTransitionTrigger trigger = transition.trigger;
        state.hasTickTriggerTransitions |=
            StateTreeTriggerHasAny(trigger, StateTreeTransitionTrigger::OnTick);
        state.hasCompletedTriggerTransitions |=
            StateTreeTriggerHasAny(trigger, StateTreeTransitionTrigger::OnStateCompleted);
        state.hasSucceededTriggerTransitions |=
            StateTreeTriggerHasAny(trigger, StateTreeTransitionTrigger::OnStateSucceeded);
        state.hasFailedTriggerTransitions |=
            StateTreeTriggerHasAny(trigger, StateTreeTransitionTrigger::OnStateFailed);
        state.hasEventTriggerTransitions |=
            StateTreeTriggerHasAny(trigger, StateTreeTransitionTrigger::OnEvent);
        // 듣는 dispatcher는 binding 컴파일이 정한다(9.12절).
        if (trigger == StateTreeTransitionTrigger::OnDelegate) {
            state.hasDelegateTriggerTransitions = true;
            ++template_->delegateTransitionCount_;
        }
    }

    auto pushed = template_->transitions_.TryPushBack(compact);
    if (!pushed) {
        return pushed;
    }

    auto pushedHandle = transitionHandles_.TryPushBack(handle);
    if (!pushedHandle) {
        return pushedHandle;
    }

    auto pushedId = template_->transitionIds_.TryPushBack(
        StateTreeTemplate::IdEntry{transition.id, static_cast<uint16>(index)});
    if (!pushedId) {
        return pushedId;
    }

    // 전환 condition은 압축 전환 뒤에 노드 배열에 붙는다(UE 순서).
    uint16 conditionsBegin = 0;
    uint8 conditionsCount = 0;
    auto conditions = CreateConditions(stateIndex, transition.conditions.View(), where,
                                       conditionsBegin, conditionsCount);
    if (!conditions) {
        return Result<void>::Failure(conditions.Error());
    }

    template_->transitions_[index].conditionsBegin = conditionsBegin;
    template_->transitions_[index].conditionsNum = conditionsCount;
    return Result<void>::Success();
}

// 받지 않는 trigger다(3.5절 — SRD18).
void StateTreeCompiler::CheckTransitionSupported(const StateTreeTransition& transition,
                                                 const DiagnosticPlace& where) noexcept {
    // 섞인 trigger는 어느 쪽 규칙으로 판정할지 정해지지 않는다(UE 편집기는 하나만 고르게 한다).
    if (StateTreeTriggerHasAny(transition.trigger, StateTreeTransitionTrigger::OnEvent) &&
        transition.trigger != StateTreeTransitionTrigger::OnEvent) {
        ReportUnsupported(WhereText(where).View(), "trigger OnEvent combined with another trigger");
    }

    if (StateTreeTriggerHasAny(transition.trigger, StateTreeTransitionTrigger::OnDelegate) &&
        transition.trigger != StateTreeTransitionTrigger::OnDelegate) {
        ReportUnsupported(WhereText(where).View(),
                          "trigger OnDelegate combined with another trigger");
    }
}

void StateTreeCompiler::SetTransitionDelay(const StateTreeTransition& transition,
                                           const DiagnosticPlace& where,
                                           StateTreeCompactTransition& compact) noexcept {
    // UE는 담을 수 있는 범위로 말없이 자른다(SRD65).
    if (!StateTreeRandomDuration::CanHold(transition.delayDuration) ||
        !StateTreeRandomDuration::CanHold(transition.delayRandomVariance)) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Where}: transition delay must be between 0 and 655.35 "
                   "seconds",
                   AssetName(), WhereText(where).View());
        Fail(ErrorCode::InvalidArgument);
        return;
    }

    compact.delay.Set(transition.delayDuration, transition.delayRandomVariance);
}

Result<bool> StateTreeCompiler::CreateConditions(uint16 stateIndex,
                                                 Span<const ObjectHandle> conditions,
                                                 const DiagnosticPlace& where, uint16& begin,
                                                 uint8& count) noexcept {
    begin = static_cast<uint16>(template_->nodes_.Size());
    count = 0;
    if (conditions.Size() > MaxListItems) {
        Log::Error(LogStateTree, "State Tree ({Asset}) {Where} has more than {Limit} conditions",
                   AssetName(), WhereText(where).View(), MaxListItems);
        Fail(ErrorCode::CapacityExceeded);
        return Result<bool>::Success(false);
    }

    bool hasStateChangeConditions = false;
    ExpressionIndents indents;
    for (usize at = 0; at < conditions.Size(); ++at) {
        const ObjectHandle handle = conditions[at];
        // 건너뛰면 식의 들여쓰기가 다시 계산돼 뜻이 바뀐다 — Error다(SRD20).
        if (handle.IsNull()) {
            Log::Error(LogStateTree, "State Tree ({Asset}) state ({State}) has a missing condition",
                       AssetName(), StateLabel(stateIndex).View());
            Fail(ErrorCode::InvalidArgument);
            continue;
        }

        auto opened = Open<StateTreeCondition>(handle);
        if (!opened) {
            return Result<bool>::Failure(opened.Error());
        }

        const StateTreeCondition& condition = *opened.Value().object;
        const bool first = at == 0;
        const StateTreeExpressionOperand operand =
            first ? StateTreeExpressionOperand::Copy : condition.expressionOperand;
        const StateTreeDataHandle slot{StateTreeDataSourceType::EvaluationScopeInstanceData,
                                       evaluationSlotCount_, StateTreeStateHandle::Invalid()};
        nodeRole_ =
            where.transition.IsNull() ? NodeRole::EnterCondition : NodeRole::TransitionCondition;
        nodeState_ = stateIndex;
        auto created = CreateNode(handle, condition, StateTreeNodeKind::Condition, slot);
        if (!created) {
            return Result<bool>::Failure(created.Error());
        }

        if (created.Value() == nullptr) {
            continue;
        }

        auto* runtime = static_cast<StateTreeRuntimeCondition*>(created.Value());
        // Copy는 컴파일이 첫 항에만 쓴다. Multiply는 consideration 전용이다(SRD20).
        if (operand == StateTreeExpressionOperand::Copy && !first) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) condition ({Node}) uses the Copy operand", AssetName(),
                       NodeNameView(runtime->nodeIndex_));
            Fail(ErrorCode::InvalidArgument);
        } else if (operand == StateTreeExpressionOperand::Multiply) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) condition ({Node}) uses the Multiply operand",
                       AssetName(), NodeNameView(runtime->nodeIndex_));
            Fail(ErrorCode::InvalidArgument);
        }

        // condition instance는 평가하는 동안만 산다 — 번호는 평가 범위 자리 수다(SRD19).
        if (runtime->instanceDataHandle_.IsValid()) {
            ++evaluationSlotCount_;
        }

        runtime->operand_ = operand;
        runtime->evaluationMode_ = condition.evaluationMode;
        indents.Add(runtime->deltaIndent_,
                    ExpressionIndents::Clamp(first, condition.expressionIndent));
        hasStateChangeConditions |= runtime->ShouldCallStateChangeEvents();
    }

    indents.Close();
    count = static_cast<uint8>(template_->nodes_.Size() - begin);
    return Result<bool>::Success(hasStateChangeConditions);
}

Result<StateTreeStateTarget> StateTreeCompiler::ResolveLink(uint16 stateIndex,
                                                            const StateTreeStateLink& link,
                                                            const DiagnosticPlace& where) noexcept {
    const bool global = stateIndex == NoEditorParent;
    const uint16 editorParent = global ? NoEditorParent : stateBuilds_[stateIndex].editorParent;
    const auto fail = [this]() noexcept {
        Fail(ErrorCode::InvalidArgument);
        return Result<StateTreeStateTarget>::Failure(ErrorCode::InvalidArgument);
    };
    StateTreeStateHandle target = StateTreeStateHandle::Invalid();
    switch (link.linkType) {
    case StateTreeTransitionType::None:
        break;
    case StateTreeTransitionType::Succeeded:
        target = StateTreeStateHandle::Succeeded();
        break;
    case StateTreeTransitionType::Failed:
        target = StateTreeStateHandle::Failed();
        break;
    case StateTreeTransitionType::GotoState: {
        const StateTreeStateHandle found =
            link.id == Guid{} ? StateTreeStateHandle::Invalid() : template_->FindState(link.id);
        if (!found.IsValid()) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Where}: Failed to resolve transition to state "
                       "'{Target}'.",
                       AssetName(), WhereText(where).View(), TargetLabel(link).View());
            return fail();
        }

        if (!global && EditorRoot(found.index) != EditorRoot(stateIndex)) {
            Log::Warning(LogStateTree,
                         "State Tree ({Asset}) {Where}: Target state '{Target}' is in different "
                         "subtree. Verify that this is intentional.",
                         AssetName(), WhereText(where).View(), TargetLabel(link).View());
        }

        if (template_->states_[found.index].selectionBehavior ==
            StateTreeStateSelectionBehavior::None) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Where}: The target State '{Target}' is not "
                       "selectable, it's selection behavior is set to None.",
                       AssetName(), WhereText(where).View(), TargetLabel(link).View());
            return fail();
        }

        target = found;
        break;
    }

    case StateTreeTransitionType::Parent:
        if (editorParent == NoEditorParent) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Where}: Failed to resolve transition, there's no "
                       "selectable parent state.",
                       AssetName(), WhereText(where).View());
            return fail();
        }

        target = StateTreeStateHandle{editorParent};
        break;
    case StateTreeTransitionType::NextState:
    case StateTreeTransitionType::NextSelectableState: {
        const uint16 next = global ? NoEditorParent : NextSelectableSibling(stateIndex);
        if (next == NoEditorParent) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Where}: Failed to resolve transition, there's no "
                       "selectable next state.",
                       AssetName(), WhereText(where).View());
            return fail();
        }

        target = StateTreeStateHandle{next};
        break;
    }

    case StateTreeTransitionType::NextParent:
    case StateTreeTransitionType::NextSelectableParent: {
        const uint16 next =
            editorParent == NoEditorParent ? NoEditorParent : NextSelectableSibling(editorParent);
        if (next == NoEditorParent) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Where}: Failed to resolve transition, there's no "
                       "selectable next state for the parent state.",
                       AssetName(), WhereText(where).View());
            return fail();
        }

        target = StateTreeStateHandle{next};
        break;
    }
    }

    // 막지는 않는다(UE :1680). 활성 frame의 뿌리가 아니면 그 Subtree가 새 첫 frame이 된다.
    if (target.IsValid() && !target.IsCompletionState() &&
        template_->states_[target.index].type == StateTreeStateType::Subtree) {
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) {Where}: Transitioning directly to a Subtree State "
                     "'{Target}' is not recommended, as it may have unexpected results. Subtree "
                     "States should be used with Linked States instead.",
                     AssetName(), WhereText(where).View(), StateLabel(target.index).View());
    }

    StateTreeStateTarget result;
    result.state = target;
    result.fallback = link.linkType == StateTreeTransitionType::NextSelectableState ||
                              link.linkType == StateTreeTransitionType::NextSelectableParent
                          ? StateTreeSelectionFallback::NextSelectableSibling
                          : StateTreeSelectionFallback::None;
    return Result<StateTreeStateTarget>::Success(result);
}

Result<StateTreeStateTarget>
StateTreeBuildContext::ResolveStateLink(const StateTreeStateLink& link) const noexcept {
    if (node_ == nullptr) {
        return Result<StateTreeStateTarget>::Failure(ErrorCode::NotReady);
    }

    const uint16 state = compiler_->nodeState_;
    return compiler_->ResolveLink(state, link, {state, {}, nodeName_});
}

// 편집 부모의 자식 중 자기 뒤에서 켜져 있고 선택 방식이 None이 아닌 첫 형제다(UE
// UStateTreeState::GetNextSelectableSiblingState — 빈 자식 참조는 건너뛴다). 없으면 NoEditorParent.
uint16 StateTreeCompiler::NextSelectableSibling(uint16 stateIndex) const noexcept {
    const StateBuild& build = stateBuilds_[stateIndex];
    if (build.editorParent == NoEditorParent) {
        return NoEditorParent;
    }

    const Span<const ObjectHandle> siblings =
        stateBuilds_[build.editorParent].source.object->children.View();
    bool after = false;
    for (const ObjectHandle sibling : siblings) {
        if (!after) {
            after = sibling == build.handle;
            continue;
        }

        if (sibling.IsNull()) {
            continue;
        }

        const uint16* index = stateIndices_.Find(sibling);
        if (index == nullptr) {
            continue;
        }

        const StateTreeCompactState& state = template_->states_[*index];
        if (state.enabled && state.selectionBehavior != StateTreeStateSelectionBehavior::None) {
            return *index;
        }
    }

    return NoEditorParent;
}

// 편집 위계의 맨 위 상태다(UE GetRootState — 다른 subtree 판정).
uint16 StateTreeCompiler::EditorRoot(uint16 stateIndex) const noexcept {
    uint16 index = stateIndex;
    while (stateBuilds_[index].editorParent != NoEditorParent) {
        index = stateBuilds_[index].editorParent;
    }

    return index;
}

} // namespace rocks
