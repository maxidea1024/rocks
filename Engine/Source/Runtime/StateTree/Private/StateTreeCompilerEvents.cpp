#include "StateTreeCompilerInternal.h"
#include "StateTreeLog.h"

#include <Core/Move.h>
#include <Object/TypeRegistry.h>

// StateTree 컴파일의 event 서술이다(UE CreateStateTasksAndParameters의 필요 event·
// CreateStateTransitions의 OnEvent 전환 — Docs/Design/StateTree 9.3절).
namespace rocks {

Result<void> StateTreeCompiler::CreateStateEvents() noexcept {
    for (usize index = 0; index < stateBuilds_.Size(); ++index) {
        const StateTreeState& state = *stateBuilds_[index].source.object;
        if (!state.hasRequiredEventToEnter) {
            continue;
        }

        const DiagnosticPlace where{static_cast<uint16>(index), ObjectHandle{}};
        if (state.requiredEventToEnter.IsEmpty()) {
            Log::Error(LogStateTree,
                       "State Tree ({Asset}) {Where}: event is marked as required, but isn't set "
                       "up",
                       AssetName(), WhereText(where).View());
            Fail(ErrorCode::InvalidArgument);
        }

        StateTreeCompactState& compact = template_->states_[index];
        compact.hasRequiredEvent = true;
        compact.consumeEventOnSelect = state.requiredEventToEnter.consumeEventOnSelect;
        auto compiled =
            CompileEventDesc(state.requiredEventToEnter, where, compact.requiredEventToEnter);
        if (!compiled) {
            return compiled;
        }
    }

    return Result<void>::Success();
}

Result<void> StateTreeCompiler::CompileEventDesc(const StateTreeEventDesc& desc,
                                                 const DiagnosticPlace& where,
                                                 StateTreeCompactEventDesc& compact) noexcept {
    compact.tag = desc.tag;
    if (desc.tag.id != Guid{}) {
        template_->needsTagDictionary_ = true;
    }

    if (desc.payloadType == Guid{}) {
        return Result<void>::Success();
    }

    auto type = assets_.Types().AcquireValueType(desc.payloadType, TypeKind::Struct);
    if (!type) {
        if (type.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(type.Error());
        }

        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Where}: event payload type ({Id}) is not a registered "
                   "struct",
                   AssetName(), WhereText(where).View(), desc.payloadType);
        Fail(type.Error());
        return Result<void>::Success();
    }

    compact.payloadType = type.Value().Id();
    return template_->bindingTypes_.TryPushBack(Move(type.Value()));
}

Result<void>
StateTreeCompiler::CreateTransitionEvent(const StateTreeTransition& transition,
                                         const DiagnosticPlace& where,
                                         StateTreeCompactTransition& compact) noexcept {
    compact.consumeEventOnSelect = transition.requiredEvent.consumeEventOnSelect;
    if (transition.requiredEvent.IsEmpty()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Where}: On Event transition requires at least tag or "
                   "payload to be set up",
                   AssetName(), WhereText(where).View());
        Fail(ErrorCode::InvalidArgument);
        return Result<void>::Success();
    }

    auto compiled = CompileEventDesc(transition.requiredEvent, where, compact.requiredEvent);
    if (!compiled) {
        return compiled;
    }

    if (!compact.state.IsValid() || compact.state.IsCompletionState()) {
        return Result<void>::Success();
    }

    const StateTreeCompactState& target = template_->states_[compact.state.index];
    if (!target.hasRequiredEvent) {
        return Result<void>::Success();
    }

    auto compatible = AreEventsCompatible(target.requiredEventToEnter, compact.requiredEvent);
    if (!compatible) {
        return Result<void>::Failure(compatible.Error());
    }

    if (!compatible.Value()) {
        Log::Error(LogStateTree,
                   "State Tree ({Asset}) {Where}: On Event transition to '{Target}' will never "
                   "succeed as transition and state required events are incompatible",
                   AssetName(), WhereText(where).View(), TargetLabel(transition.state).View());
        Fail(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

Result<bool>
StateTreeCompiler::AreEventsCompatible(const StateTreeCompactEventDesc& state,
                                       const StateTreeCompactEventDesc& transition) noexcept {
    using Checked = Result<bool>;
    if (state.tag.id != Guid{} && transition.tag.id != Guid{} && state.tag != transition.tag) {
        return Checked::Success(false);
    }

    if (state.payloadType == TypeId{} || transition.payloadType == TypeId{}) {
        return Checked::Success(true);
    }

    auto type = assets_.Types().AcquireValueType(state.payloadType, TypeKind::Struct);
    if (!type) {
        return Checked::Failure(type.Error());
    }

    return Checked::Success(type.Value().IsA(transition.payloadType));
}

} // namespace rocks
