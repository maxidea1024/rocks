#pragma once

#include <AssetCooker/CookProcessor.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshSource/MeshSourceTypes.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

// 스킨 메시 LOD에서 뺀 본이 취할 pose를 읽는다(Docs/Design/MeshAnimationAssets 6.8.7절, UE
// USkeletalMesh::GetBakePose와 FMeshBoneReduction::RetrieveBoneMatrices의 앞부분).
namespace rocks {

// 원본 LOD마다의 굽는 pose다. ReadSkeletalMeshBakePoses가 채운다.
struct SkeletalMeshBakePoses {
    explicit SkeletalMeshBakePoses(Allocator& allocator) noexcept
        : lods(allocator), poses(allocator) {
    }

    struct Lod {
        // poses의 번호다. 굽지 않으면 MeshNoIndex다.
        uint32 pose = MeshNoIndex;
        // 클립을 골랐지만 메시와 스켈레톤이 같은 것이 없어 굽지 않는지다. 부르는 쪽이 알린다.
        bool mismatched = false;
        // 읽은 LOD인지다. SkeletalMeshBakePoseInput::lod로 고르지 않은 LOD는 거짓이다.
        bool read = false;
    };

    // 원본 LOD lod의 pose다(메시 본마다 부모 기준 local). 굽지 않거나 없는 LOD면 비어 있다.
    ROCKS_MESHTOOLS_API Span<const Transform> PoseOf(uint32 lod) const noexcept;

    Array<Lod> lods;
    // 같은 클립을 쓰는 LOD는 하나를 함께 쓴다.
    Array<Array<Transform>> poses;
};

// ReadSkeletalMeshBakePoses의 입력이다. registry와 access는 필수이고, bulk와 dependencies는 굽는
// LOD가 있을 때만 필수다(없으면 진단 None·InvalidArgument).
struct SkeletalMeshBakePoseInput {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    ObjectHandle mesh{};
    // mesh가 든 패키지와 그 id, bulk 원본이다. 같은 패키지에 든 클립을 읽을 때 쓴다.
    AssetId asset{};
    ObjectHandle package{};
    PackageBulkSource* bulk = nullptr;
    // 클립 패키지를 여는 길이다.
    CookDependencyOpener* dependencies = nullptr;
    // 읽을 원본 LOD다. 그 LOD와, 그것이 줄이는 앞 LOD들만 읽는다. 다른 LOD의 클립은 열지 않으므로
    // 그 클립이 잘못되어도 실패하지 않는다. MeshNoIndex면 모두 읽는다.
    uint32 lod = MeshNoIndex;
};

// 원본 LOD lod가 본을 빼면서 클립의 pose를 굽는지다: 만들 수 있는 LOD이고, 메시에 있는 뺄 본(루트
// 제외)과 bakePose나 bakePoseOverride가 있다. 거짓이면 그 LOD의 클립은 결과에 영향이 없다.
//
// 계약: lod < mesh.sourceLods.Size().
ROCKS_MESHTOOLS_API bool SkeletalMeshLodBakesPose(const SkeletalMesh& mesh, uint32 lod) noexcept;

// 굽는 LOD마다 클립의 첫 프레임을 메시 본의 local pose로 풀어 out에 쓴다. bakePoseOverride,
// bakePose 차례로 보고 메시와 스켈레톤이 같은 첫 클립을 쓴다. 굽는 LOD가 없으면 아무것도 열지
// 않는다.
//
// - 재생과 같은 리타깃을 적용한다. 가산 클립도 원본에 적힌 값을 그대로 쓴다.
// - 클립에 트랙이 없는 본은 기준 pose와 bit까지 같다.
// - 스켈레톤에 없는 메시 본, 클립의 retargetSource가 스켈레톤에 없음은 재생처럼 기준 pose로
// 넘어가고
//   알리지 않는다(UE와 같다).
//
// 클립 패키지를 열 수 있으므로 메시를 빌리지 않은 채 부른다.
// 스레드: Registry 소유 스레드 전용이다.
// 오류(failure의 asset은 메시, related는 클립): input.lod가 LOD 수 밖 InvalidArgument(진단 None),
// 클립을 열 수 없거나 없음·AnimationClip이 아님 MissingDependency, 클립 원본이 잘못됨
// InvalidClipData·CorruptPackage, 메시 본이나 스켈레톤이 잘못됨은 BuildPoseSkeleton의 진단,
// Registry·할당 오류는 None이다. 실패하면 out은 그대로다.
//
// 사용 예:
//   SkeletalMeshBakePoses poses(allocator);
//   AssetDiagnostic failure;
//   if (auto read = ReadSkeletalMeshBakePoses(input, poses, &failure); !read) { return read; }
//   removal.bakePose = poses.PoseOf(lod);
ROCKS_MESHTOOLS_API Result<void> ReadSkeletalMeshBakePoses(const SkeletalMeshBakePoseInput& input,
                                                           SkeletalMeshBakePoses& out,
                                                           AssetDiagnostic* failure) noexcept;

} // namespace rocks
