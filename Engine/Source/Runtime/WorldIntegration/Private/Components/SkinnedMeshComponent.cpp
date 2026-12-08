#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/MorphTargetWeights.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/BoxSphereBounds.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialBase.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.generated.h>
#include <Meta/GeneratedType.h>
#include <Platform/Atomics.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "MeshSlotRenderMaterial.h"

namespace rocks {

namespace {

constexpr LogCategory LogSkinnedMeshLoad{"WorldIntegration.SkinnedMeshLoad"};

// 컴포넌트 위치 상자(UE CalcBounds — FBoxSphereBounds(location, FVector(1), 1))의 크기다.
constexpr double ComponentLocationBoundsExtent = 1.0;

// 공유 사본 세대 번호의 다음 값이다(ERD109 — 0은 쓰지 않는다).
uint64 skinnedMeshSharedGenerations = 0;

// 슬롯 머티리얼 에셋 id를 읽는다(공용 도우미 — 30.3절과 같은 규칙, registry가 null이면 null).
// 오류: 할당 실패.
Result<void> ReadSkinnedSlotMaterials(ObjectRegistry* registry, const SkeletalMesh& mesh,
                                      SkinnedMeshShared& out) noexcept {
    if (auto reserved = out.renderSlotMaterials.TryReserve(mesh.materialSlots.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < mesh.materialSlots.Size(); ++index) {
        const ObjectHandle handle = mesh.materialSlots[index].material.Handle();
        // 용량을 앞에서 잡았다.
        (void)out.renderSlotMaterials.TryPushBack(
            registry != nullptr ? MeshSlotRenderMaterialAsset(*registry, handle) : AssetId{});
    }

    return Result<void>::Success();
}

// 렌더 몫(LOD 표·inverse bind)을 읽는다(38.5절). 오류: 할당 실패(그 오류), bulk를 읽지 못함
// (그 오류 — 호출자가 Warning 뒤 렌더 몫을 비운다).
Result<void> ReadSkinnedRenderData(const SkeletalMesh& mesh, const Package* package,
                                   SkinnedMeshShared& out) noexcept {
    const SkeletalMeshRenderData& render = mesh.renderData;
    if (render.lods.IsEmpty()) {
        return Result<void>::Success();
    }

    // 로드 검증(MeshAnimationAssets 6.7.1절 7 — PostLoad가 없어 소비자가 부른다): LOD 수·bone map·
    // 필요 본·morph 표·inverse bind 참조. 손상이면 렌더 몫만 버린다(호출자 Warning).
    MeshDiagnostic failure;
    if (auto valid = ValidateSkeletalMeshRenderData(render, mesh.bones.bones.Size(), &failure);
        !valid) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} render data is corrupt: {Error} ({Issue}, LOD {Lod}, "
                     "item {Item})",
                     mesh.Id(), ErrorCodeName(valid.Error()), MeshIssueName(failure.issue),
                     failure.index, failure.count);
        return valid;
    }

    if (package == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto bytes = package->BulkBytes(render.inverseBindMatrices);
    if (!bytes) {
        return Result<void>::Failure(bytes.Error());
    }

    const uint64 expected =
        static_cast<uint64>(mesh.bones.bones.Size()) * SkinnedInverseBindMatrixBytes;
    if (bytes.Value().Size() != expected) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (auto copied = out.inverseBindMatrices.TryAppend(bytes.Value()); !copied) {
        return copied;
    }

    if (auto reserved = out.lods.TryReserve(render.lods.Size()); !reserved) {
        return reserved;
    }

    for (const SkinnedRenderLod& source : render.lods) {
        SkinnedMeshLodInfo lod(out.lods.GetAllocator());
        if (!lod.requiredBones.TryAppend(source.requiredBones.View()) ||
            !lod.boneMap.TryAppend(source.boneMap.View()) ||
            !lod.morphTargets.TryAppend(source.morphTargets.View()) ||
            !lod.morphDriven.TryResize(source.morphTargets.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        MarkMorphDrivenTargets(lod.morphTargets.View(), out.morphCurves.View(),
                               lod.morphDriven.View());
        // 용량을 앞에서 잡았다.
        (void)out.lods.TryPushBack(Move(lod));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ReadSkinnedMeshShared(const SkeletalMesh& mesh, const Skeleton& skeleton,
                                   const Package* package, ObjectRegistry* registry,
                                   SkinnedMeshShared& out) noexcept {
    PoseSkeletonReport report(out.lods.GetAllocator());
    SkeletonDiagnostic failure;
    // BuildPoseSkeleton 전제(로드 검증 — 6.7.1절 7): 두 본 계층이 올바르다.
    if (auto valid = ValidateBoneHierarchy(mesh.bones, out.lods.GetAllocator(), &failure); !valid) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} bone hierarchy is corrupt: {Error} (bone {Index})",
                     mesh.Id(), ErrorCodeName(valid.Error()), static_cast<uint64>(failure.index));
        return valid;
    }

    if (auto valid = ValidateBoneHierarchy(skeleton.bones, out.lods.GetAllocator(), &failure);
        !valid) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} skeleton bone hierarchy is corrupt: {Error} (bone "
                     "{Index})",
                     mesh.Id(), ErrorCodeName(valid.Error()), static_cast<uint64>(failure.index));
        return valid;
    }

    if (auto built = BuildPoseSkeleton(mesh, skeleton, out.bones, report, &failure); !built) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} cannot bind its skeleton: {Error} (issue {Issue}, bone "
                     "{Index})",
                     mesh.Id(), ErrorCodeName(built.Error()), static_cast<uint32>(failure.issue),
                     static_cast<uint64>(failure.index));
        return built;
    }

    for (const PoseSkeletonWarning& warning : report.warnings) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} skeleton binding: {Kind} ({Index}, {Related})", mesh.Id(),
                     PoseSkeletonWarningName(warning.kind), static_cast<uint64>(warning.index),
                     static_cast<uint64>(warning.related));
    }

    const MeshBounds bounds = SkeletalMeshExtendedBounds(mesh);
    out.bounds.origin = (bounds.box.min + bounds.box.max) * 0.5;
    out.bounds.boxExtent = (bounds.box.max - bounds.box.min) * 0.5;
    out.bounds.sphereRadius = bounds.sphereRadius;
    out.meshMinLod = mesh.minLod.defaultValue;
    out.materialSlotCount = mesh.materialSlots.Size();
    if (auto slots = ReadSkinnedSlotMaterials(registry, mesh, out); !slots) {
        return slots;
    }
    // morph 커브: 스켈레톤 커브 정보의 isMorphTarget(메시 커브 정보는 Rocks 메시에 없다 —
    // 38.5절).
    for (const SkeletonCurveInfo& curve : skeleton.curves) {
        if (curve.isMorphTarget) {
            if (auto added = out.morphCurves.TryPushBack(curve.name); !added) {
                return added;
            }
        }
    }

    if (auto read = ReadSkinnedRenderData(mesh, package, out); !read) {
        if (read.Error() == ErrorCode::OutOfMemory) {
            return read;
        }

        // 렌더 몫만 비운다(pose 몫은 남는다 — 38.5절).
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} render data is not loaded (bones and sockets are): "
                     "{Error}",
                     mesh.Id(), ErrorCodeName(read.Error()));
        out.lods.Clear();
        out.inverseBindMatrices.Clear();
    }

    out.generation = platform::AtomicFetchAdd(&skinnedMeshSharedGenerations, uint64{1}) + 1;
    return Result<void>::Success();
}

namespace {

// 로드 통지에서 공유 사본을 읽는다(에셋 범위 안 — 33.4절). 오류: 메시가 SkeletalMesh가 아님
// (TypeMismatch), 스켈레톤·패키지 열기 오류, 읽기 오류. 공유 값 넣기 실패는 Warning 뒤 읽은
// 사본을 돌려준다.
Result<SharedPtr<const SkinnedMeshShared>>
ReadSharedSkinnedMesh(const ComponentAssetReady& ready) noexcept {
    using ReadResult = Result<SharedPtr<const SkinnedMeshShared>>;
    auto made = SharedPtr<SkinnedMeshShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    ErrorCode error = ErrorCode::None;
    auto opened = ready.manager->With(*ready.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = ready.manager->Registry();
        const auto access = registry.OwnerAccess();
        auto mesh = registry.Resolve<SkeletalMesh>(access, object);
        if (!mesh) {
            error = mesh.Error();
            return;
        }

        auto meshValue = mesh.Value().Get();
        if (!meshValue) {
            error = meshValue.Error();
            return;
        }

        auto skeleton = registry.Resolve<Skeleton>(access, meshValue.Value()->skeleton.Handle());
        if (!skeleton) {
            error = skeleton.Error();
            return;
        }

        auto skeletonValue = skeleton.Value().Get();
        if (!skeletonValue) {
            error = skeletonValue.Error();
            return;
        }

        // 렌더 몫 bulk를 읽을 outermost Package다(33.5절 — 이미 상주). 풀지 못하면 null로 넘겨
        // 렌더 몫만 비운다(pose 몫은 남는다 — ReadSkinnedMeshShared가 Warning).
        const Package* packagePointer = nullptr;
        if (auto outermost = registry.GetOutermost(access, object)) {
            if (auto package = registry.Resolve<Package>(access, outermost.Value())) {
                if (auto packageValue = package.Value().Get()) {
                    packagePointer = packageValue.Value();
                }
            }
        }

        if (auto read = ReadSkinnedMeshShared(*meshValue.Value(), *skeletonValue.Value(),
                                              packagePointer, &registry, *made.Value());
            !read) {
            error = read.Error();
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        return ReadResult::Failure(error);
    }

    if (auto added = ready.loader->AddShared(ready, made.Value()); !added) {
        Log::Warning(LogSkinnedMeshLoad, "Skinned mesh {Asset} load copy is not shared: {Error}",
                     ready.asset, ErrorCodeName(added.Error()));
    }

    return ReadResult::Success(SharedPtr<const SkinnedMeshShared>(Move(made.Value())));
}

} // namespace

SkinnedMeshComponent::SkinnedMeshComponent(Allocator& allocator) noexcept
    : MeshComponent(allocator), skinnedAsset_(allocator), skinCacheUsage_(allocator) {
    // UE SkinnedMeshComponent.cpp:480 CanCharacterStepUpOn = ECB_Owner.
    canCharacterStepUpOn_ = rocks::CanBeCharacterBase::Owner;
}

Result<void>
SkinnedMeshComponent::SetSkinnedAsset(const SoftObjectRef<SkinnedAsset>& asset) noexcept {
    if (auto valid = asset.Validate(); !valid) {
        return valid;
    }

    if (skinnedAsset_ == asset) {
        return Result<void>::Success();
    }

    if (auto assigned = skinnedAsset_.TryAssign(asset); !assigned) {
        return assigned;
    }

    // 옛 요청을 놓고 사본을 지운 뒤 새 메시를 요청한다(33.3절 3 — 등록된 동안만).
    ReleaseMeshLoad();
    ClearLoadedSkinnedMesh();
    MarkRenderStateDirtyIfPresent();
    if (IsRegistered()) {
        RequestMeshLoad();
    }

    return Result<void>::Success();
}

Result<void>
SkinnedMeshComponent::ApplyLoadedSkinnedMesh(AssetId requested,
                                             SharedPtr<const SkinnedMeshShared> shared) noexcept {
    // 늦게 끝난 옛 요청이 새 메시에 옛 사본을 붙이지 않게 지금 참조와 대조한다(ERD64).
    if (!shared || requested.IsNull() || skinnedAsset_.asset != requested ||
        skinnedAsset_.objectPath.ByteCount() != 0) {
        return component_checks::Invalid();
    }

    loaded_ = Move(shared);
    OnLoadedMeshChanged();
    return Result<void>::Success();
}

void SkinnedMeshComponent::ClearLoadedSkinnedMesh() noexcept {
    if (!loaded_) {
        return;
    }

    loaded_.Reset();
    OnLoadedMeshChanged();
}

void SkinnedMeshComponent::OnLoadedMeshChanged() noexcept {
    // UE SetSkinnedAssetAndUpdate(SkinnedMeshComponent.cpp:2759–2818)의 순서다. pose·숨김·LOD·
    // skinning·morph·follower 초기화는 그 상태를 들이는 단계(CM7c1–c3)가 여기에 더한다.
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
    if (auto recreated = RecreateSystemStateNow(SystemStateKind::Physics); !recreated) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Asset} physics state was not recreated: {Error}",
                     skinnedAsset_.asset, ErrorCodeName(recreated.Error()));
    }
}

bool SkinnedMeshComponent::IsMeshLoadPending() const noexcept {
    if (!HasWorld() || !IsRegistered()) {
        return false;
    }

    const auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    return loader != nullptr && loader->IsPending(Handle(), ComponentMeshAssetSlot);
}

usize SkinnedMeshComponent::NumMaterials() const noexcept {
    return loaded_ ? loaded_->materialSlotCount : 0;
}

usize SkinnedMeshComponent::SlotOverlayLimit() const noexcept {
    return loaded_ ? loaded_->materialSlotCount : static_cast<usize>(MaxMaterialSlots);
}

AssetId SkinnedMeshComponent::RenderMaterialAsset(uint32 slot) const noexcept {
    if (const SoftObjectRef<MaterialBase>* material = OverrideMaterial(static_cast<int32>(slot));
        material != nullptr && !material->asset.IsNull()) {
        return material->asset;
    }

    if (loaded_ && slot < loaded_->renderSlotMaterials.Size()) {
        return loaded_->renderSlotMaterials[slot];
    }

    return AssetId{};
}

bool SkinnedMeshComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    if (!loaded_ || includeComponentLocationIntoBounds_) {
        return false;
    }

    // UE는 TransformBy 뒤 extent·반지름에 BoundsScale을 곱한다. 두 변환이 extent에 선형이므로 지역
    // 값에 먼저 곱해도 같다(30.3절).
    const double scale = static_cast<double>(boundsScale_);
    local = loaded_->bounds;
    local.boxExtent = local.boxExtent * scale;
    local.sphereRadius = local.sphereRadius * scale;
    return true;
}

ComponentBounds SkinnedMeshComponent::CalcBounds(const Transform& world) const noexcept {
    // 사본이 없으면 위치의 점이다(UE CalcMeshBound 끝 — 그 뒤 위치 상자 합치기는 같다).
    ComponentBounds mesh = MeshComponent::CalcBounds(world);
    if (loaded_) {
        const double scale = static_cast<double>(boundsScale_);
        ComponentBounds local = loaded_->bounds;
        local.boxExtent = local.boxExtent * scale;
        local.sphereRadius = local.sphereRadius * scale;
        mesh = TransformComponentBounds(local, world.ToMatrix());
    }

    if (!includeComponentLocationIntoBounds_) {
        return mesh;
    }

    ComponentBounds location;
    location.origin = world.translation;
    location.boxExtent = Vec3d::Splat(ComponentLocationBoundsExtent);
    location.sphereRadius = ComponentLocationBoundsExtent;
    return UnionBoxSphereBounds(mesh, location);
}

Result<void> SkinnedMeshComponent::OnRegister() noexcept {
    if (auto registered = MeshComponent::OnRegister(); !registered) {
        return registered;
    }

    RequestMeshLoad();
    return Result<void>::Success();
}

void SkinnedMeshComponent::OnUnregister() noexcept {
    ReleaseMeshLoad();
    ClearLoadedSkinnedMesh();
    MeshComponent::OnUnregister();
}

void SkinnedMeshComponent::RequestMeshLoad() noexcept {
    if (skinnedAsset_.IsNull()) {
        return;
    }

    auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>();
    if (loader == nullptr || loader->Manager() == nullptr) {
        // 호스트 구성 문제라 프로세스에서 처음 한 번만 남긴다(33.4절).
        static uint32 reported = 0;
        if (platform::AtomicExchange(&reported, 1u) == 0) {
            Log::Warning(LogSkinnedMeshLoad,
                         "Skinned mesh {Asset} is not loaded: the world has no "
                         "ComponentAssetLoader bound to an AssetManager",
                         skinnedAsset_.asset);
        }

        return;
    }

    if (skinnedAsset_.objectPath.ByteCount() != 0) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Asset} is not loaded: sub-object paths are not supported",
                     skinnedAsset_.asset);
        return;
    }

    auto requested = loader->Request(Handle(), ComponentMeshAssetSlot, skinnedAsset_.asset,
                                     GeneratedType<SkinnedAsset>::Id(), &OnMeshReady);
    if (!requested) {
        Log::Warning(LogSkinnedMeshLoad, "Skinned mesh {Asset} could not be requested: {Error}",
                     skinnedAsset_.asset, ErrorCodeName(requested.Error()));
    }
}

void SkinnedMeshComponent::ReleaseMeshLoad() noexcept {
    // OnUnregister에서는 World가 이미 등록 표지를 내렸으므로 World 연결로 판단한다.
    if (!HasWorld()) {
        return;
    }

    if (auto* loader = GetWorld().GetSubsystem<ComponentAssetLoader>()) {
        loader->Release(Handle(), ComponentMeshAssetSlot);
    }
}

void SkinnedMeshComponent::OnMeshReady(const ComponentAssetReady& ready) noexcept {
    // 1) 같은 메시 객체의 공유 사본을 찾고, 없으면 에셋 범위에서 읽어 넣는다(33.4·33.5절).
    ErrorCode error = ready.error;
    SharedPtr<const SkinnedMeshShared> shared;
    if (error == ErrorCode::None) {
        shared = ready.loader->FindShared<SkinnedMeshShared>(ready);
        if (!shared) {
            auto read = ReadSharedSkinnedMesh(ready);
            if (read) {
                shared = Move(read.Value());
            } else {
                error = read.Error();
            }
        }
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<SkinnedMeshComponent>(
        ready.component, [&](SkinnedMeshComponent& component) noexcept {
            if (error != ErrorCode::None) {
                // 실패는 준비로 친다(사본 없이 시작 — 33.4절). SkeletalMesh가 아닌 SkinnedAsset
                // 파생은 TypeMismatch로 온다(38.1절).
                Log::Warning(LogSkinnedMeshLoad, "Skinned mesh {Asset} failed to load: {Error}",
                             ready.asset, ErrorCodeName(error));
                return;
            }

            if (auto applied = component.ApplyLoadedSkinnedMesh(ready.asset, shared); !applied) {
                // loader serial이 늦은 통지를 이미 거르므로 계약 위반이다(ERD77).
                Log::Error(LogSkinnedMeshLoad,
                           "Skinned mesh {Asset} load copy was rejected: {Error}", ready.asset,
                           ErrorCodeName(applied.Error()));
            }
        });
}

rocks::SkinCacheUsage SkinnedMeshComponent::SkinCacheUsageAt(int32 lod) const noexcept {
    if (lod < 0 || static_cast<usize>(lod) >= skinCacheUsage_.Size()) {
        return rocks::SkinCacheUsage::Auto;
    }

    return skinCacheUsage_[static_cast<usize>(lod)];
}

Result<void> SkinnedMeshComponent::SetSkinCacheUsage(int32 lod,
                                                     rocks::SkinCacheUsage usage) noexcept {
    if (lod < 0 || static_cast<uint32>(lod) >= SkeletalMeshMaxLods) {
        return component_checks::Invalid();
    }

    const usize index = static_cast<usize>(lod);
    if (index < skinCacheUsage_.Size()) {
        Change(skinCacheUsage_[index], usage);
        return Result<void>::Success();
    }

    // 늘리기(UE 편집 배열 — 새 원소는 Auto). 할당 실패면 값 그대로다.
    if (auto grown = skinCacheUsage_.TryResize(index + 1); !grown) {
        return grown;
    }

    skinCacheUsage_[index] = usage;
    MarkRenderStateDirtyIfPresent();
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetForcedLodModel(int32 model) noexcept {
    if (model < 0) {
        return component_checks::Invalid();
    }

    Change(forcedLodModel_, model);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetMinLodModel(int32 lod) noexcept {
    if (lod < 0) {
        return component_checks::Invalid();
    }

    Change(minLodModel_, lod);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetStreamingDistanceMultiplier(float multiplier) noexcept {
    if (!component_checks::NonNegative(multiplier)) {
        return component_checks::Invalid();
    }

    Change(streamingDistanceMultiplier_, multiplier);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetWorldPositionOffsetDisableDistance(int32 distance) noexcept {
    if (distance < 0) {
        return component_checks::Invalid();
    }

    Change(worldPositionOffsetDisableDistance_, distance);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetNanitePixelProgrammableDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    Change(nanitePixelProgrammableDistance_, distance);
    return Result<void>::Success();
}

Result<void>
SkinnedMeshComponent::SetCapsuleIndirectShadowMinVisibility(float visibility) noexcept {
    if (!component_checks::InRange(visibility, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    Change(capsuleIndirectShadowMinVisibility_, visibility);
    return Result<void>::Success();
}

} // namespace rocks
