#include "StateTreeExecutionCore.h"
#include "../StateTreeLog.h"

#include <Core/Move.h>
#include <StateTree/StateTreeCompactParameters.h>

// 상태 매개변수의 실행 자리와 복사다(UE SelectStateInternal의 매개변수 복사·TickTasks의
// bCopyParameterBindingsOnTick — Docs/Design/StateTree 8.6절).
namespace rocks {

bool StateTreeExecutionCore::PrepareSelectedParameters(
    const StateTreeActiveState& selected) noexcept {
    const StateTreeCompactState& state = StateOf(selected.state);
    PropertyBag* parameters = SelectedParameters(selected);
    if (parameters == nullptr) {
        const StateTreeInstanceValue& defaults =
            templ_.InstanceTemplates()[state.parameterTemplateIndex.value];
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
                       templ_.AssetName(), StateNameOf(selected.state),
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

PropertyBag*
StateTreeExecutionCore::SelectedParameters(const StateTreeActiveState& selected) noexcept {
    for (StateTreeSelectedParameters& entry : selectedParameters_) {
        if (entry.stateId == selected.id && !entry.value.IsEmpty()) {
            return &static_cast<StateTreeCompactParameters*>(entry.value.Data())->parameters;
        }
    }

    return state_.hasFrame && state_.frame.activeStates.Contains(selected.id)
               ? ActiveParameters(selected.state)
               : nullptr;
}

PropertyBag* StateTreeExecutionCore::FindStateParameters(StateTreeStateHandle state) noexcept {
    if (selectionPath_ != nullptr) {
        for (uint32 index = 0; index < selectionPath_->Num(); ++index) {
            if ((*selectionPath_)[index].state == state) {
                return SelectedParameters((*selectionPath_)[index]);
            }
        }
    }

    return ActiveParameters(state);
}

PropertyBag* StateTreeExecutionCore::ActiveParameters(StateTreeStateHandle state) noexcept {
    void* slot = data_.GetMutable(StateOf(state).parameterDataHandle);
    return slot != nullptr ? &static_cast<StateTreeCompactParameters*>(slot)->parameters : nullptr;
}

void StateTreeExecutionCore::CopyParametersOnTick(StateTreeStateHandle handle) noexcept {
    const StateTreeCompactState& state = StateOf(handle);
    if (!state.copyParameterBindingsOnTick || !state.parameterBindingsBatch.IsValid()) {
        return;
    }

    PropertyBag* parameters = ActiveParameters(handle);
    if (parameters != nullptr) {
        static_cast<void>(CopyBatch(state.parameterBindingsBatch, parameters->Data()));
    }
}

void StateTreeExecutionCore::TruncateSelectedParameters(usize count) noexcept {
    static_cast<void>(selectedParameters_.TryRemoveAt(count, selectedParameters_.Size() - count));
}

} // namespace rocks
