#include "PlumeAllocator.h"

#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/Fatal.h>
#include <Plume/ParticleSet.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <Plume/PlumeScriptInputPlan.h>
#include <Plume/PlumeScriptInputSources.h>
#include <Plume/PlumeSystemBatch.h>
#include <Plume/PlumeSystemInstance.h>

namespace rocks {

PlumeSystemInstance::PlumeSystemInstance() noexcept
    : emitterFixedBounds_(detail::PlumeAllocator()),
      emitterRuntimeFixedBounds_(detail::PlumeAllocator()), users_({.userRedirection = true}),
      userIndices_(detail::PlumeAllocator()), userWarnings_(detail::PlumeAllocator()),
      collections_(detail::PlumeAllocator()), collectionReads_(detail::PlumeAllocator()),
      collectionSnapshots_(detail::PlumeAllocator()), collectionSources_(detail::PlumeAllocator()),
      emitters_(detail::PlumeAllocator()), emitterFrames_(detail::PlumeAllocator()),
      previousEmitterFrames_(detail::PlumeAllocator()), userPorts_(detail::PlumeAllocator()),
      portInitUserPorts_(detail::PlumeAllocator()), collectionPorts_(detail::PlumeAllocator()),
      portInitCollectionPorts_(detail::PlumeAllocator()), portLive_(detail::PlumeAllocator()),
      spawnPortBindings_(detail::PlumeAllocator()), updatePortBindings_(detail::PlumeAllocator()) {
}

PlumeSystemInstance::~PlumeSystemInstance() noexcept {
    // 포트 데이터는 묶음이 먼저 해제했다(제거·묶음 파괴 — 9.10.4절). 블록 메모리만 놓는다.
    if (portsReady_) {
        platform::Fatal("Plume system instance was destroyed with live port data");
    }

    if (portBlock_ != nullptr) {
        (void)detail::PlumeAllocator().Deallocate(portBlock_);
    }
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

AssetId PlumeSystemInstance::SystemAsset() const noexcept {
    return systemAsset_;
}

const IPlumeInstanceOwner* PlumeSystemInstance::Owner() const noexcept {
    return owner_;
}

uint64 PlumeSystemInstance::OwnerTag() const noexcept {
    return ownerTag_;
}

Result<void> PlumeSystemInstance::SetEmitterFixedBounds(int32 emitter,
                                                        const PlumeBounds& bounds) noexcept {
    if (emitter < 0 || static_cast<usize>(emitter) >= emitterFixedBounds_.Size() ||
        !bounds.IsWellFormed()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // UE 컴포넌트처럼 지속 값(API 칸)과 지금 이미터(실행 칸)에 함께 넣는다(9.12.4절).
    emitterFixedBounds_[static_cast<usize>(emitter)] = bounds;
    emitterRuntimeFixedBounds_[static_cast<usize>(emitter)] = bounds;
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

Result<void> PlumeSystemInstance::SetUserPorts(Span<const PlumePortRuntime* const> userPorts,
                                               PlumeUserPortChange change) noexcept {
    return batch_->SetInstanceUserPorts(*this, userPorts, change);
}

Result<void> PlumeSystemInstance::SetCollections(
    Span<const SharedPtr<PlumeCollectionStore>> collections) noexcept {
    if (removed_ || batch_ == nullptr || batch_->disabled_) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return batch_->BindInstanceCollections(*this, collections);
}

Span<const SharedPtr<PlumeCollectionStore>> PlumeSystemInstance::Collections() const noexcept {
    return collections_.View();
}

void PlumeSystemInstance::RefreshCollectionSources() noexcept {
    for (usize index = 0; index < collections_.Size(); ++index) {
        const PlumeCollectionStore& store = *collections_[index];
        PlumeCollectionSnapshot& snapshot = collectionSnapshots_[index];
        if (snapshot.active && snapshot.revision == store.Revision()) {
            collectionSources_[index].bytes = snapshot.bytes.View();
            continue;
        }

        // 반영이 지나갔다 — 사본을 놓고 published를 읽는다.
        if (snapshot.active) {
            snapshot.active = false;
            snapshot.bytes.Clear();
        }

        collectionSources_[index].bytes = store.Published();
    }
}

Result<PlumeUserPortView> PlumeSystemInstance::UserPortData(uint32 userIndex) const noexcept {
    return batch_->InstanceUserPortData(*this, userIndex);
}

PlumePortTickGroups PlumeSystemInstance::PortTickGroups() const noexcept {
    return batch_->InstancePortTickGroups(*this);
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

StringView PlumeSystemInstance::SystemName() const noexcept {
    return batch_->name_.View();
}

float PlumeSystemInstance::Age() const noexcept {
    return age_;
}

int32 PlumeSystemInstance::TickCount() const noexcept {
    return tickCount_;
}

uint64 PlumeSystemInstance::TickSerial() const noexcept {
    return tickSerial_;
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
