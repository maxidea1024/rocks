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

AssetId MeshComponent::RenderMaterialAsset(uint32 slot) const noexcept {
    const SoftObjectRef<MaterialBase>* material = OverrideMaterial(static_cast<int32>(slot));
    return material != nullptr ? material->asset : AssetId{};
}

Result<void> MeshComponent::SetMaterial(int32 index,
                                        const SoftObjectRef<MaterialBase>& material) noexcept {
    if (auto assigned = AssignOverrideMaterial(index, material); !assigned) {
        return assigned;
    }

    DropMaterialInstance(index);
    return Result<void>::Success();
}

void MeshComponent::DropMaterialInstance(int32 index) noexcept {
    const usize slot = static_cast<usize>(index);
    if (slot < materialInstances_.Size() && materialInstances_[slot]) {
        materialInstances_[slot].Reset();
        MarkRenderStateDirtyIfPresent();
    }
}

Result<void>
MeshComponent::SetMaterialInstance(int32 index,
                                   SharedPtr<SceneMaterialInstance> instance) noexcept {
    if (index < 0 || index >= MaxMaterialSlots) {
        return component_checks::Invalid();
    }

    if (!instance) {
        DropMaterialInstance(index);
        return Result<void>::Success();
    }

    // 할당할 수 있는 것을 먼저 마친다(실패하면 값이 그대로다).
    const usize slot = static_cast<usize>(index);
    if (slot >= materialInstances_.Size()) {
        if (auto sized = materialInstances_.TryResize(slot + 1); !sized) {
            return sized;
        }
    }

    if (materialInstances_[slot] == instance) {
        return Result<void>::Success();
    }

    // override가 이미 부모면 그대로 둔다(하위 경로까지 그대로인 참조를 다시 읽지 않는다).
    const SoftObjectRef<MaterialBase>* current = OverrideMaterial(index);
    if (current == nullptr || !(current->asset == instance->Parent())) {
        SoftObjectRef<MaterialBase> parent(overrideMaterials_.GetAllocator());
        parent.asset = instance->Parent();
        if (auto assigned = AssignOverrideMaterial(index, parent); !assigned) {
            return assigned;
        }
    }

    materialInstances_[slot] = Move(instance);
    MarkRenderStateDirtyIfPresent();
    return Result<void>::Success();
}

Result<SharedPtr<SceneMaterialInstance>>
MeshComponent::CreateMaterialInstance(int32 index) noexcept {
    using Created = Result<SharedPtr<SceneMaterialInstance>>;
    if (index < 0 || index >= MaxMaterialSlots) {
        return Created::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 slot = static_cast<uint32>(index);
    if (SharedPtr<SceneMaterialInstance> existing = MaterialInstance(slot)) {
        return Created::Success(Move(existing));
    }

    const AssetId parent = RenderMaterialAsset(slot);
    if (parent.IsNull()) {
        return Created::Failure(NumMaterials() == 0 ? ErrorCode::NotReady : ErrorCode::NotFound);
    }

    auto created = SceneMaterialInstance::TryCreate(parent);
    if (!created) {
        return created;
    }

    if (auto set = SetMaterialInstance(index, created.Value()); !set) {
        return Created::Failure(set.Error());
    }

    return created;
}

Result<void>
MeshComponent::AssignOverrideMaterial(int32 index,
                                      const SoftObjectRef<MaterialBase>& material) noexcept {
    if (index < 0 || index >= MaxMaterialSlots) {
        return component_checks::Invalid();
    }

    const usize slot = static_cast<usize>(index);
    const bool registered = IsRegistered();
    if (registered && slot >= ComponentMaterialSlotCount && !material.IsNull()) {
        LogContextScope context("World", GetWorld().Name());
        Log::Error(LogMaterialLoad,
                   "Mesh component #{Slot} material override {Index} exceeds the {Limit} loadable "
                   "material slots",
                   Handle().slot, static_cast<uint64>(slot),
                   static_cast<uint64>(ComponentMaterialSlotCount));
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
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

    // override를 직접 고친 뒤 다시 등록했으면(Inspector 편집) 다른 부모의 동적 머티리얼을 뺀다 —
    // 화면이 override와 같아야 한다.
    for (usize index = 0; index < materialInstances_.Size(); ++index) {
        SharedPtr<SceneMaterialInstance>& instance = materialInstances_[index];
        if (instance && (index >= overrideMaterials_.Size() ||
                         !(overrideMaterials_[index].asset == instance->Parent()))) {
            instance.Reset();
        }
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

void MeshComponent::OnTransformUpdated() noexcept {
    PrimitiveComponent::OnTransformUpdated();
    MarkRenderPrimitiveTransformDirty();
}

usize MeshComponent::NumMaterials() const noexcept {
    const SharedPtr<SceneMesh> mesh = RuntimeMesh();
    return mesh ? mesh->SectionCount() : 0;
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
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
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
