#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <StateTree/StateTreeCompactParameters.h>

// 상태 매개변수의 실행 자리와 복사다(UE SelectStateInternal의 매개변수 복사·TickTasks의
// bCopyParameterBindingsOnTick — Docs/Design/StateTree 8.6절).
namespace rocks {

bool StateTreeExecutionCore::PrepareSelectedParameters(
    const StateTreeActiveState& selected) noexcept {
    const StateTreeActiveStates& path = selection_->states;
    if (ParameterCaller(path, path.IndexOfReverse(selected.id)) != nullptr) {
        return true;
    }

    const StateTreeCompactState& state = StateOf(selected.state);
    PropertyBag* parameters = SelectedParameters(selected);
    if (parameters == nullptr) {
        const StateTreeInstanceValue& defaults =
            templ_->InstanceTemplates()[state.parameterTemplateIndex.value];
        // 빈 묶음은 읽을 멤버가 없다(들어가기가 기본값으로 채운다).
        if (static_cast<const StateTreeCompactParameters*>(defaults.Data())->parameters.IsEmpty()) {
            return true;
        }

        auto made = defaults.TryClone(data_.allocator_);
        Result<void> added = made ? selectedParameters_.TryPushBack(StateTreeSelectedParameters{
                                        selected.id, Move(made.Value())})
                                  : Result<void>::Failure(made.Error());
        if (!added) {
            // SRD26: condition instance와 같은 처리다(4.12절).
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) state ({State}) parameters can't be made: {Code}",
                       templ_->AssetName(), StateNameOf(selected.state),
                       ErrorCodeName(added.Error()));
            RequestStop(StateTreeRunStatus::Failed);
            return false;
        }

        parameters = SelectedParameters(selected);
    }

    // 빠진 복사는 선택에 영향을 주지 않는다(UE 7201 "The copy can fail").
    return !state.parameterBindingsBatch.IsValid() ||
           CopyBatch(state.parameterBindingsBatch, parameters->Data()) !=
               StateTreeCopyBatchResult::Failed;
}

StateTreeInstanceValue* StateTreeExecutionCore::FindSelectedParameters(uint32 stateId) noexcept {
    for (usize index = selectedParameters_.Size(); index != 0; --index) {
        StateTreeSelectedParameters& entry = selectedParameters_[index - 1];
        if (entry.stateId == stateId) {
            return entry.value.IsEmpty() ? nullptr : &entry.value;
        }
    }

    return nullptr;
}

PropertyBag*
StateTreeExecutionCore::SelectedParameters(const StateTreeActiveState& selected) noexcept {
    if (StateTreeInstanceValue* const value = FindSelectedParameters(selected.id)) {
        return &static_cast<StateTreeCompactParameters*>(value->Data())->parameters;
    }

    return state_.activeStates.Contains(selected.id) ? ActiveParameters(selected.state) : nullptr;
}

PropertyBag* StateTreeExecutionCore::FindStateParameters(StateTreeStateHandle state) noexcept {
    if (selection_ != nullptr) {
        const StateTreeActiveStates& path = selection_->states;
        const uint32 index = path.IndexOf(state, tree_->id);
        if (index != path.Num()) {
            const StateTreeActiveState* const caller = ParameterCaller(path, index);
            return SelectedParameters(caller != nullptr ? *caller : path[index]);
        }
    }

    return IsInNewFrame(state) ? nullptr : ActiveParameters(state);
}

const StateTreeActiveState*
StateTreeExecutionCore::ParameterCaller(const StateTreeActiveStates& path,
                                        uint32 index) const noexcept {
    const uint32 frame = path.FrameOf(index);
    // tree의 첫 frame이 바로 든 Subtree는 부른 연결 상태가 없다.
    return !path.IsTreeRoot(frame) && StateAt(path, index).parameterDataHandle.source ==
                                          StateTreeDataSourceType::SubtreeParameterData
               ? &path[path.Frames()[frame].statesBegin - 1u]
               : nullptr;
}

PropertyBag* StateTreeExecutionCore::ActiveParameters(StateTreeStateHandle state) noexcept {
    const StateTreeInstanceValue* const slot =
        data_.Slot(StateOf(state).parameterDataHandle, *tree_);
    return slot != nullptr && !slot->IsEmpty()
               ? &static_cast<StateTreeCompactParameters*>(const_cast<void*>(slot->Data()))
                      ->parameters
               : nullptr;
}

void StateTreeExecutionCore::CopyParametersOnTick(StateTreeStateHandle handle) noexcept {
    if (StateOf(handle).copyParameterBindingsOnTick) {
        CopyActiveParameters(handle);
    }
}

void StateTreeExecutionCore::CopyLinkedParameters(StateTreeStateHandle handle) noexcept {
    if (StateTreeIsLinkedType(StateOf(handle).type)) {
        CopyActiveParameters(handle);
    }
}

void StateTreeExecutionCore::CopyActiveParameters(StateTreeStateHandle handle) noexcept {
    const StateTreeCompactState& state = StateOf(handle);
    PropertyBag* parameters =
        state.parameterBindingsBatch.IsValid() ? ActiveParameters(handle) : nullptr;
    if (parameters != nullptr) {
        static_cast<void>(CopyBatch(state.parameterBindingsBatch, parameters->Data()));
    }
}

} // namespace rocks
