#pragma once

#include "../../AssetRuntime/Tests/AssetTestSupport.h"
#include "../../Mesh/Tests/SkinnedLodTestSupport.h"

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRegionSampling.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSamplingRegion.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>

#include <string.h>

// SkeletalMesh 포트 시험의 쿠킹 스킨 메시 조각과 패키지다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.12절). EnginePlume World 시험 틀
// (EnginePlumeSkeletalMeshWorld.h)과 PlumeCook 끝에서 끝 시험(PlumeSkeletalMeshCookTests.cpp)이
// 같은 사각형·inverse bind 조각을 쓴다. 다른 모듈의 Private 헤더를 읽지 않는다.
namespace rocks::skeletal_mesh_package_test {

using namespace rocks::asset_test;
using skinned_lod_test_support::SkinnedLodLayout;
using skinned_lod_test_support::SkinnedLodVertex;

// 사각형 하나의 꼭짓점·index 수다.
inline constexpr uint32 SkinnedQuadCorners = 4;
inline constexpr uint32 SkinnedQuadIndices = 6;

// 사각형 하나(z = 0 평면, 왼쪽 아래 left, 한 변 size, 꼭짓점 차례 (left, 0)·(left + size, 0)·
// (left + size, size)·(left, size), 모든 정점이 boneMap 번호 bone 하나에 무게 255)를
// vertices·indices 끝에 더한다.
inline bool AppendSkinnedQuad(Array<SkinnedLodVertex>& vertices, Array<uint32>& indices, float left,
                              float size, uint16 bone) noexcept {
    constexpr uint32 Triangles[SkinnedQuadIndices] = {0, 2, 1, 0, 3, 2};
    const uint32 first = static_cast<uint32>(vertices.Size());
    const Vec3 corners[SkinnedQuadCorners] = {Vec3(left, 0.0f, 0.0f), Vec3(left + size, 0.0f, 0.0f),
                                              Vec3(left + size, size, 0.0f),
                                              Vec3(left, size, 0.0f)};
    for (const Vec3& corner : corners) {
        SkinnedLodVertex vertex;
        vertex.base.position = corner;
        vertex.bones[0] = bone;
        vertex.weights[0] = 255;
        if (!vertices.TryPushBack(vertex)) {
            return false;
        }
    }

    for (const uint32 index : Triangles) {
        if (!indices.TryPushBack(first + index)) {
            return false;
        }
    }

    return true;
}

// 메시 뼈 수 × 항등 inverse bind를 bulk에 두고 렌더 데이터에 건다(스키닝 값 = component 공간 뼈
// 값 × bind 위치).
inline bool AddIdentityInverseBinds(SkeletalMesh& mesh, MemoryBulkSource& bulk,
                                    Allocator& allocator) noexcept {
    constexpr float Identity[16] = {1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f,
                                    0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f};
    Array<uint8> bytes(allocator);
    const usize bones = mesh.bones.bones.Size();
    if (!bytes.TryResize(bones * sizeof(Identity))) {
        return false;
    }

    for (usize bone = 0; bone < bones; ++bone) {
        memcpy(bytes.Data() + bone * sizeof(Identity), Identity, sizeof(Identity));
    }

    auto stored = bulk.Add(Move(bytes));
    if (!stored) {
        return false;
    }

    mesh.renderData.inverseBindMatrices = stored.Value();
    return true;
}

// vertices·indices로 렌더 LOD 하나를 렌더 데이터 끝에 더한다(boneMap = 0 … boneMapSize − 1, 정점
// byte는 bulk).
inline bool AddSkinnedRenderLod(SkeletalMesh& mesh, MemoryBulkSource& bulk, Allocator& allocator,
                                Span<const SkinnedLodVertex> vertices, Span<const uint32> indices,
                                usize boneMapSize) noexcept {
    auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
    Array<uint8> bytes(allocator);
    SkinnedLodLayout layout;
    layout.boneMapSize = boneMapSize;
    if (!lod || !skinned_lod_test_support::WriteSkinnedLod(*lod.Value(), bytes, vertices, indices,
                                                           layout)) {
        return false;
    }

    auto stored = bulk.Add(Move(bytes));
    if (!stored) {
        return false;
    }

    lod.Value()->data = stored.Value();
    return true;
}

// --- 끝에서 끝 메시(PlumeCook) ---

// 뼈 둘이다: root(항등), leg(root 아래, Z 90° 회전·(0, 0, −10) 이동). 메시 정점은 모두 leg에 붙어
// 스키닝 값이 leg component 공간 변환 × bind 위치다(회전이 있어 bind 위치와 다르다).
inline constexpr StringView PackageRootBone = "root";
inline constexpr StringView PackageLegBone = "leg";
inline constexpr int32 PackageBoneCount = 2;
inline constexpr int32 PackageLeg = 1;
inline constexpr float PackageQuadSize = 10.0f;
// 패키지 메시마다 LOD 0 삼각형·정점 전부를 담는 쿠킹 표본 영역 이름이다(면적 가중 표 없음).
inline constexpr StringView PackageBodyRegion = "Body";

inline Transform PackageLegLocal() noexcept {
    return Transform(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), math::Pi<double> * 0.5),
                     Vec3d(0.0, 0.0, -10.0), Vec3d(1.0, 1.0, 1.0));
}

// leg의 component 공간(기준 pose) 변환이다(root가 항등이라 local과 같다).
inline Transform PackageLegComponent() noexcept {
    return PackageLegLocal();
}

// 뼈 둘을 hierarchy에 둔다(이름은 names 이름표).
inline bool FillPackageBones(BoneHierarchy& hierarchy, NamePool& names,
                             Allocator& allocator) noexcept {
    const StringView boneNames[PackageBoneCount] = {PackageRootBone, PackageLegBone};
    const int32 parents[PackageBoneCount] = {-1, 0};
    const Transform locals[PackageBoneCount] = {Transform::Identity(), PackageLegLocal()};
    for (int32 index = 0; index < PackageBoneCount; ++index) {
        auto name = names.TryIntern(boneNames[index]);
        BoneInfo bone(allocator);
        if (!name) {
            return false;
        }

        bone.name = name.Value();
        bone.parentIndex = parents[index];
        if (!hierarchy.bones.TryPushBack(Move(bone)) ||
            !hierarchy.referencePose.TryPushBack(locals[index])) {
            return false;
        }
    }

    return true;
}

// mesh에 LOD 0 삼각형 triangles개·정점 vertices개 전부를 담는 쿠킹 영역 PackageBodyRegion을 둔다
// (원본 영역과 쿠킹 결과를 같은 차례로). 실패하면 false다.
inline bool AddPackageBodyRegion(SkeletalMesh& mesh, NamePool& names, Allocator& allocator,
                                 uint32 triangles, uint32 vertices) noexcept {
    auto name = names.TryIntern(PackageBodyRegion);
    if (!name) {
        return false;
    }

    SkeletalMeshSamplingRegion region(allocator);
    region.name = name.Value();
    region.lodIndex = 0;
    SkeletalMeshRegionSampling cooked(allocator);
    cooked.lod = 0;
    cooked.lodTriangleCount = triangles;
    for (uint32 index = 0; index < triangles; ++index) {
        if (!cooked.triangles.TryPushBack(static_cast<int32>(index))) {
            return false;
        }
    }

    for (uint32 index = 0; index < vertices; ++index) {
        if (!cooked.vertices.TryPushBack(static_cast<int32>(index))) {
            return false;
        }
    }

    return mesh.samplingRegions.TryPushBack(Move(region)) &&
           mesh.renderData.samplingRegions.TryPushBack(Move(cooked));
}

// 쿠킹 스켈레톤 패키지 하나와 스킨 메시 패키지들의 byte다(WriteSkeletalPackages가 채움).
struct SkeletalPackageSet {
    explicit SkeletalPackageSet(Allocator& allocator) noexcept
        : skeleton(allocator), meshes(allocator) {
    }

    Array<uint8> skeleton;
    Array<Array<uint8>> meshes;
};

// 쿠킹 스켈레톤 패키지와 그 스켈레톤을 쓰는 쿠킹 스킨 메시 패키지(meshAssets 차례) byte를 out에
// 쓴다. 메시마다 LOD 하나에 사각형 quads[i]개(i번 사각형은 x = 2·크기·i에서 시작, 모두 leg에
// 붙음)와 그 전부를 담는 영역 PackageBodyRegion을 둔다. 실패하면 false다.
inline bool WriteSkeletalPackages(Allocator& allocator, ObjectRegistry& registry, NamePool& names,
                                  AssetId skeletonAsset, Span<const AssetId> meshAssets,
                                  Span<const uint32> quads, SkeletalPackageSet& out) noexcept {
    if (meshAssets.Size() != quads.Size()) {
        return false;
    }

    auto skeletonPackage =
        NewPackage(registry, registry.OwnerAccess(), skeletonAsset, PackageKind::Cooked);
    if (!skeletonPackage) {
        return false;
    }

    const ObjectHandle skeleton = Make<Skeleton>(registry, GeneratedType<Skeleton>::Id(),
                                                 skeletonPackage.Value().Handle(), "");
    auto* skeletonValue = Pointer<Skeleton>(registry, skeleton);
    if (skeletonValue == nullptr || !FillPackageBones(skeletonValue->bones, names, allocator)) {
        return false;
    }

    for (int32 bone = 0; bone < PackageBoneCount; ++bone) {
        if (!skeletonValue->retargetModes.TryPushBack(BoneTranslationRetarget::Animation)) {
            return false;
        }
    }

    out.skeleton = Write(allocator, registry, skeletonPackage.Value().Handle(), CookedOptions());
    if (out.skeleton.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < meshAssets.Size(); ++index) {
        auto package =
            NewPackage(registry, registry.OwnerAccess(), meshAssets[index], PackageKind::Cooked);
        if (!package) {
            return false;
        }

        const ObjectHandle mesh = Make<SkeletalMesh>(registry, GeneratedType<SkeletalMesh>::Id(),
                                                     package.Value().Handle(), "");
        auto* meshValue = Pointer<SkeletalMesh>(registry, mesh);
        if (meshValue == nullptr ||
            !registry.SetReference(registry.OwnerAccess(), mesh, meshValue->skeleton, skeleton)) {
            return false;
        }

        MemoryBulkSource bulk(allocator);
        const bool filled =
            WithBorrow<SkeletalMesh>(registry, mesh, [&](SkeletalMesh& value) noexcept {
                if (!registry.AddElement(registry.OwnerAccess(), mesh, value.materialSlots) ||
                    !FillPackageBones(value.bones, names, allocator) ||
                    !AddIdentityInverseBinds(value, bulk, allocator)) {
                    return false;
                }

                value.renderData.box =
                    Box<double>(Vec3d(-100.0, -100.0, -100.0), Vec3d(100.0, 100.0, 100.0));
                value.renderData.sphereRadius = 200.0;
                Array<SkinnedLodVertex> vertices(allocator);
                Array<uint32> indices(allocator);
                for (uint32 quad = 0; quad < quads[index]; ++quad) {
                    const float left = static_cast<float>(quad) * 2.0f * PackageQuadSize;
                    if (!AppendSkinnedQuad(vertices, indices, left, PackageQuadSize,
                                           static_cast<uint16>(PackageLeg))) {
                        return false;
                    }
                }

                return AddSkinnedRenderLod(value, bulk, allocator, vertices.View(), indices.View(),
                                           static_cast<usize>(PackageBoneCount)) &&
                       AddPackageBodyRegion(value, names, allocator,
                                            static_cast<uint32>(indices.Size() / 3),
                                            static_cast<uint32>(vertices.Size()));
            });
        if (!filled) {
            return false;
        }

        PackageWriteOptions options = CookedOptions();
        options.bulkSource = &bulk;
        Array<uint8> bytes = Write(allocator, registry, package.Value().Handle(), options);
        if (bytes.IsEmpty() || !out.meshes.TryPushBack(Move(bytes))) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::skeletal_mesh_package_test
