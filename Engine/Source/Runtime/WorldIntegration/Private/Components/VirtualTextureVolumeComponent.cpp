#include <Base/Compiler.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>

#include "ComponentAssetRead.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Platform/Atomics.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/VirtualTextureVolumeSender.h>

// 런타임 가상 텍스처 볼륨 컴포넌트다(Docs/Design/VirtualTexture 5.2–5.3절).
namespace rocks {

namespace {

constexpr LogCategory LogVirtualTextureVolume{"WorldIntegration.VirtualTextureVolume"};

} // namespace

static_assert(VirtualTextureVolumeComponent::MaxScalabilityGroup + 1 ==
              render::VirtualTextureScalabilityGroupCount);

VirtualTextureVolumeComponent::VirtualTextureVolumeComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), virtualTexture_(allocator), enableInGame_(allocator) {
    enableInGame_.defaultValue = true;
    SetMobility(ComponentMobility::Stationary);
}

Result<void> VirtualTextureVolumeComponent::SetVirtualTexture(
    const SoftObjectRef<RuntimeVirtualTexture>& texture) noexcept {
    if (auto valid = texture.Validate(); !valid) {
        return valid;
    }

    return AssignVirtualTexture(texture);
}

Result<void> VirtualTextureVolumeComponent::SetScalabilityGroup(uint32 group) noexcept {
    if (group > MaxScalabilityGroup) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return AssignScalabilityGroup(group);
}

RenderSceneSubsystem* VirtualTextureVolumeComponent::RenderScene() const noexcept {
    return HasWorld() ? GetWorld().GetSubsystem<RenderSceneSubsystem>() : nullptr;
}

bool VirtualTextureVolumeComponent::IsWanted() const noexcept {
    if (virtualTexture_.asset.IsNull() || !HasWorld()) {
        return false;
    }

    // UE URuntimeVirtualTextureComponent::IsActiveInWorld, IsEnabledInScene이다.
    switch (GetWorld().Kind()) {
    case WorldKind::Editor:
        return true;
    case WorldKind::Game:
    case WorldKind::Tryout:
        return enableInGame_.defaultValue;
    case WorldKind::Preview:
    case WorldKind::Inactive:
        return false;
    }

    return false;
}

bool VirtualTextureVolumeComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || SceneComponent::WantsSystemState(kind);
}

Result<void> VirtualTextureVolumeComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return SceneComponent::CreateSystemState(kind);
    }

    RenderSceneSubsystem* const scene = RenderScene();
    if (scene == nullptr) {
        return Result<void>::Success();
    }

    if (!IsWanted()) {
        ForgetTexture();
        return Result<void>::Success();
    }

    if (order_ == 0 || loadedAsset_ != virtualTexture_.asset) {
        ForgetTexture();
        loadedAsset_ = virtualTexture_.asset;
        // 불러온 순서가 아니라 등록한 순서로 겨루게 요청하기 전에 정한다.
        order_ = scene->VirtualTextureVolumes().NextOrder();
    }

    if (scene->Connection() == nullptr) {
        return Result<void>::Success();
    }

    if (!requested_ && !values_.HasValue()) {
        RequestTexture();
    }

    return AddToScene();
}

void VirtualTextureVolumeComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        SceneComponent::DestroySystemState(kind);
        return;
    }

    if (RenderSceneSubsystem* const scene = RenderScene()) {
        scene->VirtualTextureVolumes().Remove(volume_);
    }

    volume_ = {};
}

void VirtualTextureVolumeComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    SendVolume();
}

void VirtualTextureVolumeComponent::OnUnregister() noexcept {
    ForgetTexture();
    SceneComponent::OnUnregister();
}

bool VirtualTextureVolumeComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    // 로컬 [0, 1]³ 상자다(UE URuntimeVirtualTextureComponent::CalcBounds).
    local = ComponentBounds{};
    local.origin = Vec3d(0.5, 0.5, 0.5);
    local.boxExtent = Vec3d(0.5, 0.5, 0.5);
    local.sphereRadius = local.boxExtent.Length();
    return true;
}

render::RenderVirtualTextureVolumeDesc VirtualTextureVolumeComponent::VolumeDesc() const noexcept {
    render::RenderVirtualTextureVolumeDesc desc;
    desc.texture = render::RenderVirtualTextureId{loadedAsset_};
    desc.values = values_.Value();
    desc.localToWorld = WorldTransformOrComponents();
    desc.order = order_;
    if (enableScalability_) {
        desc.scalabilityGroup =
            static_cast<uint8>(math::Min(scalabilityGroup_, MaxScalabilityGroup));
    }

    desc.hidePrimitives = hidePrimitives_;
    desc.polyteOnly = enableForPolyteOnly_;
    return desc;
}

void VirtualTextureVolumeComponent::RequestTexture() noexcept {
    // 실패해도 다시 요청하지 않는다. 에셋이 다시 저장되면 loader가 알린다.
    requested_ = true;
    auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(EngineRuntime 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogVirtualTextureVolume,
                         "Runtime virtual texture {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         loadedAsset_);
        }

        return;
    }

    if (virtualTexture_.objectPath.ByteCount() != 0) {
        Log::Warning(LogVirtualTextureVolume,
                     "Runtime virtual texture {Asset} is not loaded: sub-object paths are not "
                     "supported",
                     loadedAsset_);
        return;
    }

    auto requested = loader->Request(Handle(), ComponentVirtualTextureAssetSlot, loadedAsset_,
                                     GeneratedType<RuntimeVirtualTexture>::Id(),
                                     &VirtualTextureVolumeComponent::OnTextureReady);
    if (!requested) {
        Log::Warning(LogVirtualTextureVolume,
                     "Runtime virtual texture {Asset} could not be requested: {Error}",
                     loadedAsset_, ErrorCodeName(requested.Error()));
    }
}

void VirtualTextureVolumeComponent::ForgetTexture() noexcept {
    if (requested_ && HasWorld()) {
        if (auto* const loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
            loader->Release(Handle(), ComponentVirtualTextureAssetSlot);
        }
    }

    loadedAsset_ = {};
    requested_ = false;
    values_.Reset();
    order_ = 0;
}

void VirtualTextureVolumeComponent::OnTextureReady(const ComponentAssetReady& ready) noexcept {
    RuntimeVirtualTextureValues values;
    ErrorCode error = ready.error;
    if (error == ErrorCode::None) {
        Result<void> read = Result<void>::Success();
        auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
            read = ReadComponentAsset<RuntimeVirtualTexture>(
                ready.manager->Registry(), object,
                [&](const RuntimeVirtualTexture& texture) noexcept {
                    values = texture.Values();
                    return CheckRuntimeVirtualTexture(values) == RuntimeVirtualTextureIssue::None
                               ? Result<void>::Success()
                               : Result<void>::Failure(ErrorCode::CorruptData);
                });
        });
        if (!opened) {
            error = opened.Error();
        } else if (!read) {
            error = read.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 옛 값을 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    // 컴포넌트가 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<VirtualTextureVolumeComponent>(
        ready.component, [&](VirtualTextureVolumeComponent& component) noexcept {
            if (error == ErrorCode::None) {
                return component.ApplyLoadedTexture(ready.asset, values);
            }

            // 늦게 끝난 옛 요청이면 버린다.
            if (component.loadedAsset_ == ready.asset) {
                Log::Warning(LogVirtualTextureVolume,
                             "Runtime virtual texture {Asset} failed to load: {Error}", ready.asset,
                             ErrorCodeName(error));
            }

            return Result<void>::Success();
        });
}

Result<void> VirtualTextureVolumeComponent::ApplyLoadedTexture(
    AssetId asset, const RuntimeVirtualTextureValues& values) noexcept {
    if (CheckRuntimeVirtualTexture(values) != RuntimeVirtualTextureIssue::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (order_ == 0 || asset != loadedAsset_) {
        return Result<void>::Success();
    }

    values_ = values;
    if (!volume_.IsNull()) {
        SendVolume();
        return Result<void>::Success();
    }

    return HasSystemState(SystemStateKind::Render) ? AddToScene() : Result<void>::Success();
}

Result<void> VirtualTextureVolumeComponent::AddToScene() noexcept {
    RenderSceneSubsystem* const scene = RenderScene();
    if (scene == nullptr || scene->Connection() == nullptr || !values_.HasValue()) {
        return Result<void>::Success();
    }

    auto added = scene->VirtualTextureVolumes().Add(VolumeDesc());
    if (!added) {
        Log::Error(LogVirtualTextureVolume,
                   "The volume of runtime virtual texture {Asset} was not added to the render "
                   "scene: {Error}",
                   loadedAsset_, ErrorCodeName(added.Error()));
        return Result<void>::Failure(added.Error());
    }

    volume_ = added.Value();
    return Result<void>::Success();
}

void VirtualTextureVolumeComponent::SendVolume() noexcept {
    if (volume_.IsNull() || !values_.HasValue()) {
        return;
    }

    if (RenderSceneSubsystem* const scene = RenderScene()) {
        scene->VirtualTextureVolumes().Update(volume_, VolumeDesc());
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> VirtualTextureVolumeComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<VirtualTextureVolumeComponent>;
    if (field == Type::NotifyId<&VirtualTextureVolumeComponent::scalabilityGroup_>()) {
        return AssignScalabilityGroup(math::Min(scalabilityGroup_, MaxScalabilityGroup));
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
