#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Cloth/ClothCollisionExtract.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingDataCopy.h>
#include <Mesh/SkeletalMesh/Clothing/SkeletalMeshClothingValidation.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshValidation.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAssetValidation.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>

#include "SkinnedMeshClothRead.h"

namespace rocks {

namespace {

// SkinnedMeshComponent.cpp의 메시 로드 범주와 같은 이름이다(13.3.14절 — LogSkinnedMeshLoad).
constexpr LogCategory LogSkinnedClothLoad{"WorldIntegration.SkinnedMeshLoad"};

// 천 몫 전체를 비운다(CXD35).
void ClearSkinnedMeshCloth(SkinnedMeshShared& out) noexcept {
    out.cloth.Clear();
    for (SkinnedMeshLodInfo& lod : out.lods) {
        lod.clothDataIndices.Clear();
    }
}

// 천 physics asset을 풀어 검증하고 충돌을 꺼낸다(11.2.2절). 오류: registry 없음(NotFound), 풀기
// 실패(그 오류), 검증 위반(CorruptData 등), 꺼내기 실패, 할당 실패.
Result<void> ExtractSkinnedClothCollision(ObjectRegistry* registry, ObjectHandle object,
                                          Span<const Name> boneNames, double rootBoneScale,
                                          ClothCollisionData& out) noexcept {
    if (registry == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const auto access = registry->OwnerAccess();
    auto borrowed = registry->Resolve<PhysicsAsset>(access, object);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    // convex 점 bulk를 읽고 검증할 outermost Package다(패키지는 에셋과 함께 상주).
    auto outermost = registry->GetOutermost(access, object);
    if (!outermost) {
        return Result<void>::Failure(outermost.Error());
    }

    auto package = registry->Resolve<Package>(access, outermost.Value());
    if (!package) {
        return Result<void>::Failure(package.Error());
    }

    auto packageValue = package.Value().Get();
    if (!packageValue) {
        return Result<void>::Failure(packageValue.Error());
    }

    const PhysicsAsset& asset = *value.Value();
    if (auto valid = ValidatePhysicsAsset(asset, *packageValue.Value(), out.spheres.GetAllocator());
        !valid) {
        return valid;
    }

    return ExtractClothCollision(asset, packageValue.Value(), boneNames, rootBoneScale, out);
}

} // namespace

Result<void> ReadSkinnedMeshCloth(const SkeletalMesh& mesh, ObjectRegistry* registry,
                                  SkinnedMeshShared& out) noexcept {
    ROCKS_ASSERT(out.cloth.IsEmpty());
    if (!out.HasRenderData()) {
        return Result<void>::Success();
    }

    const SkeletalMeshRenderData& render = mesh.renderData;
    ROCKS_ASSERT(render.lods.Size() == out.lods.Size());
    // LOD마다 천 데이터 번호다(섹션 차례 — LOD 안에서 겹치지 않는다, 로드 검증 7.7.4절).
    for (usize index = 0; index < render.lods.Size(); ++index) {
        const SkinnedRenderLod& source = render.lods[index];
        Array<uint32>& indices = out.lods[index].clothDataIndices;
        if (auto reserved = indices.TryReserve(source.clothSections.Size()); !reserved) {
            return reserved;
        }

        for (const SkinnedClothSection& section : source.clothSections) {
            // 용량을 앞에서 잡았다.
            (void)indices.TryPushBack(section.dataIndex);
        }
    }

    if (mesh.clothing.Size() == 0) {
        return Result<void>::Success();
    }

    // 천 데이터 로드 검증(ClothSimulation 7.4절 — 렌더 검증은 천 섹션만 본다)이다.
    MeshDiagnostic failure;
    if (auto valid = ValidateSkeletalMeshClothing(mesh, &failure); !valid) {
        if (valid.Error() == ErrorCode::OutOfMemory) {
            return valid;
        }

        Log::Warning(LogSkinnedClothLoad,
                     "Skinned mesh {Mesh} clothing is not used: {Error} ({Issue}, cloth {Index}, "
                     "LOD {Lod}, item {Item})",
                     mesh.Id(), ErrorCodeName(valid.Error()), MeshIssueName(failure.issue),
                     failure.index, failure.attribute, failure.count);
        ClearSkinnedMeshCloth(out);
        return Result<void>::Success();
    }

    Allocator& allocator = out.cloth.GetAllocator();
    Array<Name> boneNames(allocator);
    if (auto reserved = boneNames.TryReserve(mesh.bones.bones.Size()); !reserved) {
        return reserved;
    }

    for (const BoneInfo& bone : mesh.bones.bones) {
        // 용량을 앞에서 잡았다.
        (void)boneNames.TryPushBack(bone.name);
    }

    // UE RootBoneScale: 메시 기준 pose 0번 본 scale의 X다(본이 없으면 1 — 11.2.3절).
    const double rootBoneScale =
        mesh.bones.referencePose.IsEmpty() ? 1.0 : mesh.bones.referencePose[0].scale.x;
    if (auto reserved = out.cloth.TryReserve(mesh.clothing.Size()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        const ClothingData& source = mesh.clothing[index];
        SkinnedMeshCloth cloth(allocator);
        auto data = UniquePtr<ClothingData>::TryMake(allocator, allocator);
        if (!data) {
            return Result<void>::Failure(data.Error());
        }

        if (auto copied = CopyClothingData(source, *data.Value()); !copied) {
            return copied;
        }

        cloth.data = Move(data.Value());
        const ObjectHandle physicsAsset = source.physicsAsset.Handle();
        if (!physicsAsset.IsNull()) {
            cloth.hasCollision = true;
            if (auto extracted = ExtractSkinnedClothCollision(
                    registry, physicsAsset, boneNames.View(), rootBoneScale, cloth.collision);
                !extracted) {
                if (extracted.Error() == ErrorCode::OutOfMemory) {
                    return extracted;
                }

                Log::Warning(LogSkinnedClothLoad,
                             "Skinned mesh {Mesh} clothing is not used: {Error} (cloth {Index} "
                             "physics asset)",
                             mesh.Id(), ErrorCodeName(extracted.Error()),
                             static_cast<uint64>(index));
                ClearSkinnedMeshCloth(out);
                return Result<void>::Success();
            }
        }

        // 용량을 앞에서 잡았다.
        (void)out.cloth.TryPushBack(Move(cloth));
    }

    return Result<void>::Success();
}

} // namespace rocks
