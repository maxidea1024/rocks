#include "StateTreeCompilerInternal.h"
#include "StateTreeLog.h"

#include <Core/Math/MathUtility.h>
#include <StateTree/Runtime/StateTreeRuntimeConsideration.h>
#include <StateTree/StateTreeConsideration.generated.h>

// StateTree 컴파일의 상태 weight와 consideration 식이다(UE CreateStateConsiderations·
// CreateConsiderations — Docs/Design/StateTree 10.5절).
namespace rocks {

Result<void> StateTreeCompiler::CreateStateConsiderations() noexcept {
    for (usize index = 0; index < stateBuilds_.Size(); ++index) {
        const uint16 stateIndex = static_cast<uint16>(index);
        SetStateWeight(stateIndex);
        auto created = CreateConsiderations(stateIndex);
        if (!created) {
            return created;
        }

        CheckConsiderationsUsed(stateIndex);
    }

    return EndStage();
}

void StateTreeCompiler::SetStateWeight(uint16 stateIndex) noexcept {
    const float weight = stateBuilds_[stateIndex].source.object->weight;
    // UE는 편집기가 0 아래를 막는다.
    if (!math::IsFinite(weight) || weight < 0.0f) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}): weight {Value} has to be finite and not "
                   "negative",
                   AssetName(), StateLabel(stateIndex).View(), weight);
        Fail(ErrorCode::InvalidArgument);
        return;
    }

    template_->states_[stateIndex].weight = weight;
}

void StateTreeCompiler::CheckConsiderationsUsed(uint16 stateIndex) const noexcept {
    const StateTreeCompactState& state = template_->states_[stateIndex];
    if (state.considerationsNum == 0) {
        return;
    }

    if (state.parent.IsValid()) {
        const StateTreeStateSelectionBehavior behavior =
            template_->states_[state.parent.index].selectionBehavior;
        if (behavior == StateTreeStateSelectionBehavior::TrySelectChildrenWithHighestUtility ||
            behavior ==
                StateTreeStateSelectionBehavior::TrySelectChildrenAtRandomWeightedByUtility) {
            return;
        }
    }

    Log::Warning(LogStateTree,
                 "State Tree ({Asset}) state ({State}): considerations have no effect because the "
                 "parent does not select children by utility",
                 AssetName(), StateLabel(stateIndex).View());
}

Result<void> StateTreeCompiler::CreateConsiderations(uint16 stateIndex) noexcept {
    const Span<const ObjectHandle> considerations =
        stateBuilds_[stateIndex].source.object->considerations.View();
    const uint16 begin = static_cast<uint16>(template_->nodes_.Size());
    template_->states_[stateIndex].considerationsBegin = begin;
    if (considerations.Size() > MaxListItems) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) state ({State}) has more than {Limit} considerations",
                   AssetName(), StateLabel(stateIndex).View(), MaxListItems);
        Fail(ErrorCode::CapacityExceeded);
        return Result<void>::Success();
    }

    ExpressionIndents indents;
    for (usize at = 0; at < considerations.Size(); ++at) {
        const ObjectHandle handle = considerations[at];
        // 건너뛰면 식의 들여쓰기가 다시 계산돼 뜻이 바뀐다(SRD20).
        if (handle.IsNull()) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) state ({State}) has a missing consideration",
                       AssetName(), StateLabel(stateIndex).View());
            Fail(ErrorCode::InvalidArgument);
            continue;
        }

        auto opened = Open<StateTreeConsideration>(handle);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        const StateTreeConsideration& consideration = *opened.Value().object;
        const StateTreeDataHandle slot{StateTreeDataSourceType::EvaluationScopeInstanceData,
                                       evaluationSlotCount_, StateTreeStateHandle::Invalid()};
        nodeRole_ = NodeRole::Consideration;
        nodeState_ = stateIndex;
        auto created = CreateNode(handle, consideration, StateTreeNodeKind::Consideration, slot);
        if (!created) {
            return Result<void>::Failure(created.Error());
        }

        if (created.Value() == nullptr) {
            continue;
        }

        auto* runtime = static_cast<StateTreeRuntimeConsideration*>(created.Value());
        const bool first = at == 0;
        // Copy는 컴파일이 첫 항에만 쓴다(SRD20).
        if (!first && consideration.expressionOperand == StateTreeExpressionOperand::Copy) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) consideration ({Node}) uses the Copy operand",
                       AssetName(), NodeNameView(runtime->nodeIndex_));
            Fail(ErrorCode::InvalidArgument);
        }

        if (runtime->instanceDataHandle_.IsValid()) {
            ++evaluationSlotCount_;
        }

        runtime->operand_ =
            first ? StateTreeExpressionOperand::Copy : consideration.expressionOperand;
        indents.Add(runtime->deltaIndent_,
                    ExpressionIndents::Clamp(first, consideration.expressionIndent));
    }

    indents.Close();
    template_->states_[stateIndex].considerationsNum =
        static_cast<uint8>(template_->nodes_.Size() - begin);
    return Result<void>::Success();
}

} // namespace rocks
