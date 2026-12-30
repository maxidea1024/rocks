#include "ControlRigAnimationLog.h"
#include "ControlRigComponentState.h"
#include "ControlRigDataLoad.h"
#include "ControlRigDataShared.h"
#include "ControlRigDriverSubsystem.h"
#include "ControlRigGameValues.h"

#include <AssetRuntime/AssetManager.h>
#include <ControlRig/ControlRig.generated.h>
#include <ControlRigAnimation/ControlRigComponent.generated.h>
#include <ControlRigAnimation/ControlRigComponent.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Atomics.h>
#include <World/World.h>

// rig 에셋을 읽고 연결한다(Docs/Design/ControlRig 12.6절).
namespace rocks {

Result<void> ControlRigComponent::SetRig(const SoftObjectRef<ControlRig>& rig) noexcept {
    if (IsRunning()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    // 다시 읽는 일은 미루지 않고 여기서 한다.
    HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignRig(rig);
    ReleaseEditEffect(EditEffect::Rebuild);
    if (!assigned) {
        if (!(rig_ == rig)) {
            return assigned;
        }

        WarnFieldNotify(assigned.Error());
    }

    ReloadRig();
    return Result<void>::Success();
}

void ControlRigComponent::OnRigAssigned() noexcept {
    if (values_) {
        values_->UseRig(rig_.asset);
    }

    DeferEditEffect(EditEffect::Rebuild);
}

void ControlRigComponent::ApplyEditEffects(uint16 effects) noexcept {
    SceneComponent::ApplyEditEffects(effects);
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        ReloadRig();
    }
}

bool ControlRigComponent::IsRigLoadPending() const noexcept {
    if (!HasWorld() || held_.IsNull()) {
        return false;
    }

    const auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentControlRigAssetSlot);
}

void ControlRigComponent::ReloadRig() noexcept {
    const bool isPart = rig_.objectPath.ByteCount() != 0;
    // 읽지 못한 에셋은 같은 것을 다시 주어도 다시 읽는다.
    const bool isHeld = held_ == rig_.asset && !isPart && (data_ || IsRigLoadPending());
    if (!isActive_ || isHeld) {
        return;
    }

    ReleaseRig();
    if (isPart) {
        Log::Warning(LogControlRigAnimation,
                     "Control rig {Asset} is not loaded: sub-object paths are not supported",
                     rig_.asset);
    }

    if (isPart || rig_.IsNull()) {
        StopRig();
        return;
    }

    RequestRig();
}

void ControlRigComponent::RequestRig() noexcept {
    auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogControlRigAnimation,
                         "Control rig {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         rig_.asset);
        }

        StopRig();
        return;
    }

    held_ = rig_.asset;
    ComponentAssetReady ready;
    const auto resident =
        loader->AcquireResident(Handle(), ComponentControlRigAssetSlot, held_, &OnRigReady, ready);
    ErrorCode error = resident ? ErrorCode::None : resident.Error();
    if (resident && resident.Value()) {
        auto read = ReadRig(ready);
        if (read) {
            ApplyLoadedRig(held_, Move(read.Value()));
            return;
        }

        error = read.Error();
    } else if (resident) {
        const auto requested = loader->Request(Handle(), ComponentControlRigAssetSlot, held_,
                                               GeneratedType<ControlRig>::Id(), &OnRigReady);
        error = requested ? ErrorCode::None : requested.Error();
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogControlRigAnimation, "Control rig {Asset} failed to load: {Error}", held_,
                     ErrorCodeName(error));
        StopRig();
    }
}

void ControlRigComponent::ReleaseRig() noexcept {
    held_ = AssetId{};
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentControlRigAssetSlot);
    }
}

Result<SharedPtr<const ControlRigData>>
ControlRigComponent::ReadRig(const ComponentAssetReady& ready) noexcept {
    using Read = Result<SharedPtr<const ControlRigData>>;
    if (const auto shared = ready.loader->FindShared<detail::ControlRigDataShared>(ready)) {
        return Read::Success(shared->data);
    }

    Read read = Read::Failure(ErrorCode::NotReady);
    const auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle asset) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        read = LoadControlRigData(registry, registry.OwnerAccess(), asset, *ready.allocator);
    });
    if (!opened) {
        return Read::Failure(opened.Error());
    }

    if (!read) {
        return read;
    }

    // 나눠 쓰지 못해도 돌 수 있다.
    auto made = SharedPtr<detail::ControlRigDataShared>::TryMake(
        *ready.allocator, SharedPtr<const ControlRigData>(read.Value()));
    ErrorCode error = made ? ErrorCode::None : made.Error();
    if (made) {
        const auto added = ready.loader->AddShared(ready, Move(made.Value()));
        error = added ? ErrorCode::None : added.Error();
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogControlRigAnimation, "Control rig {Asset} is not shared: {Error}",
                     ready.asset, ErrorCodeName(error));
    }

    return read;
}

void ControlRigComponent::OnRigReady(const ComponentAssetReady& ready) noexcept {
    ErrorCode error = ready.error;
    SharedPtr<const ControlRigData> data;
    if (error == ErrorCode::None) {
        auto read = ReadRig(ready);
        if (read) {
            data = Move(read.Value());
        } else {
            error = read.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 옛 자료를 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    if (error != ErrorCode::None) {
        Log::Warning(LogControlRigAnimation, "Control rig {Asset} failed to load: {Error}",
                     ready.asset, ErrorCodeName(error));
    }

    (void)ready.world->With<ControlRigComponent>(
        ready.component, [&](ControlRigComponent& component) noexcept {
            component.ApplyLoadedRig(ready.asset, Move(data));
        });
}

void ControlRigComponent::ApplyLoadedRig(const AssetId& asset,
                                         SharedPtr<const ControlRigData> data) noexcept {
    if (held_ != asset) {
        return;
    }

    if (!data) {
        StopRig();
        return;
    }

    data_ = Move(data);
    BindRig();
}

void ControlRigComponent::BindRig() noexcept {
    if (!state_) {
        auto made = UniquePtr<detail::ControlRigComponentState>::TryMake(*allocator_, *allocator_);
        if (!made) {
            Log::Warning(LogControlRigAnimation, "Control rig {Asset} is not used: {Error}",
                         data_->asset, ErrorCodeName(made.Error()));
            return;
        }

        state_ = Move(made.Value());
    }

    // 도는 중이거나 메모리가 모자라면 다음 프레임에 한다. 그동안 앞의 연결이 남는다.
    state_->needsBind = true;
    if (IsRunning() || !HasWorld() ||
        !state_->reference.Refresh(GetWorld(), Handle(), referenceMesh, meshLinks_.View()) ||
        !state_->rig.Bind(data_, state_->reference.Bones(),
                          {.usesMeshReferencePose = state_->reference.ReplacesInitialPose()}) ||
        (values_ && !values_->WriteVariables(state_->rig))) {
        return;
    }

    state_->needsBind = false;
    state_->wantsConstruction = false;
    state_->isInterrupted = true;
    state_->needsSolve = true;
    state_->hasReportedNoRest = false;
    if (GetState() == ComponentState::Playing) {
        // 다음 프레임부터 입력 뒤에 돌게 한다. 실패하면 그때 다시 한다.
        (void)RefreshLinks();
    }
}

void ControlRigComponent::RefreshReference() noexcept {
    const auto changed =
        state_->reference.Refresh(GetWorld(), Handle(), referenceMesh, meshLinks_.View());
    // 메모리가 모자라면 BindRig이 다시 한다.
    state_->needsBind = state_->needsBind || !changed || changed.Value();
}

void ControlRigComponent::StopRig() noexcept {
    data_ = {};
    if (!state_) {
        return;
    }

    if (HasWorld()) {
        World& world = GetWorld();
        state_->order.Clear(world);
        if (auto* const drivers = world.GetSubsystem<ControlRigDriverSubsystem>()) {
            drivers->Remove(Handle());
        }
    }

    // 도는 중이면 다 돈 뒤에 지운다.
    if (IsRunning()) {
        state_->isStopped = true;
        ReleasePoses();
        return;
    }

    // 메시를 놓으면 게임의 코드가 돌아 이 컴포넌트를 다시 부를 수 있다.
    const UniquePtr<detail::ControlRigComponentState> state = Move(state_);
    if (HasWorld()) {
        state->meshes.Release(GetWorld(), Handle());
    }
}

} // namespace rocks
