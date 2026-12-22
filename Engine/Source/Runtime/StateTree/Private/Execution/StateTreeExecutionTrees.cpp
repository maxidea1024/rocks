#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <StateTree/Execution/StateTreeExecutionTypes.h>
#include <StateTree/StateTreeCompactParameters.h>

// 다른 에셋을 부르는 상태와 그 실행 tree다(UE SelectStateInternal_LinkedAsset·
// StartTemporaryEvaluatorsAndGlobalTasks·StopTemporaryEvaluatorsAndGlobalTasks — Docs/Design/
// StateTree 10.10절).
namespace rocks {

namespace {

// 부른 에셋이 첫 tree의 문맥 data를 그대로 읽을 수 있는지다. 번호로 읽으므로 순서까지 같아야 한다.
bool StateTreeSharesContextData(const StateTreeTemplate& root,
                                const StateTreeTemplate& linked) noexcept {
    const Span<const StateTreeDataDesc> descs = root.ContextDataDescs();
    const Span<const StateTreeDataDesc> linkedDescs = linked.ContextDataDescs();
    bool same = root.SchemaType() == linked.SchemaType() && descs.Size() == linkedDescs.Size();
    for (usize index = 0; same && index < descs.Size(); ++index) {
        same = descs[index].type == linkedDescs[index].type &&
               descs[index].name == linkedDescs[index].name &&
               descs[index].requirement == linkedDescs[index].requirement;
    }

    return same;
}

} // namespace

bool StateTreeExecutionCore::SelectLinkedAsset(const SelectArgs& args, const WalkArgs& next,
                                               StateTreeStateHandle linked,
                                               StateTreeSelectionResult& out) noexcept {
    WalkArgs walk = next;
    uint32 tree = 0;
    if (walk.active.IsEmpty()) {
        if (!OpenLinkedTree(linked, out, tree)) {
            return false;
        }
    } else {
        tree = args.active.TreeOf(args.active.IndexOfReverse(walk.active[0].id));
        SharedPtr<const StateTreeTemplate> completed;
        {
            const TreeScope scope(*this, tree);
            if (GlobalTasksStatus().IsCompleted() &&
                StateTreeHasRule(
                    templ_->StateSelectionRules(),
                    StateTreeStateSelectionRules::CompletedTransitionStatesCreateNewStates)) {
                completed = tree_->templ;
            }
        }

        // 연결 상태가 그대로 남으므로 에셋과 매개변수도 그대로다.
        if (completed.Get() != nullptr) {
            if (!OpenTreeOf(linked, out, completed, tree)) {
                return false;
            }

            walk.active = Span<const StateTreeActiveState>();
        }
    }

    // 넣은 frame과 연 tree는 실패하면 부른 쪽(SelectWalk)이 되돌린다.
    const TreeScope scope(*this, tree);
    const StateTreeStateHandle root = templ_->Frames()[0].rootState;
    if (!out.states.PushFrame(root, tree)) {
        platform::Fatal("StateTree selection has too many frames");
    }

    // 부른 에셋의 규칙으로 고른다(UE SelectStateInternal_LinkedAsset).
    SelectArgs inner = args;
    inner.rules = templ_->StateSelectionRules();
    return SelectChild(inner, walk, root, out);
}

bool StateTreeExecutionCore::OpenLinkedTree(StateTreeStateHandle linked,
                                            const StateTreeSelectionResult& out,
                                            uint32& tree) noexcept {
    // 고르는 동안 쓰는 쪽이 표를 바꿔도 되므로 template을 쥔다. item은 노드나 수집기를 부르기
    // 전까지만 쓴다.
    const StateTreeActiveState selected = out.states.Last();
    SharedPtr<const StateTreeTemplate> templ;
    StateTreeLinkedOverrideEntry* item = nullptr;
    if (!FindLinkedAsset(linked, templ, item) || !CanEnterLinkedAsset(linked, *templ, out) ||
        (item != nullptr && !UseOverrideParameters(selected, *item, templ)) ||
        !ParametersMatch(selected, *templ)) {
        return false;
    }

    return OpenTreeOf(linked, out, templ, tree);
}

bool StateTreeExecutionCore::OpenTreeOf(StateTreeStateHandle linked,
                                        const StateTreeSelectionResult& out,
                                        const SharedPtr<const StateTreeTemplate>& templ,
                                        uint32& tree) noexcept {
    // 수집기가 전환을 요청해도 고르는 도중에 다른 선택을 시작하지 않는다.
    bool collected = false;
    {
        const AllowDirectTransitionsScope direct{allowDirectTransitions_, allowDirectTransitions_};
        allowDirectTransitions_ = false;
        collected = CollectExternalData(templ);
    }

    if (!collected) {
        Log::Debug(LogStateTree,
                   "State Tree ({Asset}) state '{State}' can't enter linked asset '{Target}': its "
                   "external data is not available",
                   templ_->AssetName(), StateNameOf(linked), templ->AssetName());
        return false;
    }

    auto opened = data_.OpenTree(templ);
    if (!opened) {
        FailLinkedAsset(linked, *templ, opened.Error());
        return false;
    }

    opened.Value()->callerStateId = out.states.Last().id;
    opened.Value()->callerTreeId = tree_->id;
    tree = opened.Value()->id;

    // 부른 에셋의 condition이 고르는 동안 전역 노드의 값을 읽으므로 바로 시작한다. 전역 노드가 낸
    // 전환 요청은 다음 판정으로 미룬다.
    StateTreeRunStatus started = StateTreeRunStatus::Running;
    {
        const AllowDirectTransitionsScope direct{allowDirectTransitions_, allowDirectTransitions_};
        allowDirectTransitions_ = false;
        const TreeScope scope(*this, tree);
        StateTreeTransitionResult transition;
        transition.changeType = StateTreeStateChangeType::Changed;
        transition.currentRunStatus = StateTreeRunStatus::Running;
        started = StartGlobals(transition);
    }

    if (started != StateTreeRunStatus::Running) {
        Log::Debug(LogStateTree,
                   "State Tree ({Asset}) state '{State}' can't enter linked asset '{Target}': its "
                   "global tasks completed ({Status})",
                   templ_->AssetName(), StateNameOf(linked), templ->AssetName(),
                   RunStatusName(started));
        DiscardTree(tree, started);
        return false;
    }

    return true;
}

bool StateTreeExecutionCore::CanEnterLinkedAsset(
    StateTreeStateHandle linked, const StateTreeTemplate& templ,
    const StateTreeSelectionResult& out) const noexcept {
    // SRD87: 고른 경로에 같은 에셋은 한 번만 온다.
    for (const StateTreeActiveFrame& frame : out.states.Frames()) {
        if (data_.FindTree(frame.tree)->templ->Asset() == templ.Asset()) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) state '{State}' can't recursively enter linked asset "
                       "'{Target}'",
                       templ_->AssetName(), StateNameOf(linked), templ.AssetName());
            return false;
        }
    }

    if (out.states.Frames().Size() == StateTreeMaxActiveFrames) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state '{State}' can't enter linked asset '{Target}': more "
                   "than {Limit} subtrees would be active",
                   templ_->AssetName(), StateNameOf(linked), templ.AssetName(),
                   StateTreeMaxActiveFrames - 1);
        return false;
    }

    if (!StateTreeSharesContextData(*data_.Template(), templ)) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state '{State}' can't enter: linked asset '{Target}' does "
                   "not have a compatible schema",
                   templ_->AssetName(), StateNameOf(linked), templ.AssetName());
        return false;
    }

    return CheckTagDictionary(templ);
}

bool StateTreeExecutionCore::FindLinkedAsset(StateTreeStateHandle linked,
                                             SharedPtr<const StateTreeTemplate>& templ,
                                             StateTreeLinkedOverrideEntry*& item) noexcept {
    if (!FindLinkedOverride(linked, item)) {
        return false;
    }

    const StateTreeIndex16 index = StateOf(linked).linkedAssetIndex;
    ObjectHandle asset;
    if (item != nullptr) {
        asset = item->asset;
    } else if (index.IsValid()) {
        asset = templ_->LinkedAssets()[index.value];
    }

    if (asset.IsNull()) {
        Log::Trace(LogStateTree, "Ignoring state '{State}' without a linked asset",
                   StateNameOf(linked));
        return false;
    }

    const SharedPtr<const StateTreeTemplate>* const found = data_.FindLinkedTemplate(asset);
    if (found == nullptr) {
        if (data_.ReportMissingTemplate(asset)) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) state '{State}' can't enter its linked asset: no "
                       "template was added for it",
                       templ_->AssetName(), StateNameOf(linked));
        }

        return false;
    }

    templ = *found;
    return true;
}

bool StateTreeExecutionCore::FindLinkedOverride(StateTreeStateHandle linked,
                                                StateTreeLinkedOverrideEntry*& item) noexcept {
    item = nullptr;
    const StateTreeCompactState& state = StateOf(linked);
    if (data_.linkedOverrides_.IsEmpty() || state.tag.id == Guid{}) {
        return true;
    }

    if (context_.tags_ == nullptr) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) needs a tag dictionary to match linked asset overrides "
                   "({Code})",
                   templ_->AssetName(), ErrorCodeName(ErrorCode::NotReady));
        return false;
    }

    StateTreeLinkedOverrideEntry* const found =
        data_.FindLinkedOverride(state.tag, *context_.tags_);
    if (found == nullptr || state.canOverrideLinkedAsset) {
        item = found;
        return true;
    }

    // SRD92: 원래 에셋을 부른다.
    if (!found->boundStateReported) {
        found->boundStateReported = true;
        Log::Warning(LogStateTree,
                     "State Tree ({Asset}) state '{State}' can't be overridden: its parameters "
                     "have bindings",
                     templ_->AssetName(), StateNameOf(linked));
    }

    return true;
}

bool StateTreeExecutionCore::UseOverrideParameters(
    const StateTreeActiveState& selected, StateTreeLinkedOverrideEntry& item,
    const SharedPtr<const StateTreeTemplate>& templ) noexcept {
    if (auto built = data_.BuildOverrideParameters(item, templ); !built) {
        FailLinkedAsset(selected.state, *templ, built.Error());
        return false;
    }

    auto parameters = item.parameters.TryClone(data_.allocator_);
    if (!parameters) {
        FailLinkedAsset(selected.state, *templ, parameters.Error());
        return false;
    }

    // 상태의 매개변수는 그대로 두고 자리를 하나 더 넣는다. 이 후보가 실패하면 되돌려져 다음 event
    // 후보가 원래 값을 본다.
    auto made =
        templ_->InstanceTemplates()[StateOf(selected.state).parameterTemplateIndex.value].TryClone(
            data_.allocator_);
    if (!made) {
        FailLinkedAsset(selected.state, *templ, made.Error());
        return false;
    }

    static_cast<StateTreeCompactParameters*>(made.Value().Data())->parameters =
        Move(parameters.Value());
    auto added = selectedParameters_.TryPushBack(
        StateTreeSelectedParameters{selected.id, Move(made.Value())});
    if (!added) {
        FailLinkedAsset(selected.state, *templ, added.Error());
        return false;
    }

    return true;
}

bool StateTreeExecutionCore::ParametersMatch(const StateTreeActiveState& selected,
                                             const StateTreeTemplate& templ) noexcept {
    const PropertyBag* parameters = SelectedParameters(selected);
    if (parameters == nullptr) {
        // 빈 묶음은 임시 자리를 만들지 않는다(8.6절).
        const StateTreeInstanceValue& defaults =
            templ_->InstanceTemplates()[StateOf(selected.state).parameterTemplateIndex.value];
        parameters = &static_cast<const StateTreeCompactParameters*>(defaults.Data())->parameters;
    }

    // SRD89: 배치가 다르면 부른 에셋이 이 상태의 묶음을 자기 전역 매개변수로 읽을 수 없다.
    if (parameters->Layout() == templ.DefaultParameters().Layout()) {
        return true;
    }

    Log::Error(LogStateTree,
               "State Tree ({Asset}) state '{State}' parameters don't match linked asset "
               "'{Target}'. Compile the calling asset again",
               templ_->AssetName(), StateNameOf(selected.state), templ.AssetName());
    return false;
}

void StateTreeExecutionCore::FailLinkedAsset(StateTreeStateHandle linked,
                                             const StateTreeTemplate& templ,
                                             ErrorCode code) noexcept {
    // SRD26: 임시 매개변수 자리와 같은 처리다(8.6절).
    Log::Error(LogStateTree,
               "State Tree ({Asset}) state '{State}' can't enter linked asset '{Target}': {Code}",
               templ_->AssetName(), StateNameOf(linked), templ.AssetName(), ErrorCodeName(code));
    RequestStop(StateTreeRunStatus::Failed);
}

void StateTreeExecutionCore::CloseTree(uint32 id, StateTreeTransitionResult transition) noexcept {
    {
        const AllowDirectTransitionsScope direct{allowDirectTransitions_, allowDirectTransitions_};
        allowDirectTransitions_ = false;
        const TreeScope scope(*this, id);
        StopGlobals(transition);
    }

    if (CurrentTreeId() == id) {
        platform::Fatal("StateTree execution tree is closed while it is in use");
    }

    data_.RemoveTree(id);
}

void StateTreeExecutionCore::DiscardTree(uint32 id, StateTreeRunStatus status) noexcept {
    StateTreeTransitionResult transition;
    transition.targetState = StateTreeCompletionHandle(status);
    transition.currentRunStatus = status;
    transition.changeType = StateTreeStateChangeType::Changed;
    CloseTree(id, transition);
}

void StateTreeExecutionCore::CloseUnusedTrees(const StateTreeSelectionResult* selection) noexcept {
    // 첫 tree는 실행이 끝날 때까지 있다. 뒤에 연 것이 앞의 것 아래에 있으므로 뒤부터 닫는다.
    for (usize index = data_.trees_.Size(); index > 1; --index) {
        const uint32 id = data_.trees_[index - 1]->id;
        const bool used = state_.activeStates.HasTree(id) ||
                          (selection != nullptr && selection->states.HasTree(id));
        if (!used) {
            DiscardTree(id, StateTreeRunStatus::Stopped);
        }
    }
}

void StateTreeExecutionCore::LeaveTree(uint32 id, StateTreeStateHandle root,
                                       const StateTreeSelectionResult* selection,
                                       StateTreeTransitionResult transition) noexcept {
    transition.currentState = StateTreeStateHandle::Invalid();
    if (selection == nullptr || !selection->states.HasTree(id)) {
        transition.changeType = StateTreeStateChangeType::Changed;
        CloseTree(id, transition);
        return;
    }

    // 다른 맨 위 상태로 가면 전역은 계속 돈다(SRD90).
    const uint32 frame = selection->states.FirstFrameOf(id);
    if (selection->states.Frames()[frame].rootState == root) {
        const TreeScope scope(*this, id);
        SustainGlobals(transition);
    }
}

StateTreeRunStatus
StateTreeExecutionCore::RestartGlobals(StateTreeTransitionResult transition) noexcept {
    transition.currentState = StateTreeStateHandle::Invalid();
    transition.changeType = StateTreeStateChangeType::Sustained;
    const StateTreeRunStatus started = StartGlobals(transition);
    if (started == StateTreeRunStatus::Failed && tree_->callerStateId != 0) {
        // 부른 상태는 경로에서 앞이라 이미 활성이다. 이 tree의 상태는 들어가지 못하므로 바로
        // 끝낸다.
        StateTasksStatus(state_.activeStates.IndexOfReverse(tree_->callerStateId))
            .SetCompletionStatus(StateTreeTaskStatus::Failed);
    }

    return started;
}

bool StateTreeExecutionCore::HasCompletedCalledTree() noexcept {
    const StateTreeActiveStates& active = state_.activeStates;
    for (uint32 frame = 1; frame < active.Frames().Size(); ++frame) {
        if (!active.IsTreeRoot(frame)) {
            continue;
        }

        const TreeScope scope(*this, active.Frames()[frame].tree);
        if (GlobalTasksStatus().IsCompleted()) {
            return true;
        }
    }

    return false;
}

void StateTreeExecutionCore::CompleteCallers() noexcept {
    const StateTreeActiveStates& active = state_.activeStates;
    for (uint32 frame = 1; frame < active.Frames().Size(); ++frame) {
        if (!active.IsTreeRoot(frame)) {
            continue;
        }

        const TreeScope scope(*this, active.Frames()[frame].tree);
        const StateTreeTaskStatus status = GlobalTasksStatus().CompletionStatus();
        // 연결 상태의 task가 먼저 끝냈으면 그 결과를 둔다.
        StateTreeTasksCompletionStatus caller =
            StateTasksStatus(active.Frames()[frame].statesBegin - 1u);
        if (status != StateTreeTaskStatus::Running && !caller.IsCompleted()) {
            Log::Debug(LogStateTree, "Global tasks of linked asset '{Target}' completed ({Status})",
                       templ_->AssetName(), RunStatusName(StateTreeToRunStatus(status)));
            caller.SetCompletionStatus(status);
        }
    }
}

PropertyBag* StateTreeExecutionCore::TreeParameters() noexcept {
    const uint32 callerId = tree_->callerStateId;
    if (callerId == 0) {
        return &data_.globalParameters_;
    }

    if (StateTreeInstanceValue* const value = FindSelectedParameters(callerId)) {
        return &static_cast<StateTreeCompactParameters*>(value->Data())->parameters;
    }

    const StateTreeActiveStates& active = state_.activeStates;
    const uint32 caller = active.IndexOfReverse(callerId);
    if (caller == active.Num()) {
        return nullptr;
    }

    const TreeScope scope(*this, tree_->callerTreeId);
    return ActiveParameters(active[caller].state);
}

} // namespace rocks
