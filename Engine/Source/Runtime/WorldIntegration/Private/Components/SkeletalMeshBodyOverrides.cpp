#include <Collision/BodyMaterial.h>
#include <Collision/BodySettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <Meta/GeneratedType.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Platform/Atomics.h>
#include <World/ComponentValueChecks.h>
#include <World/World.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.generated.h>
#include <WorldIntegration/Components/SkeletalMeshComponent.h>
#include <WorldIntegration/Physics/PhysicsAssetShared.h>

// physics asset body override 물리 재질 요청·해석이다(Docs/Design/PhysicsModule 9.9.12절 PH9e13b —
// UE FBodyInstance::PhysMaterialOverride, GetSimplePhysicalMaterial의 첫 순서).
namespace rocks {

namespace {

constexpr LogCategory LogSkeletalBodyOverride{"WorldIntegration.SkeletalPhysics"};

// 서로 다른 override 에셋마다의 상태 값이다.
enum class BodyOverrideState : uint8 {
    Pending = 0,
    Resolved = 1,
    Failed = 2,
};

constexpr uint8 BodyOverrideStateValue(BodyOverrideState state) noexcept {
    return static_cast<uint8>(state);
}

} // namespace

void SkeletalMeshComponent::SyncBodyOverrides(bool isRegistering) noexcept {
    // 등록했거나 등록하는 중에만 지금 physics asset의 override를 요청한다(해제·등록 전은 비운다).
    // OnRegister 안에서는 IsRegistered()가 아직 거짓이다.
    SharedPtr<const PhysicsAssetShared> asset = IsRegistered() || isRegistering
                                                    ? PhysicsAssetSource()
                                                    : SharedPtr<const PhysicsAssetShared>{};
    if (asset.Get() == bodyOverrideSource_.Get()) {
        return;
    }

    ReleaseBodyOverrides();
    bodyOverrideSource_ = Move(asset);
    if (!bodyOverrideSource_) {
        return;
    }

    const PhysicsAssetShared& physics = *bodyOverrideSource_;
    LogContextScope context("World", GetWorld().Name());
    if (!bodyOverrideIndices_.TryReserve(physics.bodies.Size()) ||
        !bodyOverrideAssets_.TryReserve(ComponentBodyOverrideSlotCount) ||
        !bodyOverrideValues_.TryReserve(ComponentBodyOverrideSlotCount) ||
        !bodyOverrideStates_.TryReserve(ComponentBodyOverrideSlotCount)) {
        Log::Warning(LogSkeletalBodyOverride,
                     "Skeletal mesh component #{Slot} body physical material overrides are not "
                     "used: out of memory ({Code})",
                     Handle().slot, DiagPhysMaterialUnresolved);
        bodyOverrideIndices_.Clear();
        return;
    }

    // 1) body마다 서로 다른 override 에셋 번호를 정한다(같은 재질 body는 값을 나눈다).
    for (usize bodyIndex = 0; bodyIndex < physics.bodies.Size(); ++bodyIndex) {
        const PhysicsAssetBodyShared& body = physics.bodies[bodyIndex];
        const SoftObjectRef<Object>& reference = body.settings.physMaterialOverride;
        int32 found = NoBodyOverride;
        if (!reference.IsNull() && reference.objectPath.ByteCount() != 0) {
            Log::Warning(LogSkeletalBodyOverride,
                         "Skeletal mesh component #{Slot} body {Body} physical material override "
                         "{Asset} is not loaded: sub-object paths are not supported ({Code})",
                         Handle().slot, static_cast<uint64>(bodyIndex), reference.asset,
                         DiagPhysMaterialUnresolved);
        } else if (!reference.IsNull()) {
            for (usize index = 0; index < bodyOverrideAssets_.Size(); ++index) {
                if (bodyOverrideAssets_[index] == reference.asset) {
                    found = static_cast<int32>(index);
                    break;
                }
            }

            if (found == NoBodyOverride &&
                bodyOverrideAssets_.Size() < ComponentBodyOverrideSlotCount) {
                found = static_cast<int32>(bodyOverrideAssets_.Size());
                // 용량을 앞에서 잡았다.
                (void)bodyOverrideAssets_.TryPushBack(reference.asset);
                (void)bodyOverrideValues_.TryPushBack(BodyMaterial{});
                (void)bodyOverrideStates_.TryPushBack(
                    BodyOverrideStateValue(BodyOverrideState::Pending));
            } else if (found == NoBodyOverride) {
                Log::Warning(LogSkeletalBodyOverride,
                             "Skeletal mesh component #{Slot} body {Body} physical material "
                             "override {Asset} is not loaded: more than {Limit} different "
                             "overrides ({Code})",
                             Handle().slot, static_cast<uint64>(bodyIndex), reference.asset,
                             static_cast<uint64>(ComponentBodyOverrideSlotCount),
                             DiagPhysMaterialUnresolved);
            }
        }

        (void)bodyOverrideIndices_.TryPushBack(found);
    }

    if (bodyOverrideAssets_.IsEmpty()) {
        return;
    }

    // 2) 에셋마다 요청한다(통지는 Request 안에서 오지 않는다 — 33.4절).
    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    for (usize index = 0; index < bodyOverrideAssets_.Size(); ++index) {
        if (loader == nullptr || loader->Manager() == nullptr) {
            // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(override 머티리얼과 같다).
            static uint32 reported = 0;
            if (platform::AtomicExchange(&reported, 1u) == 0) {
                Log::Warning(LogSkeletalBodyOverride,
                             "Skeletal mesh component #{Slot} body physical material override "
                             "{Asset} is not loaded: the world has no ComponentAssetLoader bound "
                             "to an AssetManager ({Code})",
                             Handle().slot, bodyOverrideAssets_[index], DiagPhysMaterialUnresolved);
            }

            bodyOverrideStates_[index] = BodyOverrideStateValue(BodyOverrideState::Failed);
            continue;
        }

        auto requested =
            loader->Request(Handle(), ComponentBodyOverrideSlotFirst + static_cast<uint32>(index),
                            bodyOverrideAssets_[index], GeneratedType<PhysicalMaterial>::Id(),
                            &OnBodyOverrideReady);
        if (!requested) {
            Log::Warning(LogSkeletalBodyOverride,
                         "Skeletal mesh component #{Slot} body physical material override {Asset} "
                         "could not be requested: {Error} ({Code})",
                         Handle().slot, bodyOverrideAssets_[index],
                         ErrorCodeName(requested.Error()), DiagPhysMaterialUnresolved);
            bodyOverrideStates_[index] = BodyOverrideStateValue(BodyOverrideState::Failed);
        }
    }
}

void SkeletalMeshComponent::ReleaseBodyOverrides() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (HasWorld()) {
        if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
            for (usize index = 0; index < bodyOverrideAssets_.Size(); ++index) {
                loader->Release(Handle(),
                                ComponentBodyOverrideSlotFirst + static_cast<uint32>(index));
            }
        }
    }

    bodyOverrideAssets_.Clear();
    bodyOverrideValues_.Clear();
    bodyOverrideStates_.Clear();
    bodyOverrideIndices_.Clear();
    bodyOverrideSource_.Reset();
}

bool SkeletalMeshComponent::IsBodyOverrideLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    for (const uint8 state : bodyOverrideStates_) {
        if (state == BodyOverrideStateValue(BodyOverrideState::Pending)) {
            return true;
        }
    }

    return false;
}

Result<void>
SkeletalMeshComponent::ApplyBodyOverrideMaterial(usize index, AssetId requested,
                                                 const BodyMaterial* material) noexcept {
    // 늦은 옛 요청이 새 physics asset에 옛 값을 넣지 않게 지금 에셋과 대조한다.
    if (index >= bodyOverrideAssets_.Size() || requested.IsNull() ||
        bodyOverrideAssets_[index] != requested) {
        return component_checks::Invalid();
    }

    if (material != nullptr && !IsValidBodyMaterial(*material)) {
        return component_checks::Invalid();
    }

    bodyOverrideStates_[index] = BodyOverrideStateValue(
        material != nullptr ? BodyOverrideState::Resolved : BodyOverrideState::Failed);
    bodyOverrideValues_[index] = material != nullptr ? *material : BodyMaterial{};
    if (HasSystemState(SystemStateKind::Physics)) {
        // 물리 상태가 이미 있으면(실패 뒤 늦은 값) 모든 body 재질을 다시 넣는다(UE
        // UpdatePhysicalMaterials).
        OnBodyMaterialRefreshed();
    } else {
        // 모두 왔으면 기다리던 래그돌을 만든다(아직 기다리면 WantsSystemState가 거짓이라 무동작).
        CreateDeferredBody();
    }

    return Result<void>::Success();
}

const BodyMaterial* SkeletalMeshComponent::BodyOverrideMaterial(usize body) const noexcept {
    // 요청한 physics asset이 지금 것일 때만 쓴다(바뀐 직후 맞추기 전 값을 쓰지 않는다).
    if (bodyOverrideSource_.Get() != GetPhysicsAsset() || body >= bodyOverrideIndices_.Size()) {
        return nullptr;
    }

    const int32 index = bodyOverrideIndices_[body];
    if (index == NoBodyOverride || bodyOverrideStates_[static_cast<usize>(index)] !=
                                       BodyOverrideStateValue(BodyOverrideState::Resolved)) {
        return nullptr;
    }

    return &bodyOverrideValues_[static_cast<usize>(index)];
}

void SkeletalMeshComponent::OnPhysicsAssetChanged() noexcept {
    // 필요 본에 body의 본이 들어간다(UE SetPhysicsAsset의 bRequiredBonesUpToDate = false).
    clipRequiredLod_ = NoClipRequiredLod;
    SyncBodyOverrides();
}

void SkeletalMeshComponent::OnBodyOverrideReady(const ComponentAssetReady& ready) noexcept {
    // 1) 에셋 범위에서 물리 재질 값을 읽는다(33.4절 — 에셋 객체와 World 객체는 범위가 겹치지
    // 않게).
    ErrorCode error = ready.error;
    BodyMaterial value;
    if (error == ErrorCode::None) {
        auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = ready.manager->Registry();
            if (auto read =
                    ReadPhysicalBodyMaterial(registry, registry.OwnerAccess(), object, value);
                !read) {
                error = read.Error();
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
    const usize index = ready.slot - ComponentBodyOverrideSlotFirst;
    (void)ready.world->With<SkeletalMeshComponent>(
        ready.component, [&](SkeletalMeshComponent& component) noexcept {
            if (error != ErrorCode::None) {
                LogContextScope context("World", ready.world->Name());
                Log::Warning(LogSkeletalBodyOverride,
                             "Skeletal mesh component #{Slot} body physical material override "
                             "{Asset} is not used: {Error} ({Code})",
                             ready.component.slot, ready.asset, ErrorCodeName(error),
                             DiagPhysMaterialUnresolved);
            }

            const BodyMaterial* material = error == ErrorCode::None ? &value : nullptr;
            if (auto applied = component.ApplyBodyOverrideMaterial(index, ready.asset, material);
                !applied) {
                // loader serial이 늦은 통지를 이미 거르므로 실패면 계약 위반이다(ERD77).
                Log::Error(LogSkeletalBodyOverride,
                           "Body physical material override {Asset} was rejected by skeletal "
                           "mesh component #{Slot}: {Error}",
                           ready.asset, ready.component.slot, ErrorCodeName(applied.Error()));
            }
        });
}

} // namespace rocks
