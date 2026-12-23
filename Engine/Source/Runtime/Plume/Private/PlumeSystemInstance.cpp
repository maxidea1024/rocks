#include "PlumeAllocator.h"

#include <Core/Move.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeScriptInputSources.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>

namespace rocks {

PlumeSystemInstance::PlumeSystemInstance() noexcept
    : users_({.userRedirection = true}), userIndices_(detail::PlumeAllocator()),
      userWarnings_(detail::PlumeAllocator()), emitters_(detail::PlumeAllocator()),
      emitterFrames_(detail::PlumeAllocator()), previousEmitterFrames_(detail::PlumeAllocator()) {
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

bool PlumeSystemInstance::IsComplete() const noexcept {
    return actual_ == PlumeExecutionState::Complete || actual_ == PlumeExecutionState::Disabled;
}

Result<void> PlumeSystemInstance::Activate(PlumeResetMode mode) noexcept {
    return batch_->ActivateInstance(*this, mode);
}

void PlumeSystemInstance::Deactivate(bool immediate) noexcept {
    batch_->DeactivateInstance(*this, immediate);
}

Result<void> PlumeSystemInstance::SetPaused(bool paused) noexcept {
    return batch_->PauseInstance(*this, paused);
}

bool PlumeSystemInstance::IsPaused() const noexcept {
    return state_ == PlumeSystemInstanceState::Paused ||
           state_ == PlumeSystemInstanceState::PendingSpawnPaused;
}

void PlumeSystemInstance::SetRequestedExecutionState(PlumeExecutionState state) noexcept {
    batch_->RequestInstanceState(*this, state);
}

void PlumeSystemInstance::SetCompletionHandler(PlumeCompletionHandler handler) noexcept {
    completionHandler_ = Move(handler);
    handlerChanged_ = true;
}

void PlumeSystemInstance::SetRequestedRaw(PlumeExecutionState state) noexcept {
    if (requested_ != PlumeExecutionState::Disabled) {
        requested_ = state;
    }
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

const PlumeEngineFrame& PlumeSystemInstance::PreviousFrame() const noexcept {
    return previousValid_ ? previousFrame_ : frame_;
}

void PlumeSystemInstance::CopyPreviousFrame() noexcept {
    // 이미터 값 배열은 같은 크기다(BuildEmitters가 둘을 함께 잡는다).
    previousFrame_ = frame_;
    for (usize index = 0; index < previousEmitterFrames_.Size(); ++index) {
        previousEmitterFrames_[index] = emitterFrames_[index];
    }

    previousFrame_.emitters = previousEmitterFrames_.View();
    previousValid_ = true;
}

void PlumeSystemInstance::SetActualExecutionState(PlumeExecutionState state) noexcept {
    if (actual_ == state || actual_ == PlumeExecutionState::Disabled) {
        return;
    }

    actual_ = state;
    if (state != PlumeExecutionState::Active) {
        return;
    }

    // 활성 뒤 완료는 한 번 알린다(UE bNotifyOnCompletion).
    notifyOnCompletion_ = true;
    for (UniquePtr<PlumeEmitterInstance>& emitter : emitters_) {
        emitter->SetExecutionState(PlumeExecutionState::Active);
    }
}

} // namespace rocks
