#include <Collision/BodySettings.generated.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Meta/GeneratedType.h>
#include <Mesh/StaticMesh/StaticMeshValidation.h>
#include <Platform/Atomics.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

// 정적 메시 컴포넌트다(Docs/Design/EngineRuntime 30.3절, D2b). 메시 로드는 33장
// ComponentAssetLoader다. 렌더·충돌 연결은 30.6절이다.
namespace rocks {

namespace {

constexpr LogCategory LogStaticMeshLoad{"WorldIntegration.StaticMeshLoad"};

} // namespace

static_assert(MeshComponent::MaxMaterialSlots == static_cast<int32>(StaticMeshMaxMaterialSlots),
              "MeshComponent slot limit must match the static mesh material slot limit");

Result<void> ReadStaticMeshLoadInfo(const StaticMesh& mesh, StaticMeshLoadInfo& out) noexcept {
    const MeshBounds bounds = StaticMeshExtendedBounds(mesh);
    StaticMeshLoadInfo info;
    info.bounds.origin = (bounds.box.min + bounds.box.max) * 0.5;
    info.bounds.boxExtent = (bounds.box.max - bounds.box.min) * 0.5;
    info.bounds.sphereRadius = bounds.sphereRadius;
    info.materialSlotCount = mesh.materialSlots.Size();
    out = Move(info);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetStaticMesh(const SoftObjectRef<StaticMesh>& mesh) noexcept {
    if (auto valid = mesh.Validate(); !valid) {
        return valid;
    }

    if (staticMesh_ == mesh) {
        return Result<void>::Success();
    }

    // UE SetStaticMesh(StaticMeshComponent.cpp:2370) — 게임이 시작된 Static 컴포넌트는 바꾸지
    // 않는다.
    if (auto allowed = CheckDynamicDataChange("staticMesh", false); !allowed) {
        return allowed;
    }

    if (auto assigned = staticMesh_.TryAssign(mesh); !assigned) {
        return assigned;
    }

    // 옛 요청을 놓고 사본을 지운 뒤 새 메시를 요청한다(33.3절 3 — 등록된 동안만).
    ReleaseMeshLoad();
    ClearLoadedMeshInfo();
    MarkRenderStateDirtyIfPresent();
    if (IsRegistered()) {
        RequestMeshLoad();
    }

    return Result<void>::Success();
}

Result<void> StaticMeshComponent::ApplyLoadedMeshInfo(AssetId requested,
                                                      StaticMeshLoadInfo&& info) noexcept {
    // 늦게 끝난 옛 요청이 새 메시에 옛 사본을 붙이지 않게 지금 참조(경로 없는 대표 에셋)와
    // 대조한다(ERD64).
    if (requested.IsNull() || staticMesh_.asset != requested ||
        staticMesh_.objectPath.ByteCount() != 0) {
        return component_checks::Invalid();
    }

    loadedMesh_ = Move(info);
    loadedMeshInfo_ = true;
    OnLoadedMeshChanged();
    return Result<void>::Success();
}

void StaticMeshComponent::ClearLoadedMeshInfo() noexcept {
    if (!loadedMeshInfo_) {
        return;
    }

    loadedMeshInfo_ = false;
    loadedMesh_ = StaticMeshLoadInfo{};
    OnLoadedMeshChanged();
}

void StaticMeshComponent::OnLoadedMeshChanged() noexcept {
    // UE SetStaticMesh(StaticMeshComponent.cpp:2407·2414·2418·2427): bounds 갱신, 렌더 상태가
    // 있으면 표시·없으면 다시 만들기, 물리 상태 다시 만들기(없던 상태도 원하면 만든다 — 메시가
    // 들어와 형상이 생긴 경우, 33.4절). 등록 전·해제 뒤에는 RecreateSystemStateNow가 무동작이다.
    InvalidateBounds();
    if (HasSystemState(SystemStateKind::Render) || !WantsSystemState(SystemStateKind::Render)) {
        MarkRenderStateDirtyIfPresent();
    } else {
        RecreateLoadedMeshState(SystemStateKind::Render);
    }

    RecreateLoadedMeshState(SystemStateKind::Physics);
}

void StaticMeshComponent::RecreateLoadedMeshState(SystemStateKind kind) noexcept {
    if (auto recreated = RecreateSystemStateNow(kind); !recreated) {
        Log::Warning(
            LogStaticMeshLoad, "Static mesh {Asset} system state {Kind} was not recreated: {Error}",
            staticMesh_.asset, static_cast<uint32>(kind), ErrorCodeName(recreated.Error()));
    }
}

bool StaticMeshComponent::IsMeshLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), StaticMeshAssetSlot);
}

Result<void> StaticMeshComponent::OnRegister() noexcept {
    if (auto registered = MeshComponent::OnRegister(); !registered) {
        return registered;
    }

    RequestMeshLoad();
    return Result<void>::Success();
}

void StaticMeshComponent::OnUnregister() noexcept {
    ReleaseMeshLoad();
    ClearLoadedMeshInfo();
    MeshComponent::OnUnregister();
}

void StaticMeshComponent::RequestMeshLoad() noexcept {
    if (staticMesh_.IsNull()) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // loader가 없거나 AssetManager에 묶이지 않은 것은 호스트 구성 문제라 프로세스에서 처음
        // 한 번만 남긴다(33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogStaticMeshLoad,
                         "Static mesh {Asset} is not loaded: the world has no ComponentAssetLoader "
                         "bound to an AssetManager",
                         staticMesh_.asset);
        }

        return;
    }

    if (staticMesh_.objectPath.ByteCount() != 0) {
        Log::Warning(LogStaticMeshLoad,
                     "Static mesh {Asset} is not loaded: sub-object paths are not supported",
                     staticMesh_.asset);
        return;
    }

    auto requested = loader->Request(Handle(), StaticMeshAssetSlot, staticMesh_.asset,
                                     GeneratedType<StaticMesh>::Id(), &OnMeshReady);
    if (!requested) {
        Log::Warning(LogStaticMeshLoad, "Static mesh {Asset} could not be requested: {Error}",
                     staticMesh_.asset, ErrorCodeName(requested.Error()));
    }
}

void StaticMeshComponent::ReleaseMeshLoad() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), StaticMeshAssetSlot);
    }
}

void StaticMeshComponent::OnMeshReady(const ComponentAssetReady& ready) noexcept {
    // 1) 에셋 범위에서 사본을 만든다(33.4절 — 에셋 객체와 World 객체는 범위가 겹치지 않게).
    ErrorCode error = ready.error;
    StaticMeshLoadInfo info;
    if (error == ErrorCode::None) {
        auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = ready.manager->Registry();
            auto mesh = registry.Resolve<StaticMesh>(registry.OwnerAccess(), object);
            if (!mesh) {
                error = mesh.Error();
                return;
            }

            auto value = mesh.Value().Get();
            if (!value) {
                error = value.Error();
                return;
            }

            if (auto read = ReadStaticMeshLoadInfo(*value.Value(), info); !read) {
                error = read.Error();
            }
        });
        if (!opened) {
            error = opened.Error();
        }
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<StaticMeshComponent>(
        ready.component, [&](StaticMeshComponent& component) noexcept {
            if (error != ErrorCode::None) {
                // 실패는 준비로 친다(사본 없이 시작 — UE의 메시 없는 컴포넌트, ERD78).
                Log::Warning(LogStaticMeshLoad, "Static mesh {Asset} failed to load: {Error}",
                             ready.asset, ErrorCodeName(error));
                return;
            }

            if (auto applied = component.ApplyLoadedMeshInfo(ready.asset, Move(info)); !applied) {
                // loader serial이 늦은 통지를 이미 거르므로 여기 오면 계약 위반이다(ERD77).
                Log::Error(LogStaticMeshLoad, "Static mesh {Asset} load copy was rejected: {Error}",
                           ready.asset, ErrorCodeName(applied.Error()));
            }
        });
}

Result<void> StaticMeshComponent::SetForcedLodModel(int32 model) noexcept {
    if (model < 0) {
        return component_checks::Invalid();
    }

    Change(forcedLodModel_, model);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetMinLod(int32 lod) noexcept {
    if (lod < 0) {
        return component_checks::Invalid();
    }

    Change(minLod_, lod);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetWorldPositionOffsetDisableDistance(int32 distance) noexcept {
    if (distance < 0) {
        return component_checks::Invalid();
    }

    Change(worldPositionOffsetDisableDistance_, distance);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetNanitePixelProgrammableDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    Change(nanitePixelProgrammableDistance_, distance);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetOverriddenLightMapRes(int32 resolution) noexcept {
    if (resolution < MinOverriddenLightMapRes || resolution > MaxOverriddenLightMapRes ||
        resolution % OverriddenLightMapResAlignment != 0) {
        return component_checks::Invalid();
    }

    Change(overriddenLightMapRes_, resolution);
    return Result<void>::Success();
}

Result<void>
StaticMeshComponent::SetDistanceFieldIndirectShadowMinVisibility(float visibility) noexcept {
    if (!component_checks::InRange(visibility, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    Change(distanceFieldIndirectShadowMinVisibility_, visibility);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetDistanceFieldSelfShadowBias(float bias) noexcept {
    if (!component_checks::NonNegative(bias)) {
        return component_checks::Invalid();
    }

    Change(distanceFieldSelfShadowBias_, bias);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetSubDivisionStepSize(int32 step) noexcept {
    if (step < MinSubDivisionStepSize || step > MaxSubDivisionStepSize) {
        return component_checks::Invalid();
    }

    Change(subDivisionStepSize_, step);
    return Result<void>::Success();
}

Result<void> StaticMeshComponent::SetStreamingDistanceMultiplier(float multiplier) noexcept {
    if (!component_checks::NonNegative(multiplier)) {
        return component_checks::Invalid();
    }

    Change(streamingDistanceMultiplier_, multiplier);
    return Result<void>::Success();
}

ComponentBounds StaticMeshComponent::CalcBounds(const Transform& world) const noexcept {
    ComponentBounds local;
    if (!TryLocalBounds(local)) {
        return MeshComponent::CalcBounds(world);
    }

    return TransformComponentBounds(local, world.ToMatrix());
}

bool StaticMeshComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    if (!loadedMeshInfo_) {
        return false;
    }

    // UE는 TransformBy 뒤 extent·반지름에 BoundsScale을 곱한다. 두 변환이 extent에 선형이므로 지역
    // 값에 먼저 곱해도 같다(30.3절).
    const double scale = static_cast<double>(boundsScale_);
    local = loadedMesh_.bounds;
    local.boxExtent = local.boxExtent * scale;
    local.sphereRadius = local.sphereRadius * scale;
    return true;
}

} // namespace rocks
