#include "StateTreeActiveCoreScope.h"
#include "StateTreeExecutionCore.h"

#include <Core/Move.h>
#include <StateTree/Execution/StateTreeTickScheduler.h>
#include <StateTree/Execution/StateTreeWeakExecutionContext.h>
#include <StateTree/Runtime/StateTreeRuntimeTask.h>

// 약한 실행 문맥이다(UE FStateTreeWeakExecutionContext — Docs/Design/StateTree 9.13절).
namespace rocks {

StateTreeInstanceData::ExternalRunScope::ExternalRunScope(StateTreeInstanceData& data) noexcept
    : data_(data) {
    for (StateTreeInstanceData* at = &data_; at != nullptr; at = at->host_) {
        ++at->externalRuns_;
        if (at->state_.phase == StateTreeUpdatePhase::Unset) {
            at->state_.phase = StateTreeUpdatePhase::External;
        }
    }
}

StateTreeInstanceData::ExternalRunScope::~ExternalRunScope() noexcept {
    StateTreeInstanceData* root = &data_;
    for (StateTreeInstanceData* at = &data_; at != nullptr; at = at->host_) {
        --at->externalRuns_;
        if (at->externalRuns_ == 0 && at->state_.phase == StateTreeUpdatePhase::External) {
            at->state_.phase = StateTreeUpdatePhase::Unset;
        }

        root = at;
    }

    // 받는 쪽이 data를 없앨 수 있으므로 마지막에 부른다.
    if (root->state_.phase == StateTreeUpdatePhase::Unset && root->tickScheduler_ != nullptr) {
        root->tickScheduler_->OnExternalRunFinished();
    }
}

StateTreeWeakExecutionContext StateTreeExecutionContext::MakeWeakExecutionContext() const noexcept {
    StateTreeWeakExecutionContext weak;
    if (data_.anchor_.Get() == nullptr) {
        return weak;
    }

    if (currentNode_ != nullptr) {
        const StateTreeExecutionCore* const core = CallbackCore();
        weak.stateId_ = core != nullptr ? core->CurrentStateId() : 0;
        // 실행 id가 없는 상태의 노드는 나중에도 찾을 수 없으므로 무효인 채로 둔다.
        if (currentState_.IsValid() && weak.stateId_ == 0) {
            return weak;
        }

        weak.executionId_ = data_.executionId_;
        weak.treeId_ = core != nullptr ? core->CurrentTreeId() : 0;
        weak.node_ = StateTreeIndex16{currentNode_->NodeIndex()};
    }

    weak.anchor_ = data_.anchor_;
    weak.tags_ = tags_;
    weak.objects_ = objects_;
    return weak;
}

bool StateTreeWeakExecutionContext::IsValid() const noexcept {
    const SharedPtr<StateTreeInstanceAnchor> anchor = anchor_.Lock();
    return anchor.Get() != nullptr && IsNodeActive(*anchor->data);
}

bool StateTreeWeakExecutionContext::IsNodeActive(const StateTreeInstanceData& data) const noexcept {
    if (!node_.IsValid()) {
        return true;
    }

    const StateTreeExecutionState& state = data.ExecutionState();
    if (!state.hasFrame || data.executionId_ != executionId_) {
        return false;
    }

    const StateTreeInstanceTree* const tree = data.FindTree(treeId_);
    if (tree == nullptr) {
        return false;
    }

    const StateTreeActiveStates& active = state.activeStates;
    const uint32 activeIndex = stateId_ != 0 ? active.IndexOfReverse(stateId_) : 0;
    if (stateId_ != 0 && activeIndex == active.Num()) {
        return false;
    }

    // condition·consideration은 들어가기를 받지 않는다.
    if (StateTreeIsEvaluationNode(tree->templ->Node(node_.value).Kind())) {
        return true;
    }

    const StateTreeIndex16 entered = stateId_ != 0
                                         ? data.frames_[active.FrameOf(activeIndex)].activeNodeIndex
                                         : tree->activeNodeIndex;
    return entered.IsValid() && node_.value <= entered.value;
}

bool StateTreeWeakExecutionContext::RunTarget(RunFunction function, void* target) const noexcept {
    // 부르는 동안 이 문맥 자신이 사라져도(그것을 쥔 콜백이 풀려도) 되게 필요한 것을 먼저 꺼낸다.
    const SharedPtr<StateTreeInstanceAnchor> anchor = anchor_.Lock();
    if (anchor.Get() == nullptr || !IsNodeActive(*anchor->data)) {
        return false;
    }

    StateTreeInstanceData& data = *anchor->data;
    StateTreeExecutionContext context(data, tags_);
    context.lent_ = true;
    context.objects_ = objects_;
    if (node_.IsValid()) {
        context.currentNode_ = &data.FindTree(treeId_)->templ->Node(node_.value);
        context.afterEvaluation_ = true;
        if (stateId_ != 0) {
            const StateTreeActiveStates& active = data.ExecutionState().activeStates;
            context.currentState_ = active[active.IndexOfReverse(stateId_)].state;
        }
    }

    StateTreeExecutionCore core(context);
    if (node_.IsValid()) {
        core.UseTree(treeId_);
    }

    // 부르는 동안 노드의 콜백이 돌 수 있다(BroadcastDelegate).
    if (!core.CheckOpenTrees()) {
        return false;
    }

    const StateTreeActiveCoreScope coreScope(context.core_, core);
    const StateTreeInstanceData::ExternalRunScope phase(data);
    function(context, target);
    return true;
}

bool StateTreeWeakExecutionContext::SendEvent(tags::Tag tag, InstancedStruct<> payload,
                                              Name origin) const noexcept {
    bool sent = false;
    Run([&](StateTreeExecutionContext& context) noexcept {
        sent = context.SendEvent(tag, Move(payload), origin);
    });
    return sent;
}

bool StateTreeWeakExecutionContext::RequestTransition(
    StateTreeStateHandle target, StateTreeTransitionPriority priority,
    StateTreeSelectionFallback fallback) const noexcept {
    return Run([&](StateTreeExecutionContext& context) noexcept {
        context.RequestTransition(target, priority, fallback);
    });
}

bool StateTreeWeakExecutionContext::BroadcastDelegate(
    const StateTreeDelegateDispatcher& dispatcher) const noexcept {
    return node_.IsValid() && Run([&](StateTreeExecutionContext& context) noexcept {
               context.BroadcastDelegate(dispatcher);
           });
}

bool StateTreeWeakExecutionContext::UnbindDelegate(
    const StateTreeDelegateListener& listener) const noexcept {
    return Run(
        [&](StateTreeExecutionContext& context) noexcept { context.UnbindDelegate(listener); });
}

bool StateTreeWeakExecutionContext::UpdateScheduledTickRequest(
    StateTreeScheduledTickHandle handle, StateTreeScheduledTick tick) const noexcept {
    bool updated = false;
    Run([&](StateTreeExecutionContext& context) noexcept {
        updated = context.UpdateScheduledTickRequest(handle, tick);
    });
    return updated;
}

bool StateTreeWeakExecutionContext::FinishTask(StateTreeFinishTaskType type) const noexcept {
    bool finished = false;
    Run([&](StateTreeExecutionContext& context) noexcept {
        const StateTreeRuntimeNode* const node = context.CurrentNode();
        if (node != nullptr && node->Kind() == StateTreeNodeKind::Task) {
            context.FinishTask(static_cast<const StateTreeRuntimeTask&>(*node), type);
            finished = true;
        }
    });
    return finished;
}

Result<void>
StateTreeWeakExecutionContext::BindDelegate(const StateTreeDelegateListener& listener,
                                            StateTreeDelegateCallback callback) const noexcept {
    Result<void> bound = Result<void>::Failure(ErrorCode::NotReady);
    Run([&](StateTreeExecutionContext& context) noexcept {
        bound = context.BindDelegate(listener, Move(callback));
    });
    return bound;
}

} // namespace rocks
