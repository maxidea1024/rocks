#include <Collision/BodySettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialPhysicalMaterial.h>
#include <Meta/GeneratedType.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Platform/Atomics.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 메시 컴포넌트 기반이다(Docs/Design/EngineRuntime 30.2절, D2b). 머티리얼 override 데이터만 있고
// 해석은 렌더 proxy(RS1)다. override 머티리얼 로드는 물리 몫부터다(PhysicsModule 7.1.32절 PH7b1b).
namespace rocks {

namespace {

constexpr LogCategory LogMaterialLoad{"WorldIntegration.MaterialLoad"};

// override 슬롯 상태다(overrideSlotStates_ 값).
enum class MaterialSlotState : uint8 {
    // override가 없거나 요청하지 않았다(메시 슬롯 머티리얼).
    Unset = 0,
    // 첫 값을 기다린다.
    Pending = 1,
    // 값을 받았다.
    Resolved = 2,
    // 다시 요청했고 새 값까지 옛 값을 쓴다(SetMaterial).
    PendingKeep = 3,
    // 로드·해석에 실패했다(메시 슬롯 머티리얼 — Warning).
    Failed = 4
};

uint8 StateValue(MaterialSlotState state) noexcept {
    return static_cast<uint8>(state);
}

bool IsPendingState(uint8 state) noexcept {
    return state == StateValue(MaterialSlotState::Pending) ||
           state == StateValue(MaterialSlotState::PendingKeep);
}

} // namespace

Color MeshComponent::WireframeColorForSceneProxy() const noexcept {
    if (Mobility() == ComponentMobility::Static) {
        return StaticWireframeColor;
    }

    if (Mobility() == ComponentMobility::Stationary) {
        return StationaryWireframeColor;
    }

    return IsSimulatingPhysics() ? SimulatingWireframeColor : MovableWireframeColor;
}

const SoftObjectRef<MaterialBase>* MeshComponent::OverrideMaterial(int32 index) const noexcept {
    if (index < 0 || static_cast<usize>(index) >= overrideMaterials_.Size()) {
        return nullptr;
    }

    return &overrideMaterials_[static_cast<usize>(index)];
}

Result<void> MeshComponent::CheckLoadableMaterialSlot(usize slot) const noexcept {
    if (slot < ComponentMaterialSlotCount) {
        return Result<void>::Success();
    }

    LogContextScope context("World", GetWorld().Name());
    Log::Error(LogMaterialLoad,
               "Mesh component #{Slot} material override {Index} exceeds the {Limit} loadable "
               "material slots",
               Handle().slot, static_cast<uint64>(slot),
               static_cast<uint64>(ComponentMaterialSlotCount));
    return Result<void>::Failure(ErrorCode::CapacityExceeded);
}

Result<void> MeshComponent::SetMaterial(int32 index,
                                        const SoftObjectRef<MaterialBase>& material) noexcept {
    if (index < 0 || index >= MaxMaterialSlots) {
        return component_checks::Invalid();
    }

    const usize slot = static_cast<usize>(index);
    const bool registered = IsRegistered();
    if (registered && !material.IsNull()) {
        if (auto loadable = CheckLoadableMaterialSlot(slot); !loadable) {
            return loadable;
        }
    }

    const bool changed =
        slot >= overrideMaterials_.Size() || !(overrideMaterials_[slot] == material);
    // 상태 배열을 먼저 늘린다(할당 실패면 값을 바꾸지 않는다).
    if (registered && changed) {
        if (auto sized = SizeMaterialSlots(slot + 1); !sized) {
            return sized;
        }
    }

    if (auto assigned = AssignSlot(overrideMaterials_, slot, material); !assigned) {
        return assigned;
    }

    if (ReleaseRuntimeMaterialSlot(slot)) {
        MarkRenderStateDirtyIfPresent();
    }

    if (!registered || !changed || slot >= ComponentMaterialSlotCount) {
        return Result<void>::Success();
    }

    // 옛 요청을 놓고 새 머티리얼을 요청한다. 받은 값은 새 값이 올 때까지 둔다(질량은 그대로).
    ReleaseMaterialSlot(slot);
    const uint8 previous = overrideSlotStates_[slot];
    const bool hadValue = previous == StateValue(MaterialSlotState::Resolved) ||
                          previous == StateValue(MaterialSlotState::PendingKeep);
    if (overrideMaterials_[slot].IsNull()) {
        overrideSlotStates_[slot] = StateValue(MaterialSlotState::Unset);
        overrideSlotMaterials_[slot] = BodyMaterial{};
    } else {
        overrideSlotStates_[slot] =
            StateValue(hadValue ? MaterialSlotState::PendingKeep : MaterialSlotState::Pending);
        RequestMaterialSlot(slot);
    }

    // null로 지웠거나 요청이 곧바로 실패했으면 기다림을 풀거나 접촉 값을 바꾼다.
    OnMaterialSlotChanged();
    return Result<void>::Success();
}

RuntimeMaterialId MeshComponent::RuntimeMaterial(int32 index) const noexcept {
    return index >= 0 && static_cast<usize>(index) < runtimeMaterials_.Size()
               ? runtimeMaterials_[static_cast<usize>(index)]
               : RuntimeMaterialId{};
}

bool MeshComponent::ReleaseRuntimeMaterialSlot(usize index) noexcept {
    if (index >= runtimeMaterials_.Size() || runtimeMaterials_[index].IsNull()) {
        return false;
    }

    // World가 내려가며 접점이 먼저 떼어졌으면 값도 함께 사라졌다.
    if (HasWorld()) {
        if (RenderMaterialScene* scene = GetWorld().GetRenderMaterialScene()) {
            scene->ReleaseRuntimeMaterial(runtimeMaterials_[index]);
        }
    }

    runtimeMaterials_[index] = RuntimeMaterialId{};
    return true;
}

Result<void> MeshComponent::SetRuntimeMaterial(int32 index, RuntimeMaterialId material) noexcept {
    if (index < 0 || index >= MaxMaterialSlots || material.IsNull()) {
        return component_checks::Invalid();
    }

    RenderMaterialScene* scene =
        HasWorld() && IsRegistered() ? GetWorld().GetRenderMaterialScene() : nullptr;
    if (scene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (RuntimeMaterial(index) == material) {
        return Result<void>::Success();
    }

    const usize slot = static_cast<usize>(index);
    if (auto loadable = CheckLoadableMaterialSlot(slot); !loadable) {
        return loadable;
    }

    // 새 사용자와 자리를 먼저 갖춘다(실패하면 값은 그대로다).
    if (auto added = scene->AddRuntimeMaterialUser(material); !added) {
        return added;
    }

    while (runtimeMaterials_.Size() <= slot) {
        if (auto pushed = runtimeMaterials_.TryPushBack(RuntimeMaterialId{}); !pushed) {
            scene->ReleaseRuntimeMaterial(material);
            return Result<void>::Failure(pushed.Error());
        }
    }

    // override를 부모로 둔다. 앞 런타임 머티리얼은 SetMaterial이 놓는다.
    SoftObjectRef<MaterialBase> parent(overrideMaterials_.GetAllocator());
    parent.asset = scene->RuntimeMaterialParent(material);
    if (auto assigned = SetMaterial(index, parent); !assigned) {
        scene->ReleaseRuntimeMaterial(material);
        return assigned;
    }

    runtimeMaterials_[slot] = material;
    MarkRenderStateDirtyIfPresent();
    return Result<void>::Success();
}

Result<RuntimeMaterialId> MeshComponent::CreateRuntimeMaterial(int32 index,
                                                               AssetId source) noexcept {
    using Created = Result<RuntimeMaterialId>;
    if (index < 0 || index >= MaxMaterialSlots) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    RenderMaterialScene* scene =
        HasWorld() && IsRegistered() ? GetWorld().GetRenderMaterialScene() : nullptr;
    if (scene == nullptr) {
        return Created::Failure(ErrorCode::NotReady);
    }

    if (!source.IsNull()) {
        SoftObjectRef<MaterialBase> material(overrideMaterials_.GetAllocator());
        material.asset = source;
        if (auto assigned = SetMaterial(index, material); !assigned) {
            return Created::Failure(assigned.Error());
        }
    }

    const SceneMaterialRef current = RenderMaterial(static_cast<uint32>(index));
    if (current.IsRuntime()) {
        return Created::Success(current.runtime);
    }

    if (current.IsNull()) {
        return Created::Failure(ErrorCode::NotFound);
    }

    if (auto loadable = CheckLoadableMaterialSlot(static_cast<usize>(index)); !loadable) {
        return Created::Failure(loadable.Error());
    }

    auto created = scene->CreateRuntimeMaterial(current.asset);
    if (!created) {
        return created;
    }

    // 만든 쪽의 사용자는 이 컴포넌트가 잡은 뒤 놓는다(실패하면 함께 사라진다).
    auto assigned = SetRuntimeMaterial(index, created.Value());
    scene->ReleaseRuntimeMaterial(created.Value());
    return assigned ? Created::Success(created.Value()) : Created::Failure(assigned.Error());
}

template <class Set>
Result<void> MeshComponent::SetOnMaterials(Name parameter, RuntimeMaterialValueKind kind,
                                           const Set& set) noexcept {
    if (!parameter.IsValid() || parameter.IsNone()) {
        return component_checks::Invalid();
    }

    RenderMaterialScene* scene =
        HasWorld() && IsRegistered() ? GetWorld().GetRenderMaterialScene() : nullptr;
    const usize meshSlots = NumMaterials();
    const usize slots =
        overrideMaterials_.Size() > meshSlots ? overrideMaterials_.Size() : meshSlots;
    // 메시를 읽기 전에는 override가 있어도 메시 슬롯을 모른다. 일부 슬롯에만 넣고 성공이라 하지
    // 않는다.
    if (scene == nullptr || meshSlots == 0) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    Result<void> first = Result<void>::Success();
    for (usize slot = 0; slot < slots; ++slot) {
        const SceneMaterialRef current = RenderMaterial(static_cast<uint32>(slot));
        if (current.IsNull() || scene->FindParameter(current, parameter, kind) ==
                                    RuntimeMaterialParameterState::Missing) {
            continue;
        }

        auto material = CreateRuntimeMaterial(static_cast<int32>(slot));
        Result<void> applied =
            material ? set(*scene, material.Value()) : Result<void>::Failure(material.Error());
        if (!applied && first) {
            first = Move(applied);
        }
    }

    return first;
}

Result<void> MeshComponent::SetScalarOnMaterials(Name parameter, float value) noexcept {
    return SetOnMaterials(parameter, RuntimeMaterialValueKind::Scalar,
                          [&](RenderMaterialScene& scene, RuntimeMaterialId id) noexcept {
                              return scene.SetScalar(id, parameter, value,
                                                     RuntimeMaterialMissing::Ignore);
                          });
}

Result<void> MeshComponent::SetVectorOnMaterials(Name parameter,
                                                 const LinearColor& value) noexcept {
    return SetOnMaterials(parameter, RuntimeMaterialValueKind::Vector,
                          [&](RenderMaterialScene& scene, RuntimeMaterialId id) noexcept {
                              return scene.SetVector(id, parameter, value,
                                                     RuntimeMaterialMissing::Ignore);
                          });
}

SceneMaterialRef MeshComponent::RenderMaterial(uint32 slot) const noexcept {
    if (slot < runtimeMaterials_.Size() && !runtimeMaterials_[slot].IsNull()) {
        return runtimeMaterials_[slot];
    }

    if (slot < overrideMaterials_.Size() && !overrideMaterials_[slot].asset.IsNull()) {
        return overrideMaterials_[slot].asset;
    }

    return MeshSlotMaterial(slot);
}

void MeshComponent::OnMaterialSlotChanged() noexcept {
    if (materialsSettling_) {
        FinishMaterialSettling();
    } else {
        RefreshBodyContactMaterial();
    }
}

const BodyMaterial* MeshComponent::OverrideSlotBodyMaterial(usize index) const noexcept {
    if (index >= overrideSlotStates_.Size()) {
        return nullptr;
    }

    const uint8 state = overrideSlotStates_[index];
    if (state == StateValue(MaterialSlotState::Resolved) ||
        state == StateValue(MaterialSlotState::PendingKeep)) {
        return &overrideSlotMaterials_[index];
    }

    return nullptr;
}

Result<void> MeshComponent::ApplyOverrideMaterialPhysics(usize index, AssetId requested,
                                                         const BodyMaterial* material) noexcept {
    // 늦은 옛 요청이 새 override에 옛 값을 넣지 않게 지금 참조와 대조한다.
    if (index >= overrideMaterials_.Size() || index >= overrideSlotStates_.Size() ||
        requested.IsNull() || overrideMaterials_[index].asset != requested ||
        overrideMaterials_[index].objectPath.ByteCount() != 0) {
        return component_checks::Invalid();
    }

    if (material != nullptr && !IsValidBodyMaterial(*material)) {
        return component_checks::Invalid();
    }

    overrideSlotStates_[index] =
        StateValue(material != nullptr ? MaterialSlotState::Resolved : MaterialSlotState::Failed);
    overrideSlotMaterials_[index] = material != nullptr ? *material : BodyMaterial{};
    OnMaterialSlotChanged();
    return Result<void>::Success();
}

bool MeshComponent::IsMaterialLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    for (const uint8 state : overrideSlotStates_) {
        if (IsPendingState(state)) {
            return true;
        }
    }

    return false;
}

bool MeshComponent::IsReadyToStart() const noexcept {
    return !IsMaterialLoadPending() && PrimitiveComponent::IsReadyToStart();
}

Result<void> MeshComponent::OnRegister() noexcept {
    // 기반 등록(override 물리 재질 요청)보다 먼저 거부한다 — 등록 실패는 OnUnregister 없이
    // 정리되므로 요청을 남기지 않는다. 뒤쪽 null은 세지 않는다.
    usize used = overrideMaterials_.Size();
    while (used > 0 && overrideMaterials_[used - 1].IsNull()) {
        --used;
    }

    if (used > ComponentMaterialSlotCount) {
        LogContextScope context("World", GetWorld().Name());
        Log::Error(LogMaterialLoad,
                   "Mesh component #{Slot} has {Count} material overrides; at most {Limit} can be "
                   "loaded, so the component is not registered",
                   Handle().slot, static_cast<uint64>(used),
                   static_cast<uint64>(ComponentMaterialSlotCount));
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto sized = SizeMaterialSlots(overrideMaterials_.Size()); !sized) {
        return sized;
    }

    if (auto registered = PrimitiveComponent::OnRegister(); !registered) {
        return registered;
    }

    for (usize index = 0; index < overrideMaterials_.Size(); ++index) {
        overrideSlotMaterials_[index] = BodyMaterial{};
        if (overrideMaterials_[index].IsNull()) {
            overrideSlotStates_[index] = StateValue(MaterialSlotState::Unset);
            continue;
        }

        overrideSlotStates_[index] = StateValue(MaterialSlotState::Pending);
        RequestMaterialSlot(index);
        if (IsPendingState(overrideSlotStates_[index])) {
            materialsSettling_ = true;
        }
    }

    return Result<void>::Success();
}

void MeshComponent::OnUnregister() noexcept {
    for (usize index = 0; index < overrideSlotStates_.Size(); ++index) {
        ReleaseMaterialSlot(index);
    }

    for (usize index = 0; index < runtimeMaterials_.Size(); ++index) {
        (void)ReleaseRuntimeMaterialSlot(index);
    }

    runtimeMaterials_.Clear();
    overrideSlotStates_.Clear();
    overrideSlotMaterials_.Clear();
    materialsSettling_ = false;
    PrimitiveComponent::OnUnregister();
}

bool MeshComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    if (kind == SystemStateKind::Physics && materialsSettling_) {
        return false;
    }

    return PrimitiveComponent::WantsSystemState(kind);
}

Result<void> MeshComponent::CreateRenderPrimitive(bool hasMesh) noexcept {
    // 숨은 컴포넌트는 장면에 넣지 않는다 — 숨은 그림자 caster(castHiddenShadow)는 그림자만 그리게
    // 넣는다(UE ShouldComponentAddToScene, Renderer 26.7절). 숨어도 간접 조명에 기여하는 컴포넌트는
    // 아무것도 그리지 않게 넣어 거리장 장면만 채운다(Renderer 37.5b절).
    auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>();
    const bool hiddenCaster = CastsHiddenShadow() && CastsShadow() && CastsDynamicShadow();
    const bool hiddenContributor =
        AffectsIndirectLightingWhileHidden() && AffectsDynamicIndirectLighting();
    if (scene == nullptr || !(IsVisible() || hiddenCaster || hiddenContributor) || !hasMesh) {
        return Result<void>::Success();
    }

    auto added = scene->AddPrimitive(Handle());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    renderPrimitiveIndex_ = added.Value().slot.index;
    renderPrimitiveGeneration_ = added.Value().slot.generation;
    return Result<void>::Success();
}

void MeshComponent::DestroyRenderPrimitive() noexcept {
    if (renderPrimitiveGeneration_ != 0 && HasWorld()) {
        if (auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>()) {
            scene->RemovePrimitive(
                RenderPrimitiveId{SlotHandle{renderPrimitiveIndex_, renderPrimitiveGeneration_}});
        }
    }

    renderPrimitiveIndex_ = 0;
    renderPrimitiveGeneration_ = 0;
}

void MeshComponent::MarkRenderPrimitiveTransformDirty() noexcept {
    if (renderPrimitiveGeneration_ != 0 && HasWorld()) {
        if (auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>()) {
            scene->MarkTransformDirty(
                RenderPrimitiveId{SlotHandle{renderPrimitiveIndex_, renderPrimitiveGeneration_}});
        }
    }
}

void MeshComponent::MarkRenderPrimitiveSplineMeshDirty() noexcept {
    if (renderPrimitiveGeneration_ != 0 && HasWorld()) {
        if (auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>()) {
            scene->MarkSplineMeshDirty(
                RenderPrimitiveId{SlotHandle{renderPrimitiveIndex_, renderPrimitiveGeneration_}});
        }
    }
}

void MeshComponent::ResetSceneVelocity() noexcept {
    if (renderPrimitiveGeneration_ != 0 && HasWorld()) {
        if (auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>()) {
            scene->ResetSceneVelocity(
                RenderPrimitiveId{SlotHandle{renderPrimitiveIndex_, renderPrimitiveGeneration_}});
        }
    }
}

void MeshComponent::MarkRenderPrimitiveLodDirty() noexcept {
    if (renderPrimitiveGeneration_ != 0 && HasWorld()) {
        if (auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>()) {
            scene->MarkLodDirty(
                RenderPrimitiveId{SlotHandle{renderPrimitiveIndex_, renderPrimitiveGeneration_}});
        }
    }
}

Result<void> MeshComponent::SizeMaterialSlots(usize count) noexcept {
    while (overrideSlotStates_.Size() < count) {
        if (!overrideSlotStates_.TryPushBack(StateValue(MaterialSlotState::Unset)) ||
            !overrideSlotMaterials_.TryPushBack(BodyMaterial{})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

void MeshComponent::FinishMaterialSettling() noexcept {
    for (const uint8 state : overrideSlotStates_) {
        if (IsPendingState(state)) {
            return;
        }
    }

    materialsSettling_ = false;
    RefreshBodyMaterial();
    CreateDeferredBody();
}

void MeshComponent::RequestMaterialSlot(usize index) noexcept {
    const SoftObjectRef<MaterialBase>& material = overrideMaterials_[index];
    const auto fail = [&]() noexcept {
        overrideSlotStates_[index] = StateValue(MaterialSlotState::Failed);
    };

    LogContextScope context("World", GetWorld().Name());
    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(메시 로드와 같다 — 33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogMaterialLoad,
                         "Mesh component #{Slot} material {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager ({Code})",
                         Handle().slot, material.asset, DiagPhysMaterialUnresolved);
        }

        fail();
        return;
    }

    if (material.objectPath.ByteCount() != 0) {
        Log::Warning(LogMaterialLoad,
                     "Mesh component #{Slot} material {Asset} is not loaded: sub-object paths are "
                     "not supported ({Code})",
                     Handle().slot, material.asset, DiagPhysMaterialUnresolved);
        fail();
        return;
    }

    auto requested =
        loader->Request(Handle(), ComponentMaterialSlotFirst + static_cast<uint32>(index),
                        material.asset, GeneratedType<MaterialBase>::Id(), &OnMaterialReady);
    if (!requested) {
        Log::Warning(LogMaterialLoad,
                     "Mesh component #{Slot} material {Asset} could not be requested: {Error} "
                     "({Code})",
                     Handle().slot, material.asset, ErrorCodeName(requested.Error()),
                     DiagPhysMaterialUnresolved);
        fail();
    }
}

void MeshComponent::ReleaseMaterialSlot(usize index) noexcept {
    // OnUnregister에서는 World가 이미 등록 마커를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentMaterialSlotFirst + static_cast<uint32>(index));
    }
}

void MeshComponent::OnMaterialReady(const ComponentAssetReady& ready) noexcept {
    // 1) 에셋 범위에서 머티리얼 사슬의 물리 재질 값을 읽는다(사슬·물리 재질은 hard라 상주).
    ErrorCode error = ready.error;
    BodyMaterial value;
    if (error == ErrorCode::None) {
        auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = ready.manager->Registry();
            auto physical =
                ResolveMaterialPhysicalMaterial(registry, registry.OwnerAccess(), object);
            if (!physical) {
                error = physical.Error();
                return;
            }

            // 물리 재질이 없으면 엔진 기본 물리 재질(기본 재질 값)이다(UE GetPhysicalMaterial).
            if (!physical.Value().IsNull()) {
                if (auto read = ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(),
                                                         physical.Value(), value);
                    !read) {
                    error = read.Error();
                }
            }
        });
        if (!opened) {
            error = opened.Error();
        }
    }

    if (error != ErrorCode::None && ready.refreshed) {
        // 새 판을 읽지 못했다. 옛 값을 그대로 쓴다.
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    const usize index = ready.slot - ComponentMaterialSlotFirst;
    (void)ready.world->With<MeshComponent>(ready.component, [&](MeshComponent& component) noexcept {
        if (error != ErrorCode::None) {
            LogContextScope context("World", ready.world->Name());
            Log::Warning(LogMaterialLoad,
                         "Mesh component #{Slot} material {Asset} physical material is not used: "
                         "{Error} ({Code})",
                         ready.component.slot, ready.asset, ErrorCodeName(error),
                         DiagPhysMaterialUnresolved);
        }

        const BodyMaterial* material = error == ErrorCode::None ? &value : nullptr;
        if (auto applied = component.ApplyOverrideMaterialPhysics(index, ready.asset, material);
            !applied) {
            // loader serial이 늦은 통지를 이미 거르므로 실패면 계약 위반이다(ERD77).
            Log::Error(LogMaterialLoad, "Material {Asset} was rejected by mesh component: {Error}",
                       ready.asset, ErrorCodeName(applied.Error()));
        }
    });
}

Result<void>
MeshComponent::SetOverlayMaterial(const SoftObjectRef<MaterialBase>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    if (overlayMaterial_ == material) {
        return Result<void>::Success();
    }

    if (auto assigned = overlayMaterial_.TryAssign(material); !assigned) {
        return assigned;
    }

    MarkRenderStateDirtyIfPresent();
    return Result<void>::Success();
}

const SoftObjectRef<MaterialBase>* MeshComponent::SlotOverlayMaterial(int32 slot) const noexcept {
    if (slot < 0 || static_cast<usize>(slot) >= materialSlotsOverlayMaterial_.Size()) {
        return nullptr;
    }

    return &materialSlotsOverlayMaterial_[static_cast<usize>(slot)];
}

Result<void>
MeshComponent::SetSlotOverlayMaterial(int32 slot,
                                      const SoftObjectRef<MaterialBase>& material) noexcept {
    // UE SetOverlayMaterial(MeshComponent.cpp:369)은 있는 원소는 쓰고 slot < GetNumMaterials일 때만
    // 늘린다.
    const bool exists =
        slot >= 0 && static_cast<usize>(slot) < materialSlotsOverlayMaterial_.Size();
    if (slot < 0 || (!exists && static_cast<usize>(slot) >= SlotOverlayLimit())) {
        return component_checks::Invalid();
    }

    return AssignSlot(materialSlotsOverlayMaterial_, static_cast<usize>(slot), material);
}

Result<void> MeshComponent::SetOverlayMaterialMaxDrawDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    Change(overlayMaterialMaxDrawDistance_, distance);
    return Result<void>::Success();
}

Result<void> MeshComponent::AssignSlot(Array<SoftObjectRef<MaterialBase>>& slots, usize index,
                                       const SoftObjectRef<MaterialBase>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    if (index < slots.Size() && slots[index] == material) {
        return Result<void>::Success();
    }

    // 할당할 수 있는 것을 먼저 모두 마친다(실패하면 배열·값이 그대로다).
    Allocator& allocator = slots.GetAllocator();
    auto copy = material.TryClone(allocator);
    if (!copy) {
        return Result<void>::Failure(copy.Error());
    }

    if (auto reserved = slots.TryReserve(index + 1); !reserved) {
        return reserved;
    }

    while (slots.Size() <= index) {
        (void)slots.TryPushBack(SoftObjectRef<MaterialBase>(allocator));
    }

    slots[index] = Move(copy.Value());
    MarkRenderStateDirtyIfPresent();
    return Result<void>::Success();
}

} // namespace rocks
