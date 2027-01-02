#include <Animation/AnimationGraphBase.generated.h>
#include <Animation/AnimationGraphBase.h>
#include <Base/Compiler.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/MorphTargetWeights.h>
#include <AnimationRuntime/PoseSkeletonReport.h>
#include <AnimationRuntime/PoseSocket.h>
#include <AnimationRuntime/SkinningMatrices.h>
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
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/ComponentAssetBoundsSource.h>
#include <World/ComponentValueChecks.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldLog.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/SkinCacheUsage.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.generated.h>

#include "MeshSlotBodyMaterial.h"
#include "MeshSlotRenderMaterial.h"
#include "SkinnedMeshClothRead.h"
#include "SkinnedMeshPerPolySource.h"
#include "SkinnedMeshSettings.h"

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

// 메시가 가리키는 후처리 그래프의 에셋 id다. 메시에 없거나 풀 수 없으면 null이다. 풀 수 없으면
// Warning을 낸다.
AssetId ReadPostProcessGraph(ObjectRegistry* registry, const SkeletalMesh& mesh) noexcept {
    const ObjectHandle handle = mesh.postProcessGraph.Handle();
    if (registry == nullptr || handle.IsNull()) {
        return AssetId{};
    }

    auto resolved = registry->Resolve<AnimationGraphBase>(registry->OwnerAccess(), handle);
    auto graph =
        resolved ? resolved.Value().Get() : Result<AnimationGraphBase*>::Failure(resolved.Error());
    if (!graph) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} post process animation graph is not used: {Error}",
                     mesh.Id(), ErrorCodeName(graph.Error()));
        return AssetId{};
    }

    return graph.Value()->Id();
}

// 슬롯 머티리얼마다 물리 재질 값을 읽는다(PhysicsModule 9.9.12절 PH9e13a — 정적 메시 슬롯 재질과
// 같은 공용 도우미). 못 쓰는 슬롯은 기본 재질과 Warning이다. 오류: 할당 실패.
Result<void> ReadSkinnedSlotBodyMaterials(ObjectRegistry* registry, const SkeletalMesh& mesh,
                                          SkinnedMeshShared& out) noexcept {
    if (registry == nullptr) {
        return Result<void>::Success();
    }

    if (auto reserved = out.slotBodyMaterials.TryReserve(mesh.materialSlots.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < mesh.materialSlots.Size(); ++index) {
        BodyMaterial value;
        if (const ErrorCode error = ReadMeshSlotBodyMaterial(
                *registry, mesh.materialSlots[index].material.Handle(), value);
            error != ErrorCode::None) {
            Log::Warning(LogSkinnedMeshLoad,
                         "Skinned mesh {Mesh} material slot {Slot} physical material is not used: "
                         "{Error} ({Code})",
                         mesh.Id(), static_cast<uint64>(index), ErrorCodeName(error),
                         DiagPhysMaterialUnresolved);
        }

        // 용량을 앞에서 잡았다.
        (void)out.slotBodyMaterials.TryPushBack(value);
    }

    return Result<void>::Success();
}

// LOD 번호 정수 도우미다(Core math는 부동소수만 — UE FMath::Clamp·Max·Min).
constexpr int32 MinLodIndex(int32 a, int32 b) noexcept {
    return a < b ? a : b;
}

constexpr int32 MaxLodIndex(int32 a, int32 b) noexcept {
    return a < b ? b : a;
}

constexpr int32 ClampLodIndex(int32 value, int32 minimum, int32 maximum) noexcept {
    return value < minimum ? minimum : (value > maximum ? maximum : value);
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
    if (auto valid = ValidateSkeletalMeshRenderData(render, mesh.bones.bones.Size(), mesh.clothing,
                                                    &failure);
        !valid) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} render data is corrupt: {Error} ({Issue}, LOD {Lod}, "
                     "attribute {Attribute}, item {Item})",
                     mesh.Id(), ErrorCodeName(valid.Error()), MeshIssueName(failure.issue),
                     failure.index, failure.attribute, failure.count);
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

    if (auto reserved = out.lodThresholds.TryReserve(render.lods.Size()); !reserved) {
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

        lod.hasData = source.vertexCount > 0;

        MarkMorphDrivenTargets(lod.morphTargets.View(), out.morphCurves.View(),
                               lod.morphDriven.View());
        // 용량을 앞에서 잡았다.
        (void)out.lods.TryPushBack(Move(lod));
        (void)out.lodThresholds.TryPushBack(
            SkinnedMeshLodThreshold{source.screenSize, source.lodHysteresis});
    }

    out.hasPolyte = mesh.polyte.IsPresent();
    return Result<void>::Success();
}

// 빈 메시(본도 렌더 LOD도 없음 — MeshAnimationAssets 6.7.2절)인지다. 막 만든 메시는 스켈레톤도
// 없으므로 스켈레톤에 묶지 않고 읽는다.
bool IsEmptySkinnedMesh(const SkeletalMesh& mesh) noexcept {
    return mesh.bones.bones.IsEmpty() && mesh.renderData.lods.IsEmpty();
}

// 스켈레톤 없이 읽는 값(bounds·최소 LOD·머티리얼 슬롯)이다.
Result<void> ReadSkinnedMeshValues(const SkeletalMesh& mesh, ObjectRegistry* registry,
                                   SkinnedMeshShared& out) noexcept {
    const MeshBounds bounds = SkeletalMeshExtendedBounds(mesh);
    out.bounds.origin = (bounds.box.min + bounds.box.max) * 0.5;
    out.bounds.boxExtent = (bounds.box.max - bounds.box.min) * 0.5;
    out.bounds.sphereRadius = bounds.sphereRadius;
    out.meshMinLod = mesh.minLod.defaultValue;
    out.materialSlotCount = mesh.materialSlots.Size();
    return ReadSkinnedSlotMaterials(registry, mesh, out);
}

// 읽기의 끝이다: per-poly 충돌 원천(PhysicsModule 9.9.1절 — 렌더 몫을 읽은 뒤, Release에서도),
// 슬롯 물리 재질, 세대 번호, 이름 pool, 스켈레톤 id.
Result<void> FinishSkinnedMeshShared(const SkeletalMesh& mesh, AssetId skeleton,
                                     const Package* package, ObjectRegistry* registry,
                                     SkinnedMeshShared& out) noexcept {
    if (auto perPoly = ReadSkinnedPerPolySource(mesh, package, out); !perPoly) {
        return perPoly;
    }

    if (auto slots = ReadSkinnedSlotBodyMaterials(registry, mesh, out); !slots) {
        return slots;
    }

    out.generation = platform::AtomicFetchAdd(&skinnedMeshSharedGenerations, uint64{1}) + 1;
    out.names = registry != nullptr ? registry->Names() : nullptr;
    out.skeleton = skeleton;
    return Result<void>::Success();
}

Result<void> AddCurveName(Name curve, Array<Name>& out) noexcept {
    for (const Name known : out) {
        if (known == curve) {
            return Result<void>::Success();
        }
    }

    return out.TryPushBack(curve);
}

// curves의 morph와 머티리얼 표시를 out에 더한다.
Result<void> AddMarkedCurves(Span<const SkeletonCurveInfo> curves,
                             SkinnedMeshShared& out) noexcept {
    for (const SkeletonCurveInfo& curve : curves) {
        Result<void> added = curve.isMorphTarget ? AddCurveName(curve.name, out.morphCurves)
                                                 : Result<void>::Success();
        if (added && curve.isMaterial) {
            added = AddCurveName(curve.name, out.materialCurves);
        }

        if (!added) {
            return added;
        }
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
        if (valid.Error() == ErrorCode::OutOfMemory) {
            return valid;
        }

        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} bone hierarchy is corrupt: {Error} (bone {Index})",
                     mesh.Id(), ErrorCodeName(valid.Error()), static_cast<uint64>(failure.index));
        return valid;
    }

    if (auto valid = ValidateBoneHierarchy(skeleton.bones, out.lods.GetAllocator(), &failure);
        !valid) {
        if (valid.Error() == ErrorCode::OutOfMemory) {
            return valid;
        }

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

    if (auto built = BuildSkeletonBoneTable(skeleton, out.skeletonBones); !built) {
        return built;
    }

    for (const SkeletonCurveInfo& curve : skeleton.curves) {
        if (auto added = out.curveNames.TryPushBack(curve.name); !added) {
            return added;
        }

        for (const Name boneName : curve.linkedBones) {
            const int32 bone = out.bones.FindBone(boneName);
            if (bone < 0) {
                continue;
            }

            const AnimationBoneCurve linked{curve.name, static_cast<uint16>(bone)};
            if (auto added = out.linkedCurves.TryPushBack(linked); !added) {
                return added;
            }
        }
    }

    for (const BoneBlendProfile& profile : skeleton.blendProfiles) {
        if (profile.mode != BoneBlendProfileMode::BlendMask) {
            continue;
        }

        AnimationBoneMask mask(out.boneMasks.GetAllocator());
        mask.name = profile.name;
        for (const BoneBlendScale& bone : profile.bones) {
            if (auto added = mask.entries.TryPushBack({bone.boneName, bone.scale}); !added) {
                return added;
            }
        }

        if (auto added = out.boneMasks.TryPushBack(Move(mask)); !added) {
            return added;
        }
    }

    // 기본 그룹의 이름을 pool에 넣어야 한다.
    if (registry != nullptr && registry->Names() != nullptr) {
        if (auto read = ReadAnimationSlotGroups(skeleton, *registry->Names(), out.slotGroups);
            !read) {
            return read;
        }
    }

    for (const PoseSkeletonWarning& warning : report.warnings) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Mesh} skeleton binding: {Kind} ({Index}, {Related})", mesh.Id(),
                     PoseSkeletonWarningName(warning.kind), static_cast<uint64>(warning.index),
                     static_cast<uint64>(warning.related));
    }

    if (auto values = ReadSkinnedMeshValues(mesh, registry, out); !values) {
        return values;
    }

    // 커브의 표시는 스켈레톤과 메시의 커브 정보에서 합친다(38.5절).
    if (auto added = AddMarkedCurves(skeleton.curves.View(), out); !added) {
        return added;
    }

    if (auto added = AddMarkedCurves(mesh.curves.View(), out); !added) {
        return added;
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

    // 천 몫(ClothSimulation 13.3.14절 — 렌더 몫을 읽은 뒤)이다.
    if (auto cloth = ReadSkinnedMeshCloth(mesh, registry, out); !cloth) {
        return cloth;
    }

    out.postProcessGraph = ReadPostProcessGraph(registry, mesh);
    out.postProcessMaxLod = mesh.postProcessMaxLod;
    return FinishSkinnedMeshShared(mesh, skeleton.Id(), package, registry, out);
}

namespace {

// 객체의 outermost Package다(렌더 몫 bulk를 읽는다 — 33.5절, 이미 상주). 풀지 못하면 null이다.
const Package* OutermostPackage(ObjectRegistry& registry, ObjectHandle object) noexcept {
    const auto access = registry.OwnerAccess();
    auto outermost = registry.GetOutermost(access, object);
    if (!outermost) {
        return nullptr;
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    if (!package) {
        return nullptr;
    }

    auto value = package.Value().Get();
    return value ? value.Value() : nullptr;
}

// 로드 통지에서 공유 사본을 읽는다(에셋 범위 안 — 33.4절). 오류: 메시가 SkeletalMesh가 아님
// (TypeMismatch), 스켈레톤 열기 오류, 읽기 오류. 빈 메시는 본 없는 사본으로 성공한다. 공유 값 넣기
// 실패는 Warning 뒤 읽은 사본을 돌려준다.
Result<SharedPtr<const SkinnedMeshShared>>
ReadSharedSkinnedMesh(const ComponentAssetReady& ready) noexcept {
    using ReadResult = Result<SharedPtr<const SkinnedMeshShared>>;
    auto made = SharedPtr<SkinnedMeshShared>::TryMake(*ready.allocator, *ready.allocator);
    if (!made) {
        return ReadResult::Failure(made.Error());
    }

    made.Value()->sourceMesh = ready.object;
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

        // 패키지를 풀지 못하면 null로 넘겨 렌더 몫만 비운다(pose 몫은 남는다 —
        // ReadSkinnedMeshShared가 Warning).
        const Package* package = OutermostPackage(registry, object);
        if (IsEmptySkinnedMesh(*meshValue.Value())) {
            // 본이 없으므로 physics asset도 읽지 않는다(body가 붙을 뼈가 없다).
            Result<void> read = ReadSkinnedMeshValues(*meshValue.Value(), &registry, *made.Value());
            if (read) {
                read = FinishSkinnedMeshShared(*meshValue.Value(), AssetId{}, package, &registry,
                                               *made.Value());
            }

            error = read ? ErrorCode::None : read.Error();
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

        if (auto read = ReadSkinnedMeshShared(*meshValue.Value(), *skeletonValue.Value(), package,
                                              &registry, *made.Value());
            !read) {
            error = read.Error();
            return;
        }

        // 메시 physics asset을 같은 범위에서 읽는다(PhysicsModule 9.5절 PH9d1 — hard 참조라
        // 상주). 같은 physics asset 객체를 쓰는 다른 메시·override와 사본 하나를 나눈다(9.9.3절
        // PH9e4c). 실패해도 메시는 쓴다(물리 상태만 없다).
        const ObjectHandle physicsAsset = meshValue.Value()->physicsAsset.Handle();
        if (physicsAsset.IsNull()) {
            return;
        }

        auto physics = AcquirePhysicsAssetShared(*ready.loader, registry, access, physicsAsset,
                                                 *ready.allocator);
        if (!physics) {
            Log::Warning(LogSkinnedMeshLoad,
                         "Skinned mesh {Asset} physics asset is not used: {Error}", ready.asset,
                         ErrorCodeName(physics.Error()));
            return;
        }

        made.Value()->physicsAsset = Move(physics.Value());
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
    : MeshComponent(allocator), skinnedAsset_(allocator), skinCacheUsage_(allocator),
      physicsAssetOverride_(allocator), componentSpace_(allocator), boneVisibility_(allocator),
      skinningHistory_(allocator), formerMatrices_(allocator), morphWeights_(allocator),
      followers_(allocator), leaderBoneMap_(allocator), followerVisibility_(allocator) {
    // UE SkinnedMeshComponent.cpp:480 CanCharacterStepUpOn = ECB_Owner.
    canCharacterStepUpOn_ = rocks::CanBeCharacterBase::Owner;
    // UE SkinnedMeshComponent.cpp:505 SetCanEverAffectNavigation(false).
    canEverAffectNavigation_ = false;
    // UE TG_PrePhysics·bCanEverTick(SkinnedMeshComponent.cpp:463–537 — ERD107): LOD 갱신.
    TickSettings& tick = PrimaryTick();
    tick.tick = true;
    tick.phase = TickPhase::PrePhysics;
}

Result<void>
SkinnedMeshComponent::SetSkinnedAsset(const SoftObjectRef<SkinnedAsset>& asset) noexcept {
    if (auto valid = asset.Validate(); !valid) {
        return valid;
    }

    if (skinnedAsset_ == asset && !meshReloadWaits_) {
        return Result<void>::Success();
    }

    // 통지를 낼 수 없으면 아무것도 바꾸지 않는다. 쓴 뒤의 통지 오류는 다시 요청한 다음 돌려준다.
    if (auto ready = CheckNotifyAccess(); !ready) {
        return ready;
    }

    HoldEditEffect(EditEffect::Rebuild);
    auto assigned = AssignSkinnedAsset(asset);
    ReleaseEditEffect(EditEffect::Rebuild);

    if (meshReloadWaits_) {
        RestartMeshLoad();
    }

    return assigned;
}

void SkinnedMeshComponent::RestartMeshLoad() noexcept {
    meshReloadWaits_ = false;
    ReleaseMeshLoad();
    (void)DropLoadedSkinnedMesh();
    MarkRenderStateDirtyIfPresent();
    if (IsRegistered()) {
        RequestMeshLoad();
    }

    OnSkinnedAssetReferenceChanged();
}

void SkinnedMeshComponent::OnSkinnedAssetAssigned() noexcept {
    meshReloadWaits_ = true;
    // 미룬 효과 전에 끝난 옛 로드가 새 참조에 들어오지 않게 한다.
    ReleaseMeshLoad();
    MarkRenderStateDirtyIfPresent();
    DeferEditEffect(EditEffect::Rebuild);
}

void SkinnedMeshComponent::OnPhysicsAssetOverrideAssigned() noexcept {
    physicsAssetReloadWaits_ = true;
    ReleasePhysicsAssetLoad();
    DeferEditEffect(EditEffect::Rebuild);
}

void SkinnedMeshComponent::OnLodFieldAssigned() noexcept {
    MarkRenderStateDirtyIfPresent();
    DeferEditEffect(EditEffect::Rebuild);
}

void SkinnedMeshComponent::OnForcedLodAssigned() noexcept {
    // 렌더 장면이 프레임마다 RenderLod를 본다. 렌더 상태를 다시 만들면 새 LOD가 준비될 때까지
    // 메시가 사라진다.
    DeferEditEffect(EditEffect::Rebuild);
}

void SkinnedMeshComponent::OnBoundsFieldAssigned() noexcept {
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
    if (!followers_.IsEmpty()) {
        // follower는 leader의 bounds 필드를 읽는다(TryLeaderBounds).
        followerBoundsWait_ = true;
        DeferEditEffect(EditEffect::Rebuild);
    }
}

void SkinnedMeshComponent::UpdateLodAfterEdit() noexcept {
    if (leader_.IsNull() || ignoreLeaderPoseComponentLod_ || !HasWorld()) {
        (void)UpdateLodStatus();
        return;
    }

    auto lod = GetWorld().With<SkinnedMeshComponent>(
        leader_, [](SkinnedMeshComponent& leader) noexcept { return leader.PredictedLod(); });
    if (lod) {
        (void)UpdateLodStatusInternal(lod.Value(), true);
    }
}

void SkinnedMeshComponent::OnRenderStaticAssigned() noexcept {
    // 참조 pose와 지금 pose 사이를 오간다.
    MarkSkinningDirty();
    MarkRenderStateDirtyIfPresent();
}

void SkinnedMeshComponent::ApplyEditEffects(uint16 effects) noexcept {
    if ((effects & EditEffectBit(EditEffect::Rebuild)) != 0) {
        // 물리 상태는 기반이 다시 만든다. 그 전에 새 메시와 physics asset을 요청한다.
        if (meshReloadWaits_) {
            RestartMeshLoad();
        }

        if (physicsAssetReloadWaits_) {
            RestartPhysicsAssetLoad();
            OnPhysicsAssetChanged();
        }

        UpdateLodAfterEdit();
        if (followerBoundsWait_) {
            followerBoundsWait_ = false;
            for (const ObjectHandle follower : followers_) {
                (void)GetWorld().With<SkinnedMeshComponent>(
                    follower,
                    [](SkinnedMeshComponent& component) noexcept { component.InvalidateBounds(); });
            }
        }
    }

    MeshComponent::ApplyEditEffects(effects);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SkinnedMeshComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<SkinnedMeshComponent>;
    if (field == Type::NotifyId<&SkinnedMeshComponent::skinCacheUsage_>() &&
        skinCacheUsage_.Size() > SkeletalMeshMaxLods) {
        // 메시가 가질 수 있는 LOD 뒤의 항목은 쓸 곳이 없다.
        if (auto removed = skinCacheUsage_.TryRemoveAt(
                SkeletalMeshMaxLods, skinCacheUsage_.Size() - SkeletalMeshMaxLods);
            !removed) {
            return removed;
        }

        return NotifyChanged<&SkinnedMeshComponent::skinCacheUsage_>();
    }

    if (field == Type::NotifyId<&SkinnedMeshComponent::forcedLodModel_>()) {
        return AssignForcedLodModel(math::Max(forcedLodModel_, 0));
    }

    if (field == Type::NotifyId<&SkinnedMeshComponent::minLodModel_>()) {
        return AssignMinLodModel(math::Max(minLodModel_, 0));
    }

    if (field == Type::NotifyId<&SkinnedMeshComponent::streamingDistanceMultiplier_>()) {
        return AssignStreamingDistanceMultiplier(math::Max(streamingDistanceMultiplier_, 0.0f));
    }

    if (field == Type::NotifyId<&SkinnedMeshComponent::worldPositionOffsetDisableDistance_>()) {
        return AssignWorldPositionOffsetDisableDistance(
            math::Max(worldPositionOffsetDisableDistance_, 0));
    }

    if (field == Type::NotifyId<&SkinnedMeshComponent::nanitePixelProgrammableDistance_>()) {
        return AssignNanitePixelProgrammableDistance(
            math::Max(nanitePixelProgrammableDistance_, 0.0f));
    }

    if (field == Type::NotifyId<&SkinnedMeshComponent::capsuleIndirectShadowMinVisibility_>()) {
        return AssignCapsuleIndirectShadowMinVisibility(
            math::Clamp(capsuleIndirectShadowMinVisibility_, 0.0f, 1.0f));
    }

    return MeshComponent::SettleEditedField(field);
}
#endif

Result<void>
SkinnedMeshComponent::ApplyLoadedSkinnedMesh(AssetId requested,
                                             SharedPtr<const SkinnedMeshShared> shared) noexcept {
    // 늦게 끝난 옛 요청이 새 메시에 옛 사본을 붙이지 않게 지금 참조와 대조한다(ERD64).
    if (!shared || requested.IsNull() || skinnedAsset_.asset != requested ||
        skinnedAsset_.objectPath.ByteCount() != 0) {
        return component_checks::Invalid();
    }

    loaded_ = Move(shared);
    Result<void> changed = OnLoadedMeshChanged();
    OnSkinnedMeshSettled();
    return changed;
}

void SkinnedMeshComponent::ClearLoadedSkinnedMesh() noexcept {
    if (DropLoadedSkinnedMesh()) {
        OnSkinnedMeshSettled();
    }
}

bool SkinnedMeshComponent::DropLoadedSkinnedMesh() noexcept {
    if (!loaded_) {
        return false;
    }

    loaded_.Reset();
    // 사본이 없으면 비우기만 해 실패하지 않는다.
    (void)OnLoadedMeshChanged();
    return true;
}

Result<void> SkinnedMeshComponent::OnLoadedMeshChanged() noexcept {
    // UE SetSkinnedAssetAndUpdate(SkinnedMeshComponent.cpp:2759–2818)의 순서다.
    Result<void> reset = ResetPoseState();
    if (!reset) {
        // pose 상태 없이 사본만 두지 않는다(질의·skinning이 본 수를 믿는다).
        loaded_.Reset();
        (void)ResetPoseState();
    }

    // 예측 LOD 0에서 다시 고르고(UE PredictedLODLevel = 0 뒤 UpdateLODStatus), 이력은 비우고(옛
    // 메시 행렬을 남기지 않는다), morph는 새 LOD의 0, skinning은 다시 계산한다(38.5절 1·3).
    predictedLod_ = 0;
    renderLod_ = 0;
    skinningHistory_.Clear();
    hasSkinningFrame_ = false;
    formerMatrices_.Clear();
    formerMatricesLod_ = NoFormerLod;
    morphWeights_.Clear();
    (void)UpdateLodStatus();
    RemapMorphWeights(-1);
    // leader pose: 자기가 follower면 새 메시로 본 표를 다시 만들어 leader를 따르고, follower들도
    // 새 본 표를 만든다(38.8절 — UE SetSkinnedAssetAndUpdate :2796 UpdateLeaderBoneMap).
    if (!leader_.IsNull()) {
        SyncWithLeaderHandle();
    }

    for (const ObjectHandle follower : followers_) {
        (void)GetWorld().With<SkinnedMeshComponent>(follower,
                                                    [&](SkinnedMeshComponent& component) noexcept {
                                                        component.SyncWithLeader(*this);
                                                        component.MarkSkinningDirty();
                                                        component.InvalidateBounds();
                                                        component.MarkRenderStateDirtyIfPresent();
                                                    });
    }

    MarkSkinningDirty();
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
    // 소켓에 붙은 자식이 새 참조 pose를 따른다(38.6절).
    NotifyChildSocketsChanged();
    // 파생이 메시에 묶은 값(단일 클립 binding — 38.10절)을 다시 만든다.
    OnSkinnedMeshChanged();
    if (auto recreated = RecreateSystemStateNow(SystemStateKind::Physics); !recreated) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Asset} physics state was not recreated: {Error}",
                     skinnedAsset_.asset, ErrorCodeName(recreated.Error()));
    }

    return reset;
}

Result<void> SkinnedMeshComponent::ResetPoseState() noexcept {
    OnPoseStateReset();
    // 숨김은 사본을 놓아도 남는다(UE는 해제·재등록에 숨김을 버리지 않는다 — 다시 넣을 때 본 수가
    // 같으면 그대로 쓴다).
    componentSpace_.Clear();
    if (!loaded_) {
        return Result<void>::Success();
    }

    // 참조 pose의 component 공간(AR1이 만들 때 계산해 둔 값)이다. 숨김은 메시 본 수가 바뀔 때만
    // 모두 Visible로 다시 만든다(UE AllocateTransformData :3116–3136 — 본 수가 같으면 유지).
    const PoseSkeleton& bones = loaded_->bones;
    const Span<const Transform3f> reference = bones.ReferenceComponent();
    if (auto reserved = componentSpace_.TryReserve(reference.Size()); !reserved) {
        return reserved;
    }

    const bool keepVisibility = boneVisibility_.Size() == bones.RawBoneCount();
    if (!keepVisibility) {
        boneVisibility_.Clear();
        if (auto reserved = boneVisibility_.TryReserve(bones.RawBoneCount()); !reserved) {
            componentSpace_.Clear();
            return reserved;
        }
    }

    // 용량을 앞에서 잡았다.
    for (const Transform3f& value : reference) {
        (void)componentSpace_.TryPushBack(value);
    }

    for (uint32 bone = 0; !keepVisibility && bone < bones.RawBoneCount(); ++bone) {
        (void)boneVisibility_.TryPushBack(BoneVisibility::Visible);
    }

    ++boneVisibilityVersion_;

    return Result<void>::Success();
}

int32 SkinnedMeshComponent::NumLods() const noexcept {
    return loaded_ ? static_cast<int32>(loaded_->lods.Size()) : 0;
}

int32 SkinnedMeshComponent::ComputeMinLod() const noexcept {
    const int32 count = NumLods();
    if (count == 0) {
        return 0;
    }

    // UE ComputeMinLOD·GetValidMinLOD·GetFirstValidLODIdx: override는 메시 최소보다 낮아지지
    // 않고, 자른 자리부터 데이터가 있는 첫 LOD(없으면 −1)를 [0, 수 − 1]로 자른다.
    const int32 meshMin = loaded_->meshMinLod;
    const int32 requested = overrideMinLod_ ? MaxLodIndex(minLodModel_, meshMin) : meshMin;
    int32 first = ClampLodIndex(requested, 0, count - 1);
    while (first < count && !loaded_->lods[static_cast<usize>(first)].hasData) {
        ++first;
    }

    return ClampLodIndex(first < count ? first : -1, 0, count - 1);
}

void SkinnedMeshComponent::SetDesiredLodFromRender(int32 lod) noexcept {
    desiredLodFromRender_ = lod < 0 ? NoRenderLod : lod;
    lodBiasFromRender_ = skinned_mesh_settings::LodBias();
}

int32 SkinnedMeshComponent::LodForDesired(int32 desired) const noexcept {
    return ChooseLod(desired < 0 ? NoRenderLod : desired, skinned_mesh_settings::LodBias(),
                     NoLeaderLod);
}

int32 SkinnedMeshComponent::ChooseLod(int32 desiredFromRender, int32 lodBias,
                                      int32 leaderLod) const noexcept {
    const int32 count = NumLods();
    if (count == 0) {
        return 0;
    }

    const int32 minLod = ComputeMinLod();
    const int32 maxLod = MaxLodIndex(count - 1, minLod);
    if (forcedLodModel_ > 0) {
        return ClampLodIndex(forcedLodModel_ - 1, minLod, maxLod);
    }

    // LOD streaming이 없어 부착 트리 첫 LOD 최대값은 0이다(38.7절 3).
    constexpr int32 maxFirstLodInAttachmentTree = 0;
    const int32 parentLod = syncAttachParentLod_ ? AttachParentPredictedLod() : -1;
    int32 next = 0;
    if (leaderLod != NoLeaderLod && !ignoreLeaderPoseComponentLod_) {
        next = ClampLodIndex(leaderLod, 0, maxLod);
    } else if (parentLod >= 0) {
        next = MinLodIndex(MaxLodIndex(parentLod, maxFirstLodInAttachmentTree), maxLod);
    } else if (desiredFromRender != NoRenderLod) {
        next = ClampLodIndex(desiredFromRender + lodBias, 0, maxLod);
    } else {
        next = ClampLodIndex(predictedLod_, minLod, maxLod);
    }

    if (minLod > 0) {
        next = minLod <= maxLod ? ClampLodIndex(next, minLod, maxLod) : maxLod;
    }

    return next;
}

bool SkinnedMeshComponent::UpdateLodStatus() noexcept {
    return UpdateLodStatusInternal(NoLeaderLod, false);
}

bool SkinnedMeshComponent::UpdateLodStatusInternal(int32 leaderLod,
                                                   bool requestedByLeader) noexcept {
    // UE UpdateLODStatus_Internal(:4699–4855)다. follower는 leader가 부를 때만 고른다(따로 고르면
    // leader와 어긋난다 — UE :4701–4707).
    if (!leader_.IsNull() && !ignoreLeaderPoseComponentLod_ && !requestedByLeader) {
        return false;
    }

    const int32 old = predictedLod_;
    const int32 oldRender = RenderLod();
    const int32 next = ChooseLod(desiredLodFromRender_, lodBiasFromRender_, leaderLod);
    predictedLod_ = next;
    renderLod_ = RenderLodFor(next, drawsPolyteFromRender_);
    if (renderLod_ != oldRender) {
        RemapMorphWeights(oldRender);
    }

    bool changed = next != old || renderLod_ != oldRender;
    if (changed) {
        MarkSkinningDirty();
    }

    // 스스로 LOD를 바꾼 follower는 leader에게 알린다(leader가 부르면 아래에서 leader가 센다).
    if (changed && !requestedByLeader && !leader_.IsNull() && HasWorld()) {
        (void)GetWorld().With<SkinnedMeshComponent>(
            leader_, [](SkinnedMeshComponent& leader) noexcept { ++leader.followerRevision_; });
    }

    // follower도 이 값으로 다시 고른다(UE :4846–4852).
    for (const ObjectHandle follower : followers_) {
        auto followed = GetWorld().With<SkinnedMeshComponent>(
            follower, [next](SkinnedMeshComponent& component) noexcept {
                return component.UpdateLodStatusInternal(next, true);
            });
        if (followed && followed.Value()) {
            ++followerRevision_;
            changed = true;
        }
    }

    return changed;
}

int32 SkinnedMeshComponent::AttachParentPredictedLod() const noexcept {
    const ObjectHandle parent = Parent();
    if (parent.IsNull() || !HasWorld()) {
        return -1;
    }

    // skinned 메시가 아닌 부모는 TypeMismatch다(그 갈래를 쓰지 않는다 — UE IsA 검사).
    auto lod = GetWorld().With<SkinnedMeshComponent>(
        parent, [](SkinnedMeshComponent& skinned) noexcept { return skinned.PredictedLod(); });
    return lod ? lod.Value() : -1;
}

int32 SkinnedMeshComponent::DesiredSyncLod() const noexcept {
    if (!loaded_ || desiredLodFromRender_ == NoRenderLod) {
        return -1;
    }

    return desiredLodFromRender_ + lodBiasFromRender_;
}

void SkinnedMeshComponent::SetSyncLod(int32 lod) noexcept {
    // LOD는 다음 갱신이 고른다. Render 상태를 다시 만들 값이 아니라 setter의 Apply를 지나지 않는다.
    const int32 model = ClampLodIndex(lod + 1, 0, NumLods());
    if (forcedLodModel_ == model) {
        return;
    }

    forcedLodModel_ = model;
    if (auto notified = NotifyChanged<&SkinnedMeshComponent::forcedLodModel_>(); !notified) {
        WarnFieldNotify(notified.Error());
    }
}

void SkinnedMeshComponent::SetSyncStreamedLod(int32 lod) noexcept {
    syncStreamedLodModel_ = ClampLodIndex(lod + 1, 0, NumLods());
}

float SkinnedMeshComponent::MaxMorphBlendWeight() noexcept {
    return skinned_mesh_settings::MorphTargetMaxBlendWeightVar.Get();
}

void SkinnedMeshComponent::RemapMorphWeights(int32 fromLod) noexcept {
    const int32 count = NumLods();
    if (count == 0) {
        morphWeights_.Clear();
        return;
    }

    // 지금 가중치가 fromLod 순서일 때만 옮긴다(아니면 모두 0 — 메시 교체).
    const Span<const SkinnedMorphTarget> to =
        loaded_->lods[static_cast<usize>(RenderLod())].morphTargets.View();
    Span<const SkinnedMorphTarget> from;
    if (fromLod >= 0 && fromLod < count) {
        const Span<const SkinnedMorphTarget> candidate =
            loaded_->lods[static_cast<usize>(fromLod)].morphTargets.View();
        if (candidate.Size() == morphWeights_.Size()) {
            from = candidate;
        }
    }

    Array<float> next(morphWeights_.GetAllocator());
    if (auto resized = next.TryResize(to.Size()); !resized) {
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Asset} morph weights could not be allocated: {Error}",
                     skinnedAsset_.asset, ErrorCodeName(resized.Error()));
        morphWeights_.Clear();
        return;
    }

    // 같은 이름 target의 값을 옮긴다(UE 가중치는 메시 단위라 LOD가 바뀌어도 남는다).
    for (usize index = 0; index < to.Size(); ++index) {
        next[index] = 0.0f;
        if (to[index].name.IsNone()) {
            continue;
        }

        for (usize source = 0; source < from.Size(); ++source) {
            if (from[source].name == to[index].name) {
                next[index] = morphWeights_[source];
                break;
            }
        }
    }

    morphWeights_ = Move(next);
}

int32 SkinnedMeshComponent::RenderLod() const noexcept {
    const int32 count = NumLods();
    return count == 0 ? 0 : ClampLodIndex(renderLod_, 0, count - 1);
}

bool SkinnedMeshComponent::SupportsPolyteLod() const noexcept {
    return HasPolyte() && forcedLodModel_ <= 0 && ComputeMinLod() == 0;
}

bool SkinnedMeshComponent::HasPolyte() const noexcept {
    return loaded_ && loaded_->hasPolyte;
}

int32 SkinnedMeshComponent::RenderLodFor(int32 predicted, bool drawsPolyte) const noexcept {
    const int32 count = NumLods();
    if (count == 0 || (drawsPolyte && SupportsPolyteLod())) {
        return 0;
    }

    return ClampLodIndex(predicted, 0, count - 1);
}

bool SkinnedMeshComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || MeshComponent::WantsSystemState(kind);
}

Result<void> SkinnedMeshComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return MeshComponent::CreateSystemState(kind);
    }

    return CreateRenderPrimitive(!skinnedAsset_.IsNull());
}

void SkinnedMeshComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        MeshComponent::DestroySystemState(kind);
        return;
    }

    DestroyRenderPrimitive();
}

Result<void> SkinnedMeshComponent::RefreshSkinning(uint64 frame) noexcept {
    const int32 count = NumLods();
    if (count == 0 || !loaded_->HasRenderData()) {
        return Result<void>::Success();
    }

    const int32 lod = RenderLod();
    const SkinnedMeshLodInfo& info = loaded_->lods[static_cast<usize>(lod)];
    // ERD109: 공유 값 세대 + LOD다.
    const uint64 layout = (loaded_->generation << SkinningLayoutLodBits) | static_cast<uint64>(lod);
    const bool sameFrame = hasSkinningFrame_ && frame == skinningFrame_ &&
                           layout == skinningLayout_ &&
                           skinningHistory_.Current().Size() == info.boneMap.Size();
    if (sameFrame) {
        // 이전이 이번 현재 복사였으면 EndFrame이 다시 쓴 현재로 다시 채운다(9.2.1절).
        skinningHistory_.ReopenFrame();
    } else {
        KeepFormerMatrices(layout, frame);
        if (auto begun = skinningHistory_.BeginFrame(static_cast<uint32>(info.boneMap.Size()),
                                                     layout, frame);
            !begun) {
            return begun;
        }
    }

    const PoseSkeleton& bones = loaded_->bones;
    const Span<const Transform3f> pose =
        renderStatic_ ? bones.ReferenceComponent() : componentSpace_.View();
    const Span<const BoneVisibility> visibility =
        renderStatic_ ? Span<const BoneVisibility>{} : BoneVisibilityStates();
    ComputeSkinningMatrices(bones, pose, loaded_->inverseBindMatrices.View(), info.boneMap.View(),
                            visibility, skinningHistory_.Current());
    if (formerMatricesLod_ != NoFormerLod) {
        const SkinnedMeshLodInfo& former = loaded_->lods[static_cast<usize>(formerMatricesLod_)];
        const Span<SkinningMatrix> previous = skinningHistory_.RewritePrevious();
        if (previous.IsEmpty()) {
            // 이 frame의 움직임을 버렸다. 다시 갱신해도 되살리지 않는다.
            formerMatricesLod_ = NoFormerLod;
        } else {
            RemapPreviousSkinningMatrices(
                bones, pose, loaded_->inverseBindMatrices.View(), info.boneMap.View(), visibility,
                skinningHistory_.Current(), {former.boneMap.View(), formerMatrices_.View()},
                previous);
        }
    }

    skinningHistory_.EndFrame();

    skinningFrame_ = frame;
    skinningLayout_ = layout;
    hasSkinningFrame_ = true;
    return Result<void>::Success();
}

void SkinnedMeshComponent::KeepFormerMatrices(uint64 layout, uint64 frame) noexcept {
    // 한 frame에 LOD가 두 번 바뀌면 처음 둔 것이 지난 frame에 그린 것이다.
    if (formerMatricesLod_ != NoFormerLod && formerMatricesFrame_ == frame) {
        return;
    }

    formerMatricesLod_ = NoFormerLod;
    const bool isSameMesh = (skinningLayout_ >> SkinningLayoutLodBits) == loaded_->generation;
    if (!hasSkinningFrame_ || layout == skinningLayout_ || !isSameMesh) {
        return;
    }

    // 지난 갱신이 바로 앞 frame이면 그 현재이고, 이 frame이면 그 이전이다. 그 밖이면 이어지지
    // 않는다.
    const SkinningMatrixHistory& history = skinningHistory_;
    Span<const SkinningMatrix> drawn;
    if (skinningFrame_ + 1 == frame) {
        drawn = history.Current();
    } else if (skinningFrame_ == frame && !history.IsPreviousCopied()) {
        drawn = history.Previous();
    }

    const int32 lod = SkinningLod();
    if (drawn.IsEmpty() || drawn.Size() != loaded_->lods[static_cast<usize>(lod)].boneMap.Size()) {
        return;
    }

    formerMatrices_.Clear();
    if (auto kept = formerMatrices_.TryAppend(drawn); !kept) {
        if (!formerMatricesReported_) {
            formerMatricesReported_ = true;
            Log::Warning(LogSkinnedMeshLoad,
                         "Skinned mesh {Asset} has no motion in the frame its LOD changed: {Error}",
                         skinnedAsset_.asset, ErrorCodeName(kept.Error()));
        }

        return;
    }

    formerMatricesLod_ = lod;
    formerMatricesFrame_ = frame;
}

bool SkinnedMeshComponent::IsOnDedicatedServer() const noexcept {
    return HasWorld() && GetWorld().IsDedicatedServer();
}

void SkinnedMeshComponent::OnTick(const TickContext& context) noexcept {
    MeshComponent::OnTick(context);
    // follower는 leader Tick 뒤라(Tick 간선) 이번 프레임 leader pose를 옮긴다(38.8절).
    if (!leader_.IsNull()) {
        RefreshFollowerPose();
    }

    // UE TickComponent: LOD를 먼저 갱신한다(pose 평가 전). follower LOD는 leader가 정한다.
    (void)UpdateLodStatus();
    if (!leader_.IsNull()) {
        // leader의 bounds는 leader pose와 따로 바뀔 수 있어 늘 다시 구한다.
        InvalidateBounds();
        RefreshPendingSkinning(context.frameIndex);
        OnFollowerTick();
        return;
    }

    // pose 평가(파생 — 단일 클립)는 LOD 뒤·skinning 전이다(UE TickPose → RefreshBoneTransforms).
    // 물리 섞기가 있으면 skinning은 end physics가 한다(PhysicsModule 9.5절 PH9d2).
    OnPoseTick(context);
    if (DefersSkinningRefresh()) {
        return;
    }

    RefreshPendingSkinning(context.frameIndex);
}

void SkinnedMeshComponent::RefreshPendingSkinning(uint64 frame) noexcept {
    // 렌더러에 넘기지 않는 follower는 다시 보일 때까지 미룬다.
    if (skinningRefreshes_ == 0 || (!leader_.IsNull() && !RefreshesFollowerSkinning())) {
        return;
    }

    --skinningRefreshes_;
    if (discardedRevision_ > skinnedRevision_) {
        motionDiscardFrame_ = frame;
        hasMotionDiscard_ = true;
    }

    skinnedRevision_ = poseRevision_;
    if (hasMotionDiscard_ && motionDiscardFrame_ == frame) {
        // 이전 행렬이 이미 지금 것이라 맞출 것이 남지 않는다.
        skinningRefreshes_ = 0;
    }

    if (auto refreshed = RefreshSkinning(frame); !refreshed) {
        Log::Warning(LogSkinnedMeshLoad, "Skinned mesh {Asset} skinning was not refreshed: {Error}",
                     skinnedAsset_.asset, ErrorCodeName(refreshed.Error()));
    }
}

void SkinnedMeshComponent::RefreshFollowersFromLeader(uint64 frame) noexcept {
    if (!HasWorld()) {
        return;
    }

    // follower Tick과 같은 순서다(pose 복사 → bounds 무효 → skinning — OnTick follower 갈래).
    for (const ObjectHandle follower : followers_) {
        (void)GetWorld().With<SkinnedMeshComponent>(follower,
                                                    [&](SkinnedMeshComponent& component) noexcept {
                                                        component.FollowChangedPose(*this);
                                                        component.InvalidateBounds();
                                                        component.RefreshPendingSkinning(frame);
                                                    });
    }
}

uint32 SkinnedMeshComponent::NumBones() const noexcept {
    return loaded_ ? loaded_->bones.BoneCount() : 0;
}

int32 SkinnedMeshComponent::BoneIndex(Name bone) const noexcept {
    return loaded_ && !bone.IsNone() ? loaded_->bones.FindBone(bone) : -1;
}

Name SkinnedMeshComponent::BoneName(uint32 bone) const noexcept {
    return bone < NumBones() ? loaded_->bones.BoneName(bone) : Name{};
}

Result<Transform> SkinnedMeshComponent::BoneComponentTransform(uint32 bone) const noexcept {
    if (bone >= componentSpace_.Size()) {
        return Result<Transform>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Transform>::Success(componentSpace_[bone].ToTransform());
}

Result<Transform> SkinnedMeshComponent::BoneWorldTransform(uint32 bone) const noexcept {
    if (bone >= componentSpace_.Size()) {
        return Result<Transform>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<Transform>::Success(
        BoneWorld(bone, ComponentWorldTransform().ToTransform3d()).ToTransform());
}

bool SkinnedMeshComponent::DoesSocketExist(Name socket) const noexcept {
    return loaded_ && !socket.IsNone() &&
           (loaded_->bones.FindSocket(socket) >= 0 || loaded_->bones.FindBone(socket) >= 0);
}

Transform3d SkinnedMeshComponent::BoneWorld(uint32 bone,
                                            const Transform3d& componentWorld) const noexcept {
    return Transform3d::MultiplyDiscardShear(componentSpace_[bone].ToTransform().ToTransform3d(),
                                             componentWorld);
}

Transform SkinnedMeshComponent::SocketTransform(Name socket, SocketSpace space) const noexcept {
    // UE :3525–3590 순서다: 월드 값을 먼저 만들고(소켓 = local × (본 component × 컴포넌트) — 성분별
    // 합성은 결합법칙이 없어 순서를 따른다), 다른 공간은 월드 값의 상대 변환이다. 없는 이름이면
    // 컴포넌트 자신이다.
    const Transform3d componentWorld = ComponentWorldTransform().ToTransform3d();
    Transform3d world = componentWorld;
    if (loaded_ && !socket.IsNone()) {
        const PoseSkeleton& bones = loaded_->bones;
        const int32 socketIndex = bones.FindSocket(socket);
        const int32 bone = socketIndex >= 0 ? -1 : bones.FindBone(socket);
        if (socketIndex >= 0) {
            const PoseSocket& info = bones.Sockets()[static_cast<usize>(socketIndex)];
            if (space == SocketSpace::ParentBone) {
                return info.local.ToTransform();
            }

            // 붙은 본이 없으면 컴포넌트 변환 그대로다(UE도 소켓 local을 곱하지 않는다).
            if (info.bone >= 0) {
                world = Transform3d::MultiplyDiscardShear(
                    info.local.ToTransform().ToTransform3d(),
                    BoneWorld(static_cast<uint32>(info.bone), componentWorld));
            }
        } else if (bone >= 0) {
            world = BoneWorld(static_cast<uint32>(bone), componentWorld);
            if (space == SocketSpace::ParentBone) {
                // 부모 본 월드 기준, 루트 본은 컴포넌트 월드 기준이다(UE :3558–3566).
                const int32 parent = bones.ParentIndex(static_cast<uint32>(bone));
                const Transform3d base =
                    parent < 0 ? componentWorld
                               : BoneWorld(static_cast<uint32>(parent), componentWorld);
                return world.RelativeToDiscardShear(base).ToTransform();
            }
        }
    }

    if (space == SocketSpace::Component) {
        return world.RelativeToDiscardShear(componentWorld).ToTransform();
    }

    // World·Actor(없는 이름의 ParentBone도 — UE switch는 Actor·Component만 다룬다)다.
    Transform root;
    if (space == SocketSpace::Actor && TryOwnerRootTransform(root)) {
        return world.RelativeToDiscardShear(root.ToTransform3d()).ToTransform();
    }

    return world.ToTransform();
}

bool SkinnedMeshComponent::HasAnySockets() const noexcept {
    return loaded_ && (loaded_->bones.Sockets().Size() != 0 || loaded_->bones.BoneCount() != 0);
}

Result<void> SkinnedMeshComponent::CollectSockets(Array<ComponentSocket>& out) const noexcept {
    if (!loaded_ || loaded_->names == nullptr) {
        return Result<void>::Success();
    }

    const auto add = [&](Name name, ComponentSocketType type) noexcept -> Result<void> {
        auto text = loaded_->names->Acquire(name);
        if (!text) {
            return Result<void>::Failure(text.Error());
        }

        ComponentSocket item(out.GetAllocator());
        item.type = type;
        if (!item.name.TryAssign(text.Value().View()) || !out.TryPushBack(Move(item))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    };
    const PoseSkeleton& bones = loaded_->bones;
    for (const PoseSocket& socket : bones.Sockets()) {
        if (auto added = add(socket.name, ComponentSocketType::Socket); !added) {
            return added;
        }
    }

    for (uint32 bone = 0; bone < bones.BoneCount(); ++bone) {
        if (auto added = add(bones.BoneName(bone), ComponentSocketType::Bone); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool SkinnedMeshComponent::HasSocket(StringView socket) const noexcept {
    return DoesSocketExist(FindPoseName(socket));
}

Result<Transform> SkinnedMeshComponent::GetSocketTransform(StringView socket,
                                                           TransformSpace space) const noexcept {
    const SocketSpace target =
        space == TransformSpace::Component ? SocketSpace::Component : SocketSpace::World;
    return Result<Transform>::Success(SocketTransform(FindPoseName(socket), target));
}

Transform SkinnedMeshComponent::ComponentWorldTransform() const noexcept {
    return Transform(WorldQuaternion(), WorldLocation(), WorldScale3D());
}

bool SkinnedMeshComponent::TryOwnerRootTransform(Transform& out) const noexcept {
    const ObjectHandle owner = GetOwner();
    if (!HasWorld() || owner.IsNull()) {
        return false;
    }

    World& world = GetWorld();
    auto root =
        world.With<Actor>(owner, [](Actor& actor) noexcept { return actor.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return false;
    }

    if (root.Value() == Handle()) {
        out = ComponentWorldTransform();
        return true;
    }

    auto transform = world.With<SceneComponent>(root.Value(), [](SceneComponent& scene) noexcept {
        return Transform(scene.WorldQuaternion(), scene.WorldLocation(), scene.WorldScale3D());
    });
    if (!transform) {
        // 소유자의 root를 빌리지 못하는 것은 장부 불일치다(조용히 World로 넘기지 않는다).
        Log::Warning(LogSkinnedMeshLoad,
                     "Skinned mesh {Asset} cannot read its owner root transform: {Error}",
                     skinnedAsset_.asset, ErrorCodeName(transform.Error()));
        return false;
    }

    out = transform.Value();
    return true;
}

Name SkinnedMeshComponent::FindPoseName(StringView text) const noexcept {
    if (!loaded_ || loaded_->names == nullptr || text.IsEmpty()) {
        return Name{};
    }

    // 그 pool에 없는 원문이면 그런 이름의 본·소켓도 없다(NotFound).
    auto found = loaded_->names->TryFind(text);
    return found ? found.Value() : Name{};
}

Result<void> SkinnedMeshComponent::HideBone(uint32 bone) noexcept {
    if (!leader_.IsNull()) {
        // follower는 자기 숨김을 쓰지 않는다(UE ShouldUpdateBoneVisibility — :2119, :4424).
        if (!followerHideWarned_) {
            followerHideWarned_ = true;
            Log::Warning(LogSkinnedMeshLoad,
                         "Skinned mesh {Asset} follows a leader pose; hide bones on the leader",
                         skinnedAsset_.asset);
        }

        return Result<void>::Success();
    }

    if (!loaded_ || bone >= boneVisibility_.Size()) {
        return component_checks::Invalid();
    }

    boneVisibility_[bone] = BoneVisibility::ExplicitlyHidden;
    RebuildBoneVisibility();
    // UE bBoneVisibilityDirty(:2163)다.
    MarkSkinningDirty();
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::UnHideBone(uint32 bone) noexcept {
    if (!leader_.IsNull()) {
        // HideBone과 같다(무동작·Warning 한 번).
        return HideBone(bone);
    }

    if (!loaded_ || bone >= boneVisibility_.Size()) {
        return component_checks::Invalid();
    }

    boneVisibility_[bone] = BoneVisibility::Visible;
    RebuildBoneVisibility();
    MarkSkinningDirty();
    return Result<void>::Success();
}

bool SkinnedMeshComponent::IsBoneHidden(uint32 bone) const noexcept {
    if (!leader_.IsNull()) {
        // UE :4451–4466은 follower 본 번호를 그대로 넘긴다. Rocks는 본 표로 옮겨 묻는다(skinning이
        // 읽는 숨김과 같은 대응 — UE SkeletalRender.cpp:477–483, 38.8절). 표 밖이면 거짓이다.
        if (!HasWorld() || bone >= leaderBoneMap_.Size() || leaderBoneMap_[bone] < 0) {
            return false;
        }

        const uint32 mapped = static_cast<uint32>(leaderBoneMap_[bone]);
        auto hidden = GetWorld().With<SkinnedMeshComponent>(
            leader_, [mapped](SkinnedMeshComponent& leader) noexcept {
                return leader.IsBoneHidden(mapped);
            });
        return hidden && hidden.Value();
    }

    return loaded_ && bone < boneVisibility_.Size() &&
           boneVisibility_[bone] != BoneVisibility::Visible;
}

bool SkinnedMeshComponent::IsBoneHiddenByName(Name bone) const noexcept {
    const int32 index = BoneIndex(bone);
    return index >= 0 && IsBoneHidden(static_cast<uint32>(index));
}

void SkinnedMeshComponent::RebuildBoneVisibility() noexcept {
    ++boneVisibilityVersion_;
    // 부모 번호가 자식보다 작다(BoneHierarchy 불변식)라 한 번 훑으면 된다. 명시 숨김은 그대로,
    // 나머지는 부모가 Visible이면 Visible, 아니면 HiddenByParent다(UE :2124–2163).
    for (usize bone = 0; bone < boneVisibility_.Size(); ++bone) {
        if (boneVisibility_[bone] == BoneVisibility::ExplicitlyHidden) {
            continue;
        }

        const int32 parent = loaded_->bones.ParentIndex(static_cast<uint32>(bone));
        boneVisibility_[bone] =
            parent < 0 || boneVisibility_[static_cast<usize>(parent)] == BoneVisibility::Visible
                ? BoneVisibility::Visible
                : BoneVisibility::HiddenByParent;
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

AssetId SkinnedMeshComponent::MeshSlotMaterial(uint32 slot) const noexcept {
    return loaded_ && slot < loaded_->renderSlotMaterials.Size()
               ? loaded_->renderSlotMaterials[slot]
               : AssetId{};
}

bool SkinnedMeshComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    if (!loaded_ || !UsesLocalMeshBounds()) {
        return false;
    }

    local = ScaledMeshBounds(loaded_->bounds);
    return true;
}

bool SkinnedMeshComponent::TryLocalBoundsFromAssets(ComponentAssetBoundsSource& source,
                                                    ComponentBounds& local) const noexcept {
    ComponentBounds mesh;
    if (loaded_ || !UsesLocalMeshBounds() || !FindMeshBounds(&source, mesh)) {
        return false;
    }

    local = ScaledMeshBounds(mesh);
    return true;
}

bool SkinnedMeshComponent::UsesLocalMeshBounds() const noexcept {
    // follower는 leader 갈래가 월드 변환으로 계산하므로 CalcBounds로 넘긴다.
    return !includeComponentLocationIntoBounds_ && leader_.IsNull();
}

ComponentBounds SkinnedMeshComponent::ScaledMeshBounds(const ComponentBounds& mesh) const noexcept {
    // UE는 TransformBy 뒤 extent·반지름에 BoundsScale을 곱한다. 두 변환이 extent에 선형이므로 지역
    // 값에 먼저 곱해도 같다(30.3절).
    const double scale = static_cast<double>(boundsScale_);
    ComponentBounds scaled = mesh;
    scaled.boxExtent = scaled.boxExtent * scale;
    scaled.sphereRadius = scaled.sphereRadius * scale;
    return scaled;
}

ComponentBounds SkinnedMeshComponent::CalcBounds(const Transform& world) const noexcept {
    return CalcSkinnedBounds(world, nullptr);
}

bool SkinnedMeshComponent::TryBoundsFromAssets(const Transform& world,
                                               ComponentAssetBoundsSource& source,
                                               ComponentBounds& bounds) const noexcept {
    bool waits = WaitsForMesh();
    if (!waits && !leader_.IsNull() && HasWorld()) {
        auto leaderWaits = GetWorld().With<SkinnedMeshComponent>(
            leader_, [](SkinnedMeshComponent& leader) noexcept { return leader.WaitsForMesh(); });
        waits = leaderWaits && leaderWaits.Value();
    }

    if (!waits) {
        return false;
    }

    bounds = CalcSkinnedBounds(world, &source);
    return true;
}

bool SkinnedMeshComponent::WaitsForMesh() const noexcept {
    return !loaded_ && !skinnedAsset_.asset.IsNull();
}

bool SkinnedMeshComponent::FindMeshBounds(ComponentAssetBoundsSource* source,
                                          ComponentBounds& out) const noexcept {
    if (loaded_) {
        out = loaded_->bounds;
        return true;
    }

    return source != nullptr && WaitsForMesh() && source->Find(skinnedAsset_.asset, out);
}

ComponentBounds
SkinnedMeshComponent::CalcSkinnedBounds(const Transform& world,
                                        ComponentAssetBoundsSource* source) const noexcept {
    // 사본이 없으면 위치의 점이다(UE CalcMeshBound 끝 — 그 뒤 위치 상자 합치기는 같다).
    ComponentBounds mesh = MeshComponent::CalcBounds(world);
    ComponentBounds local;
    if (TryLeaderBounds(world, source, mesh)) {
        // UE CalcMeshBound 끝의 BoundsScale은 leader 갈래에도 곱한다.
        mesh = ScaledMeshBounds(mesh);
    } else if (FindMeshBounds(source, local)) {
        mesh = TransformComponentBounds(ScaledMeshBounds(local), world.ToMatrix());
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

    // 등록 전 편집이 남긴 표지는 지금 요청이 대신한다.
    meshReloadWaits_ = false;
    physicsAssetReloadWaits_ = false;
    RequestMeshLoad();
    RequestPhysicsAssetLoad();
    return Result<void>::Success();
}

void SkinnedMeshComponent::OnUnregister() noexcept {
    // follower는 사본을 놓기 전에 연결을 끊는다(사본 변경이 follower를 다시 맞추지 않게).
    ReleaseLeaderLinks();
    ReleaseMeshLoad();
    ReleasePhysicsAssetLoad();
    loadedPhysicsAsset_.Reset();
    (void)DropLoadedSkinnedMesh();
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

    // 새 판을 읽지 못하면 옛 사본을 쥔 채 옛 판으로 돌아간다(로더가 Error를 남긴다).
    if (error != ErrorCode::None && ready.refreshed) {
        ready.loader->KeepCurrentVersion(ready, error);
        return;
    }

    // 2) 범위를 나와 World 범위에서 넣는다. 컴포넌트가 이미 사라졌으면 With가 실패한다(무동작).
    (void)ready.world->With<SkinnedMeshComponent>(
        ready.component, [&](SkinnedMeshComponent& component) noexcept {
            if (error != ErrorCode::None) {
                // 실패는 준비로 친다(사본 없이 시작 — 33.4절). SkeletalMesh가 아닌 SkinnedAsset
                // 파생은 TypeMismatch로 온다(38.1절).
                Log::Warning(LogSkinnedMeshLoad, "Skinned mesh {Asset} failed to load: {Error}",
                             ready.asset, ErrorCodeName(error));
                component.OnSkinnedMeshLoadFailed();
                return;
            }

            auto applied = component.ApplyLoadedSkinnedMesh(ready.asset, shared);
            if (!applied && applied.Error() == ErrorCode::OutOfMemory) {
                Log::Warning(LogSkinnedMeshLoad,
                             "Skinned mesh {Asset} pose state could not be allocated", ready.asset);
            } else if (!applied) {
                // loader serial이 늦은 통지를 이미 거르므로 계약 위반이다(ERD77).
                Log::Error(LogSkinnedMeshLoad,
                           "Skinned mesh {Asset} load copy was rejected: {Error}", ready.asset,
                           ErrorCodeName(applied.Error()));
            }

            if (!applied) {
                component.OnSkinnedMeshLoadFailed();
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
        if (skinCacheUsage_[index] == usage) {
            return Result<void>::Success();
        }

        skinCacheUsage_[index] = usage;
        MarkRenderStateDirtyIfPresent();
        return NotifyChanged<&SkinnedMeshComponent::skinCacheUsage_>();
    }

    // 늘리기(UE 편집 배열 — 새 원소는 Auto). 할당 실패면 값 그대로다.
    if (auto grown = skinCacheUsage_.TryResize(index + 1); !grown) {
        return grown;
    }

    skinCacheUsage_[index] = usage;
    MarkRenderStateDirtyIfPresent();
    return NotifyChanged<&SkinnedMeshComponent::skinCacheUsage_>();
}

Result<void> SkinnedMeshComponent::SetForcedLodModel(int32 model) noexcept {
    if (model < 0) {
        return component_checks::Invalid();
    }

    ChangeFieldNow(EditEffect::Rebuild, &SkinnedMeshComponent::AssignForcedLodModel, model);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetMinLodModel(int32 lod) noexcept {
    if (lod < 0) {
        return component_checks::Invalid();
    }

    ChangeFieldNow(EditEffect::Rebuild, &SkinnedMeshComponent::AssignMinLodModel, lod);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetStreamingDistanceMultiplier(float multiplier) noexcept {
    if (!component_checks::NonNegative(multiplier)) {
        return component_checks::Invalid();
    }

    ChangeField(&SkinnedMeshComponent::AssignStreamingDistanceMultiplier, multiplier);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetWorldPositionOffsetDisableDistance(int32 distance) noexcept {
    if (distance < 0) {
        return component_checks::Invalid();
    }

    ChangeField(&SkinnedMeshComponent::AssignWorldPositionOffsetDisableDistance, distance);
    return Result<void>::Success();
}

Result<void> SkinnedMeshComponent::SetNanitePixelProgrammableDistance(float distance) noexcept {
    if (!component_checks::NonNegative(distance)) {
        return component_checks::Invalid();
    }

    ChangeField(&SkinnedMeshComponent::AssignNanitePixelProgrammableDistance, distance);
    return Result<void>::Success();
}

Result<void>
SkinnedMeshComponent::SetCapsuleIndirectShadowMinVisibility(float visibility) noexcept {
    if (!component_checks::InRange(visibility, 0.0f, 1.0f)) {
        return component_checks::Invalid();
    }

    ChangeField(&SkinnedMeshComponent::AssignCapsuleIndirectShadowMinVisibility, visibility);
    return Result<void>::Success();
}

} // namespace rocks
