#include "PlumeAllocator.h"

#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeScriptInputSources.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>

namespace rocks {

PlumeSystemInstance::PlumeSystemInstance() noexcept
    : users_({.userRedirection = true}), userIndices_(detail::PlumeAllocator()),
      userWarnings_(detail::PlumeAllocator()), emitters_(detail::PlumeAllocator()),
      emitterFrames_(detail::PlumeAllocator()) {
}

PlumeSystemInstanceState PlumeSystemInstance::State() const noexcept {
    return state_;
}

PlumeExecutionState PlumeSystemInstance::ActualExecutionState() const noexcept {
    return actual_;
}

PlumeExecutionState PlumeSystemInstance::RequestedExecutionState() const noexcept {
    return requested_;
}

void PlumeSystemInstance::SetTransform(const Transform& transform) noexcept {
    transform_ = transform;
    PlumeSetEngineOwnerTransform(frame_, transform);
}

const Transform& PlumeSystemInstance::GetTransform() const noexcept {
    return transform_;
}

PlumeParameterStore& PlumeSystemInstance::Users() noexcept {
    return users_;
}

const PlumeParameterStore& PlumeSystemInstance::Users() const noexcept {
    return users_;
}

void PlumeSystemInstance::RefreshUserIndices() noexcept {
    if (batch_ != nullptr) {
        PlumeResolveUserIndices(batch_->Compiled(), users_, userIndices_.View());
    }
}

usize PlumeSystemInstance::EmitterCount() const noexcept {
    return emitters_.Size();
}

const PlumeEmitterInstance& PlumeSystemInstance::Emitter(usize index) const noexcept {
    return *emitters_[index];
}

float PlumeSystemInstance::Age() const noexcept {
    return age_;
}

int32 PlumeSystemInstance::TickCount() const noexcept {
    return tickCount_;
}

int32 PlumeSystemInstance::RandomSeed() const noexcept {
    return randomSeed_;
}

int32 PlumeSystemInstance::RandomSeedOffset() const noexcept {
    return randomSeedOffset_;
}

const PlumeEngineFrame& PlumeSystemInstance::Frame() const noexcept {
    return frame_;
}

void PlumeSystemInstance::SetActualExecutionState(PlumeExecutionState state) noexcept {
    if (actual_ == state || actual_ == PlumeExecutionState::Disabled) {
        return;
    }

    actual_ = state;
    if (state != PlumeExecutionState::Active) {
        return;
    }

    for (UniquePtr<PlumeEmitterInstance>& emitter : emitters_) {
        emitter->SetExecutionState(PlumeExecutionState::Active);
    }
}

} // namespace rocks
