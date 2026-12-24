#pragma once

#include <Animation/BoneHierarchy.h>
#include <AnimationTools/SkeletonImport.h>
#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Mesh/Common/MeshLodImportFile.h>
#include <MeshSource/MeshSource.h>
#include <MeshSource/MeshSourceData.h>
#include <Object/AssetId.h>

// 스킨 메시의 본과 가중치만 다른 파일의 것으로 바꾸는 함수들이다(Docs/Design/MeshEditor 11.3절 3,
// UE Reimport Skinning And Weights Only). 차례는 PlanSkeletalSkin(검사와 새 값 — 메시를 바꾸지
// 않음) → StageSkeletalSkin(원본 bulk를 열린 패키지에 둠) → 편집 안에서 ApplySkeletalSkin이고,
// 편집이 실패하면 UnstageSkeletalSkin으로 bulk를 뗀다.
namespace rocks {

class EditorPackageSet;
class SkeletalMesh;
class Skeleton;

// 파일의 본과 가중치를 메시에 쓸 수 없는 까닭이다.
enum class SkeletalSkinIssue : uint8 {
    None,
    // 파일에 본이 없다.
    NoBones,
    // 파일에 스킨 가중치가 없다.
    NoWeights,
    // 파일에 삼각형이 없다.
    NoTriangles,
    // 파일의 본 계층이 잘못되었다(bone — 본이 너무 많은 것처럼 본 하나의 잘못이 아니면 비어 있다).
    InvalidBones,
    // 남는 LOD(lod)의 정점이 쓰는 본(bone)이 파일에 없다. LOD 0이면 파일에 없는 가중치 프로필이
    // 쓰는 본이다.
    LodBone,
    // 메시 소켓(owner)의 본(bone)이 파일에 없다.
    SocketBone,
    // 천(owner)이 쓰는 본(bone)이 파일에 없다.
    ClothBone,
    // 파일의 본(bone)이 스켈레톤과 어긋난다(부모가 다르거나 뿌리가 다르다).
    SkeletonMismatch,
    // 스켈레톤에 더할 본(bone)이 그 스켈레톤의 가상 본과 이름이 같다.
    VirtualBoneName,
};

struct SkeletalSkinDiagnostic {
    SkeletalSkinIssue issue = SkeletalSkinIssue::None;
    Name bone{};
    Name owner{};
    uint32 lod = 0;
};

// LOD 하나의 메모리 원본이다. hasSource·hasBakedSource는 메시 LOD의 값과 같다.
struct SkeletalSkinLod {
    explicit SkeletalSkinLod(Allocator& allocator) noexcept
        : source(allocator), bakedSource(allocator) {
    }

    uint32 lod = 0;
    bool hasSource = false;
    bool hasBakedSource = false;
    MeshSource source;
    MeshSource bakedSource;
};

// 메시에 쓸 새 값이다. allocator는 메시 객체의 할당기(ObjectRegistry::ObjectAllocator)다.
struct SkeletalSkinPlan {
    explicit SkeletalSkinPlan(Allocator& allocator) noexcept : bones(allocator), lods(allocator) {
    }

    // 파일의 본으로 만든 메시 본 계층이다.
    BoneHierarchy bones;
    // 부르기 전에는 원본이나 구운 원본이 있는 메시의 모든 LOD(번호 순), 부른 뒤에는 바뀐 LOD다.
    Array<SkeletalSkinLod> lods;
    // 가까운 정점을 찾지 못해 본 0에 붙인 LOD 0의 정점 수다.
    uint32 unmatched = 0;
    // 스켈레톤에 더할 본 수다. 0이 아니면 ApplySkeletalSkin이 스켈레톤도 고친다.
    uint32 addedBones = 0;
};

// 바꾼 LOD 하나의 저장한 원본이다.
struct StagedSkeletalSkinLod {
    explicit StagedSkeletalSkinLod(Allocator& allocator) noexcept
        : source(allocator), bakedSource(allocator) {
    }

    uint32 lod = 0;
    bool hasSource = false;
    bool hasBakedSource = false;
    MeshSourceData source;
    MeshSourceData bakedSource;
};

// StageSkeletalSkin의 결과다. allocator는 메시 객체의 할당기다(원본 기록을 메시로 옮긴다).
struct StagedSkeletalSkin {
    explicit StagedSkeletalSkin(Allocator& allocator) noexcept : lods(allocator), bulk(allocator) {
    }

    // ApplySkeletalSkin이 메시로 옮긴다.
    Array<StagedSkeletalSkinLod> lods;
    // 패키지에 둔 bulk 전부다. 옮긴 뒤에도 남아 UnstageSkeletalSkin이 뗄 수 있다.
    Array<BulkDataRef> bulk;
};

// 파일의 본(bones)과 가중치(file — 본 번호는 bones의 번호)로 mesh를 바꿀 새 값을 plan에 만든다.
// - 메시의 본은 파일의 본이 된다. 기준 자세도 파일의 것이다(UE와 같다).
// - LOD 0의 형상은 그대로 두고 file의 가중치를 옮긴다(TransferSkinWeights). 파일의 프로필은 메시가
//   아는 것만 읽고, 파일에 없는 프로필은 옛 것을 남긴다.
// - 남는 가중치(다른 LOD, 파일에 없는 프로필)의 본 번호를 이름으로 새 본에 맞춘다. 본 번호가
// 그대로인 LOD는 plan.lods에서 빠진다.
// - 남는 LOD·소켓·천이 쓰는 본이 파일에 없으면 실패한다. 옛 메시에도 없던 본은 보지 않는다.
// - skeleton(메시의 스켈레톤, 없으면 null)에 본을 합칠 수 있는지 본다.
//
// 사용 예:
//   SkeletalSkinPlan plan(registry.ObjectAllocator());   // plan.lods에 메시 원본을 모두 읽어 둔다
//   SkeletalSkinDiagnostic problem;
//   if (!PlanSkeletalSkin(mesh, skeleton, read.bones.View(), read.source, names, plan, &problem)) {
//       ShowReason(problem);
//   }
//
// 오류: SkeletalSkinIssue의 까닭 InvalidArgument(problem에 까닭), plan.lods가 메시에서 원본이 있는
// LOD와 맞지 않거나(빠진 LOD, 다른 차례, hasSource·hasBakedSource가 다름) LOD 0에 원본이 없음
// InvalidArgument(까닭 없음), file이나 메시 원본의 본 번호가 상함 CorruptData, 이름 intern 오류,
// 할당 실패. 실패하면 plan과 file은 버린다. mesh와 skeleton은 늘 그대로다.
ROCKS_MESHTOOLS_API Result<void>
PlanSkeletalSkin(const SkeletalMesh& mesh, const Skeleton* skeleton,
                 Span<const SkeletonImportBone> bones, MeshSource& file, NamePool& names,
                 SkeletalSkinPlan& plan, SkeletalSkinDiagnostic* problem = nullptr) noexcept;

// plan의 원본을 id 패키지의 저장 전 bulk로 둔다. 패키지는 열려 있어야 한다. 오류는
// StageMeshSource와 같다. 실패하면 둔 bulk를 모두 떼고 out은 그대로다.
ROCKS_MESHTOOLS_API Result<void> StageSkeletalSkin(EditorPackageSet& packages, AssetId id,
                                                   const SkeletalSkinPlan& plan, NamePool& names,
                                                   StagedSkeletalSkin& out) noexcept;

// StageSkeletalSkin이 둔 bulk를 뗀다(편집이 실패했을 때 — 메시가 가리키면 부르지 않는다).
ROCKS_MESHTOOLS_API void UnstageSkeletalSkin(EditorPackageSet& packages, AssetId id,
                                             const StagedSkeletalSkin& staged) noexcept;

// plan과 staged를 mesh에 쓴다. file은 contentSources.skinWeights가 되고(빈 자리면 기본 원본의 파일)
// contentSources.last는 SkinWeights다. plan.addedBones가 0이 아니면 skeleton에 본을 더한다. 천의 본
// 번호를 새 본에 맞춘다. 소켓·섹션·LOD 설정은 그대로다.
//
// 전제: PlanSkeletalSkin 뒤로 mesh와 skeleton이 바뀌지 않았다. staged와 file의 할당기는 메시 객체의
// 할당기다.
// 오류: staged의 LOD가 plan이나 메시와 맞지 않거나 본을 더할 스켈레톤이 없음
// InvalidArgument(아무것도 쓰지 않는다), 본을 더한 스켈레톤이 ValidateSkeleton을 통과하지
// 못함(전부터 잘못된 스켈레톤)과 할당 실패(일부를 고친 뒤다 — 부르는 쪽이 연 Transaction을 취소해
// 메시와 스켈레톤을 되돌린다).
ROCKS_MESHTOOLS_API Result<void> ApplySkeletalSkin(SkeletalMesh& mesh, Skeleton* skeleton,
                                                   NamePool& names, SkeletalSkinPlan&& plan,
                                                   StagedSkeletalSkin& staged,
                                                   MeshLodImportFile&& file) noexcept;

} // namespace rocks
