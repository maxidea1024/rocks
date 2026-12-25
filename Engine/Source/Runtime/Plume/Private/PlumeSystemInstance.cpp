#include "PlumeAllocator.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeScriptInputSources.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>

namespace rocks {

PlumeSystemInstance::PlumeSystemInstance() noexcept
    : emitterFixedBounds_(detail::PlumeAllocator()), users_({.userRedirection = true}),
      userIndices_(detail::PlumeAllocator()), userWarnings_(detail::PlumeAllocator()),
      emitters_(detail::PlumeAllocator()), emitterFrames_(detail::PlumeAllocator()),
      previousEmitterFrames_(detail::PlumeAllocator()) {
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

Result<void> PlumeSystemInstance::SetTransform(const Transform& transform) noexcept {
    // tile이 NaN이면 tile 판정이 늘 거짓이 되어 조용히 실패한다(8.19.2절).
    if (!transform.translation.IsFinite() || !transform.rotation.IsFinite() ||
        !transform.scale.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    transform_ = transform;
    return Result<void>::Success();
}

Result<void> PlumeSystemInstance::SetOwnerVelocity(const Vec3d& velocity) noexcept {
    if (!velocity.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ownerVelocityInput_ = velocity;
    return Result<void>::Success();
}

PlumeSystemBatch* PlumeSystemInstance::Batch() const noexcept {
    return batch_;
}

PlumeInstanceDataRow PlumeSystemInstance::InstanceDataRow() const noexcept {
    PlumeInstanceDataRow out;
    if (batch_ == nullptr || row_ < 0) {
        return out;
    }

    const ParticleBuffer* buffer = nullptr;
    if (state_ == PlumeSystemInstanceState::Running) {
        buffer = batch_->InstanceData().CurrentData();
    } else if (state_ == PlumeSystemInstanceState::Paused) {
        buffer = batch_->PausedData().CurrentData();
    }

    if (buffer != nullptr) {
        out.buffer = buffer;
        out.row = row_;
    }

    return out;
}

bool PlumeSystemInstance::IsSolo() const noexcept {
    return batch_ != nullptr && batch_->IsSolo();
}

bool PlumeSystemInstance::IsForcedSolo() const noexcept {
    return forcedSolo_;
}

Vec3 PlumeSystemInstance::LwcTile() const noexcept {
    return lwcTile_;
}

Result<void> PlumeSystemInstance::SetEmitterFixedBounds(int32 emitter,
                                                        const PlumeBounds& bounds) noexcept {
    if (emitter < 0 || static_cast<usize>(emitter) >= emitterFixedBounds_.Size() ||
        !bounds.IsWellFormed()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    emitterFixedBounds_[static_cast<usize>(emitter)] = bounds;
    return Result<void>::Success();
}

Result<void> PlumeSystemInstance::SetSystemFixedBounds(const PlumeBounds& bounds) noexcept {
    if (!bounds.IsWellFormed()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    systemFixedBounds_ = bounds;
    return Result<void>::Success();
}

const PlumeBounds& PlumeSystemInstance::LocalBounds() const noexcept {
    return localBounds_;
}

const Transform& PlumeSystemInstance::GetTransform() const noexcept {
    return transform_;
}

bool PlumeSystemInstance::HasPreviousLocation() const noexcept {
    return hasPreviousLocation_;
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

void PlumeSystemInstance::SetRandomSeedOffset(int32 offset) noexcept {
    randomSeedOffset_ = offset;
}

Result<void> PlumeSystemInstance::SetWarmupOverride(int32 tickCount, float tickDelta) noexcept {
    if (tickCount < -1 || !math::IsFinite(tickDelta)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    warmupTickCount_ = tickCount;
    warmupTickDelta_ = tickDelta;
    return Result<void>::Success();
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
