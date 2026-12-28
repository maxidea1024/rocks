#include <Base/Compiler.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.h>

#include "ComponentAssetRead.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Platform/Atomics.h>
#include <RenderData/RenderVirtualTextureVolumeDesc.h>
#include <RenderData/VirtualTexturePreload.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Primitives/ShapeComponent.h>
#include <World/Primitives/ShapeLineList.h>
#include <World/World.h>
#include <WorldIntegration/Components/VirtualTextureVolumeComponent.generated.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>
#include <WorldIntegration/Rendering/VirtualTextureVolumeSender.h>

// 런타임 가상 텍스처 볼륨 컴포넌트다(Docs/Design/VirtualTexture 5.2–5.3절).
namespace rocks {

namespace {

constexpr LogCategory LogVirtualTextureVolume{"WorldIntegration.VirtualTextureVolume"};

render::VirtualTextureInvalidatePriority ScriptPriority(bool isUrgent) noexcept {
    return isUrgent ? render::VirtualTextureInvalidatePriority::High
                    : render::VirtualTextureInvalidatePriority::Normal;
}

} // namespace

static_assert(VirtualTextureVolumeComponent::MaxScalabilityGroup + 1 ==
              render::VirtualTextureScalabilityGroupCount);

VirtualTextureVolumeComponent::VirtualTextureVolumeComponent(Allocator& allocator) noexcept
    : SceneComponent(allocator), virtualTexture_(allocator), enableInGame_(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      boundsAlignActor_(allocator)
#endif
      ,
      preloads_(allocator) {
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

    if (virtualTexture_.objectPath.ByteCount() != 0) {
        Log::Warning(LogVirtualTextureVolume,
                     "Runtime virtual texture {Asset} is not loaded: sub-object paths are not "
                     "supported",
                     virtualTexture_.asset);
        ForgetTexture();
        return Result<void>::Success();
    }

    if (order_ == 0 || loadedAsset_ != virtualTexture_.asset) {
        ForgetTexture();
        loadedAsset_ = virtualTexture_.asset;
        // 불러온 순서가 아니라 등록한 순서로 겨루게 요청하기 전에 정한다.
        order_ = scene->NextVirtualTextureVolumeOrder();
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
        scene->RemoveVirtualTextureVolume(volume_);
    }

    volume_ = {};
}

void VirtualTextureVolumeComponent::OnTransformUpdated() noexcept {
    SceneComponent::OnTransformUpdated();
    SendVolume();
}

Result<void> VirtualTextureVolumeComponent::OnRegister() noexcept {
    auto registered = SceneComponent::OnRegister();
    RenderSceneSubsystem* const scene = RenderScene();
    return registered && scene != nullptr ? scene->RegisterVirtualTextureVolume(Handle())
                                          : Move(registered);
}

void VirtualTextureVolumeComponent::OnUnregister() noexcept {
    if (RenderSceneSubsystem* const scene = RenderScene()) {
        scene->UnregisterVirtualTextureVolume(Handle());
    }

    preloads_.Clear();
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
    // 행렬에서 나누면 음수인 축이 다른 축이나 회전으로 바뀐다. 성분을 그대로 쓴다(UE
    // GetComponentTransform).
    desc.localToWorld.translation = WorldLocation();
    desc.localToWorld.rotation = WorldQuaternion();
    desc.localToWorld.scale = WorldScale3D();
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
    // 요청을 받지 못했으면 렌더 상태를 다시 만들 때 또 요청한다. 받은 요청이 실패하면 다시 요청하지
    // 않는다. 에셋이 다시 저장되면 loader가 알린다.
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

    auto requested = loader->Request(Handle(), ComponentVirtualTextureAssetSlot, loadedAsset_,
                                     GeneratedType<RuntimeVirtualTexture>::Id(),
                                     &VirtualTextureVolumeComponent::OnTextureReady);
    if (!requested) {
        Log::Warning(LogVirtualTextureVolume,
                     "Runtime virtual texture {Asset} could not be requested: {Error}",
                     loadedAsset_, ErrorCodeName(requested.Error()));
        return;
    }

    requested_ = true;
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
    SendVolume();
    return Result<void>::Success();
}

Result<void> VirtualTextureVolumeComponent::AddToScene() noexcept {
    RenderSceneSubsystem* const scene = RenderScene();
    if (scene == nullptr || scene->Connection() == nullptr || !values_.HasValue()) {
        return Result<void>::Success();
    }

    const render::RenderVirtualTextureVolumeDesc desc = VolumeDesc();
    if (!desc.localToWorld.IsValid()) {
        // 렌더러는 이런 변환을 받지 않는다. 변환이 고쳐지면 SendVolume이 넣는다.
        return Result<void>::Success();
    }

    auto added = scene->AddVirtualTextureVolume(desc);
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
    if (!values_.HasValue() || !HasSystemState(SystemStateKind::Render)) {
        return;
    }

    if (volume_.IsNull()) {
        // 실패는 AddToScene이 알렸다.
        (void)AddToScene();
        return;
    }

    RenderSceneSubsystem* const scene = RenderScene();
    if (const auto desc = VolumeDesc(); scene != nullptr && desc.localToWorld.IsValid()) {
        scene->UpdateVirtualTextureVolume(volume_, desc);
    }
}

void VirtualTextureVolumeComponent::Invalidate(
    const Box<double>& world, render::VirtualTextureInvalidatePriority priority) noexcept {
    if (RenderSceneSubsystem* const scene = RenderScene(); scene != nullptr && !volume_.IsNull()) {
        scene->InvalidateVirtualTexture(volume_, world, priority);
    }
}

void VirtualTextureVolumeComponent::InvalidateAll(
    render::VirtualTextureInvalidatePriority priority) noexcept {
    if (RenderSceneSubsystem* const scene = RenderScene(); scene != nullptr && !volume_.IsNull()) {
        scene->InvalidateAllVirtualTexture(volume_, priority);
    }
}

Result<SharedPtr<render::VirtualTexturePreload>>
VirtualTextureVolumeComponent::RequestPreload(const Box<double>& world, uint32 level) noexcept {
    RenderSceneSubsystem* const scene = RenderScene();
    if (scene == nullptr || volume_.IsNull()) {
        return Result<SharedPtr<render::VirtualTexturePreload>>::Failure(ErrorCode::NotReady);
    }

    return scene->RequestVirtualTexturePreload(volume_, world, level);
}

Result<void> VirtualTextureVolumeComponent::ScriptInvalidateBounds(Vec3d low, Vec3d high,
                                                                   bool isUrgent) noexcept {
    const Box<double> world(low, high);
    if (!world.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Invalidate(world, ScriptPriority(isUrgent));
    return Result<void>::Success();
}

void VirtualTextureVolumeComponent::ScriptInvalidateAll(bool isUrgent) noexcept {
    InvalidateAll(ScriptPriority(isUrgent));
}

Result<VirtualTexturePreloadHandle>
VirtualTextureVolumeComponent::ScriptPreloadBounds(Vec3d low, Vec3d high, int32 level) noexcept {
    using HandleResult = Result<VirtualTexturePreloadHandle>;
    if (level < 0) {
        return HandleResult::Failure(ErrorCode::InvalidArgument);
    }

    // 묻지 않고 버린 것이 쌓이지 않게 한다.
    for (usize index = preloads_.Size(); index > 0; --index) {
        if (preloads_[index - 1].preload->State() != render::VirtualTexturePreloadState::Waiting) {
            (void)preloads_.TryRemoveAtSwap(index - 1);
        }
    }

    if (auto reserved = preloads_.TryReserve(preloads_.Size() + 1); !reserved) {
        return HandleResult::Failure(reserved.Error());
    }

    auto requested = RequestPreload(Box<double>(low, high), static_cast<uint32>(level));
    if (!requested) {
        return HandleResult::Failure(requested.Error());
    }

    VirtualTexturePreloadHandle handle;
    handle.id = ++lastPreload_;
    (void)preloads_.TryPushBack(HeldPreload{handle.id, Move(requested.Value())});
    return HandleResult::Success(handle);
}

bool VirtualTextureVolumeComponent::IsPreloadFinished(
    VirtualTexturePreloadHandle preload) const noexcept {
    for (const HeldPreload& held : preloads_) {
        if (held.id == preload.id) {
            return held.preload->State() != render::VirtualTexturePreloadState::Waiting;
        }
    }

    return true;
}

void VirtualTextureVolumeComponent::CancelPreload(VirtualTexturePreloadHandle preload) noexcept {
    for (const HeldPreload& held : preloads_) {
        if (held.id == preload.id) {
            held.preload->Cancel();
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> VirtualTextureVolumeComponent::SetExpandBounds(float distance) noexcept {
    if (!math::IsFinite(distance) || distance < 0.0f) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    expandBounds_ = distance;
    return Result<void>::Success();
}

void VirtualTextureVolumeComponent::AppendEditorSelectionLines(
    ShapeLineList& lines) const noexcept {
    // 로컬 [0, 1]³ 상자다. 회전과 음수 배율도 따른다.
    const Vec3d half = Vec3d::Splat(0.5);
    lines.AddBox(Mat4d::Translation(half) * WorldMatrix(), half, ShapeComponent::DefaultShapeColor);
}

Result<void> VirtualTextureVolumeComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<VirtualTextureVolumeComponent>;
    if (field == Type::NotifyId<&VirtualTextureVolumeComponent::scalabilityGroup_>()) {
        return AssignScalabilityGroup(math::Min(scalabilityGroup_, MaxScalabilityGroup));
    }

    return SceneComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
