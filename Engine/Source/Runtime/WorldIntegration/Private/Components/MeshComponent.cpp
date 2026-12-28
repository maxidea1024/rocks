#include <Base/Compiler.h>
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

#include "MeshSlotMaterialMask.h"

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

    if (!changed) {
        return Result<void>::Success();
    }

    if (registered && slot < ComponentMaterialSlotCount) {
        // 질량은 그대로다.
        RestartMaterialSlot(slot);
        // null로 지웠거나 요청이 곧바로 실패했으면 기다림을 풀거나 접촉 값을 바꾼다.
        OnMaterialSlotChanged();
    }

    return NotifyChanged<&MeshComponent::overrideMaterials_>();
}

Result<void> MeshComponent::TruncateOverrideMaterials(usize count) noexcept {
    const usize size = overrideMaterials_.Size();
    if (size <= count) {
        return Result<void>::Success();
    }

    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    if (auto removed = overrideMaterials_.TryRemoveAt(count, size - count); !removed) {
        return removed;
    }

    for (usize slot = count; slot < size; ++slot) {
        (void)ReleaseRuntimeMaterialSlot(slot);
    }

    if (IsRegistered()) {
        const usize states = overrideSlotStates_.Size();
        for (usize slot = count; slot < states; ++slot) {
            RestartMaterialSlot(slot);
        }

        if (count < states) {
            OnMaterialSlotChanged();
        }
    }

    MarkRenderStateDirtyIfPresent();
    return NotifyChanged<&MeshComponent::overrideMaterials_>();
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

void MeshComponent::RestartMaterialSlot(usize index) noexcept {
    ReleaseMaterialSlot(index);
    if (index >= overrideMaterials_.Size() || overrideMaterials_[index].IsNull()) {
        overrideSlotStates_[index] = StateValue(MaterialSlotState::Unset);
        overrideSlotMaterials_[index] = BodyMaterial{};
        overrideSlotMasks_[index].Reset();
        return;
    }

    const uint8 previous = overrideSlotStates_[index];
    const bool hadValue = previous == StateValue(MaterialSlotState::Resolved) ||
                          previous == StateValue(MaterialSlotState::PendingKeep);
    overrideSlotStates_[index] =
        StateValue(hadValue ? MaterialSlotState::PendingKeep : MaterialSlotState::Pending);
    RequestMaterialSlot(index);
}

void MeshComponent::OnOverrideMaterialsAssigned() noexcept {
    MarkRenderStateDirtyIfPresent();
    OnPhysicsFieldAssigned();
}

void MeshComponent::ApplyEditEffects(uint16 effects) noexcept {
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        SyncMaterialSlots();
    }

    PrimitiveComponent::ApplyEditEffects(effects);
}

void MeshComponent::SyncMaterialSlots() noexcept {
    // 등록 전이면 등록이 그때 값으로 요청한다.
    if (!IsRegistered()) {
        return;
    }

    if (auto sized = SizeMaterialSlots(
            math::Min(overrideMaterials_.Size(), static_cast<usize>(ComponentMaterialSlotCount)));
        !sized) {
        LogContextScope context("World", GetWorld().Name());
        Log::Warning(LogMaterialLoad,
                     "Mesh component #{Slot} edited material overrides could not be requested: "
                     "{Error}",
                     Handle().slot, ErrorCodeName(sized.Error()));
    }

    bool changed = false;
    for (usize index = 0; index < overrideSlotStates_.Size(); ++index) {
        const AssetId wanted =
            index < overrideMaterials_.Size() ? overrideMaterials_[index].asset : AssetId{};
        // 하위 객체 경로는 요청이 거부하고 알린다.
        const bool path = index < overrideMaterials_.Size() &&
                          overrideMaterials_[index].objectPath.ByteCount() != 0;
        if (overrideSlotRequests_[index] == wanted && !path) {
            continue;
        }

        // 새 override가 화면에 나오도록 그 자리의 런타임 머티리얼을 놓는다(SetMaterial과 같다).
        if (ReleaseRuntimeMaterialSlot(index)) {
            MarkRenderStateDirtyIfPresent();
        }

        RestartMaterialSlot(index);
        changed = true;
    }

    if (!changed) {
        return;
    }

    // body는 물리 효과가 다시 만든다. 여기서는 body를 만들 값과 기다림만 맞춘다.
    UpdateBodyMaterialValue();
    const bool pending = HasPendingMaterialSlot();
    materialsSettling_ = materialsSettling_ && pending;
    // 새 재질이 오면 밀도까지 반영하게 body를 한 번 더 만든다(UE는 편집마다 다시 등록한다).
    rebuildOnMaterials_ = pending;
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> MeshComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<MeshComponent>;
    if (field == Type::NotifyId<&MeshComponent::overrideMaterials_>()) {
        // UE CleanUpOverrideMaterials: 메시 슬롯보다 많은 override는 지운다(메시를 아직 모르면
        // 요청할 수 있는 수까지 둔다).
        const usize limit =
            math::Min(SlotOverlayLimit(), static_cast<usize>(ComponentMaterialSlotCount));
        if (overrideMaterials_.Size() <= limit) {
            return Result<void>::Success();
        }

        if (auto removed = overrideMaterials_.TryRemoveAt(limit, overrideMaterials_.Size() - limit);
            !removed) {
            return removed;
        }

        OnOverrideMaterialsAssigned();
        return NotifyChanged<&MeshComponent::overrideMaterials_>();
    }

    if (field == Type::NotifyId<&MeshComponent::materialSlotsOverlayMaterial_>()) {
        // UE CleanUpMaterialSlotsOverlayMaterial.
        const usize limit = SlotOverlayLimit();
        if (materialSlotsOverlayMaterial_.Size() <= limit) {
            return Result<void>::Success();
        }

        if (auto removed = materialSlotsOverlayMaterial_.TryRemoveAt(
                limit, materialSlotsOverlayMaterial_.Size() - limit);
            !removed) {
            return removed;
        }

        MarkRenderStateDirtyIfPresent();
        return NotifyChanged<&MeshComponent::materialSlotsOverlayMaterial_>();
    }

    if (field == Type::NotifyId<&MeshComponent::overlayMaterialMaxDrawDistance_>()) {
        return AssignOverlayMaterialMaxDrawDistance(
            math::Max(overlayMaterialMaxDrawDistance_, 0.0f));
    }

    return PrimitiveComponent::SettleEditedField(field);
}
#endif

void MeshComponent::OnMaterialSlotChanged() noexcept {
    if (materialsSettling_) {
        FinishMaterialSettling();
        return;
    }

    if (rebuildOnMaterials_ && !HasPendingMaterialSlot()) {
        rebuildOnMaterials_ = false;
        UpdateBodyMaterialValue();
        RebuildBody();
        return;
    }

    RefreshBodyContactMaterial();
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

SharedPtr<const TriangleMaterialMask>
MeshComponent::OverrideSlotMaterialMask(usize index) const noexcept {
    return OverrideSlotBodyMaterial(index) != nullptr ? overrideSlotMasks_[index]
                                                      : SharedPtr<const TriangleMaterialMask>();
}

Result<void>
MeshComponent::ApplyOverrideMaterialPhysics(usize index, AssetId requested,
                                            const BodyMaterial* material,
                                            SharedPtr<const TriangleMaterialMask> mask) noexcept {
    // 늦은 옛 요청이 새 override에 옛 값을 넣지 않게 요청해 둔 에셋과 대조한다. 편집한 참조는 미룬
    // 효과가 올 때 다시 요청하므로 그 사이의 결과는 요청한 에셋의 값으로 받는다.
    if (index >= overrideSlotStates_.Size() || requested.IsNull() ||
        overrideSlotRequests_[index] != requested) {
        return component_checks::Invalid();
    }

    if (material != nullptr && !IsValidBodyMaterial(*material)) {
        return component_checks::Invalid();
    }

    overrideSlotStates_[index] =
        StateValue(material != nullptr ? MaterialSlotState::Resolved : MaterialSlotState::Failed);
    overrideSlotMaterials_[index] = material != nullptr ? *material : BodyMaterial{};
    overrideSlotMasks_[index] =
        material != nullptr ? Move(mask) : SharedPtr<const TriangleMaterialMask>();
    OnMaterialSlotChanged();
    return Result<void>::Success();
}

bool MeshComponent::IsMaterialLoadPending() const noexcept {
    return HasWorld() && IsRegistered() && HasPendingMaterialSlot();
}

bool MeshComponent::HasPendingMaterialSlot() const noexcept {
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
        overrideSlotMasks_[index].Reset();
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
    overrideSlotMasks_.Clear();
    overrideSlotRequests_.Clear();
    materialsSettling_ = false;
    rebuildOnMaterials_ = false;
    PrimitiveComponent::OnUnregister();
}

bool MeshComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    if (kind == SystemStateKind::Physics && materialsSettling_) {
        return false;
    }

    return PrimitiveComponent::WantsSystemState(kind);
}

bool MeshComponent::WantsRenderPrimitive() const noexcept {
    // 숨은 컴포넌트는 장면에 넣지 않는다 — 숨은 그림자 caster(castHiddenShadow)는 그림자만 그리게
    // 넣는다(UE ShouldComponentAddToScene, Renderer 26.7절). 숨어도 간접 조명에 기여하는 컴포넌트는
    // 아무것도 그리지 않게 넣어 거리장 장면만 채운다(Renderer 37.5b절).
    const bool hiddenCaster = CastsHiddenShadow() && CastsShadow() && CastsDynamicShadow();
    const bool hiddenContributor =
        AffectsIndirectLightingWhileHidden() && AffectsDynamicIndirectLighting();
    if (!(IsVisible() || hiddenCaster || hiddenContributor)) {
        return false;
    }

    // 연결이 나중에 붙으면 장면이 모든 Render 상태를 다시 만들게 한다.
    const auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>();
    return scene != nullptr && scene->Connection() != nullptr;
}

Result<void> MeshComponent::CreateRenderPrimitive(bool hasMesh) noexcept {
    if (!hasMesh || !WantsRenderPrimitive()) {
        return Result<void>::Success();
    }

    auto* scene = GetWorld().GetSubsystem<RenderSceneSubsystem>();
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
    // 배열들의 길이가 어긋나지 않게 자리를 먼저 모두 잡는다.
    if (count <= overrideSlotStates_.Size()) {
        return Result<void>::Success();
    }

    if (!overrideSlotStates_.TryReserve(count) || !overrideSlotMaterials_.TryReserve(count) ||
        !overrideSlotMasks_.TryReserve(count) || !overrideSlotRequests_.TryReserve(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    while (overrideSlotStates_.Size() < count) {
        (void)overrideSlotStates_.TryPushBack(StateValue(MaterialSlotState::Unset));
        (void)overrideSlotMaterials_.TryPushBack(BodyMaterial{});
        (void)overrideSlotMasks_.TryPushBack(SharedPtr<const TriangleMaterialMask>());
        (void)overrideSlotRequests_.TryPushBack(AssetId{});
    }

    return Result<void>::Success();
}

void MeshComponent::FinishMaterialSettling() noexcept {
    if (HasPendingMaterialSlot()) {
        return;
    }

    materialsSettling_ = false;
    // body를 이제 만들므로 다시 만들 것이 없다.
    rebuildOnMaterials_ = false;
    RefreshBodyMaterial();
    CreateDeferredBody();
}

void MeshComponent::RequestMaterialSlot(usize index) noexcept {
    const SoftObjectRef<MaterialBase>& material = overrideMaterials_[index];
    // 하위 객체 경로는 요청하지 않는다(경로만 지운 편집이 다시 요청하게 비워 둔다).
    overrideSlotRequests_[index] =
        material.objectPath.ByteCount() == 0 ? material.asset : AssetId{};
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
    overrideSlotRequests_[index] = AssetId{};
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
    SharedPtr<const TriangleMaterialMask> mask;
    // 마스크를 쓰지 않는 컴포넌트면 텍셀을 읽지 않는다.
    bool readsMask = false;
    if (error == ErrorCode::None) {
        (void)ready.world->With<MeshComponent>(ready.component,
                                               [&](const MeshComponent& component) noexcept {
                                                   readsMask = component.UsesMaterialMasks();
                                               });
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
                    return;
                }
            }

            if (readsMask) {
                mask = ReadMeshSlotMaterialMask(MeshSlotMaskContext{registry, *ready.loader,
                                                                    *ready.allocator,
                                                                    LogMaterialLoad, ready.asset},
                                                object);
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
        if (auto applied =
                component.ApplyOverrideMaterialPhysics(index, ready.asset, material, mask);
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
    return NotifyChanged<&MeshComponent::overlayMaterial_>();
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

    if (exists && materialSlotsOverlayMaterial_[static_cast<usize>(slot)] == material) {
        return Result<void>::Success();
    }

    if (auto assigned =
            AssignSlot(materialSlotsOverlayMaterial_, static_cast<usize>(slot), material);
        !assigned) {
        return assigned;
    }

    return NotifyChanged<&MeshComponent::materialSlotsOverlayMaterial_>();
}

Result<void> MeshComponent::SetOverlayMaterialMaxDrawDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    return AssignOverlayMaterialMaxDrawDistance(distance);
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
