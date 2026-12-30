#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightTarget.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshSource/MeshSourceTypes.h>
#include <MeshTools/Clothing/ClothColorChannel.h>
#include <MeshTools/SkeletalMeshBakePose.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

// 스킨 메시 천 편집 함수 층이다(Docs/Design/MeshEditor 5장 MX3 — UE ClothingAssetFactory·
// SkeletalMeshClothingSystemUtilities·SClothAssetSelector의 데이터 동작). UI 없는 함수이고 메시
// 편집기 천 패널(MX4·MX5)이 편집 명령 안에서 부른다.
//
// 공통 규칙:
// - 메시 객체는 호출자가 쓰기 Borrow를 쥔 상태다(편집 명령 안). 메시 Registry 소유 스레드에서
//   부른다.
// - 실패하면 메시는 그대로다. 실패 진단은 code InvalidSetting·error InvalidArgument(할당 실패는
//   code None·OutOfMemory·issue None)·issue(MeshSourceTypes.h 천 편집 issue)·index(걸린 번호)다.
// - 경고는 context.warnings에 code None·error None으로 더한다(warnings가 없으면 내지 않는다):
//   ClothLodVertexBudget(index 정점 수·count 예산), ClothEditBone(index 천·count 없는 본 수).
// - 성공 뒤 메시는 ValidateSkeletalMeshClothing을 통과한다(원본 패키지 — lodMap 길이는 원본
//   LOD 수).
namespace rocks {

// 천 편집 문맥이다.
struct ClothEditContext {
    // clothing 원소 추가·삭제·physicsAsset 참조 쓰기를 하는 Registry다(필수).
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    // 고칠 SkeletalMesh 객체다(그 Registry 안 — 함수 인자 mesh가 이 객체의 값이다).
    ObjectHandle mesh;
    // 원본 bulk를 담은 문서 패키지다(만들기 두 함수만 쓴다).
    const Package* package = nullptr;
    // 그 Registry의 Name pool이다(이름 intern·원본 로드 — 만들기·이름 바꾸기가 쓴다).
    NamePool* names = nullptr;
    // 경고 출력이다(없어도 된다).
    Array<MeshDiagnostic>* warnings = nullptr;
    // LOD가 뺀 본이 취할 pose다(ReadSkeletalMeshBakePoses — 만들기 두 함수만 쓴다). 메시를 빌리기
    // 전에 읽는다. 섹션의 LOD나 그것이 줄이는 앞 LOD가 pose를 굽는데 읽은 값이 없으면
    // ClothEditBakePose 실패다. 클립의 스켈레톤이 메시와 달라 굽지 못한 LOD는 같은 issue의
    // 경고(SkeletonMismatch)다.
    const SkeletalMeshBakePoses* bakePoses = nullptr;
};

// 메시를 고친 뒤 붙일 섹션을 찾지 못해 떨어진 천 바인딩이다(LOD 임포트·LOD 설정 편집이 알린다).
// 천 에셋은 그대로다.
struct LostClothBinding {
    // 고친 뒤의 원본 LOD 번호다.
    uint32 lod = 0;
    // 천 번호(SkeletalMesh::clothing)다.
    uint32 cloth = 0;
};

// 섹션에서 천 만들기 설정이다(UE FSkeletalMeshClothBuildParams의 데이터 칸).
struct ClothFromSectionSettings {
    // 천 이름이다(만들기는 앞뒤 공백을 자르지 않는다 — UE Factory). 가리키는 문자열은 부르는 동안
    // 살아 있어야 한다.
    StringView name;
    // 섹션을 그리지 않게 한다(섹션 disabled — UE bRemoveFromMesh).
    bool removeFromMesh = false;
    // 충돌 physics asset이다(없으면 빈 handle).
    ObjectHandle physicsAsset;
    // 시뮬레이션 정점 예산이다(0 이하 = 끔). 넘으면 경고 ClothLodVertexBudget이다(UE 에디터 설정
    // [ClothSettings] LODVertexBudget — UI가 읽어 넘긴다).
    int32 vertexBudget = 0;
};

// 섹션에서 천 LOD 만들기 설정이다(UE FSkeletalMeshClothBuildParams의 LOD 칸).
struct ClothLodFromSectionSettings {
    // 대상 천 번호다.
    uint32 dataIndex = 0;
    // 천 LOD 번호다. 천 LOD 수면 끝에 더하고, 작으면 그 LOD를 바꾼다.
    uint32 clothLod = 0;
    // 마스크를 옮겨 온다(UE bRemapParameters). 원본은 clothLod가 0보다 크면 바로 앞 LOD, 0이면
    // 바꾸기 전 LOD 0이다. 거짓이면 MaxDistance 0 마스크 하나로 시작한다.
    bool remapMasks = false;
    // 섹션을 그리지 않게 한다.
    bool removeFromMesh = false;
    // 시뮬레이션 정점 예산이다(0 이하 = 끔).
    int32 vertexBudget = 0;
};

// lod번 원본 LOD의 section번 섹션에서 새 천을 만들어 clothing 끝에 더한다(UE
// UClothingAssetFactory::CreateFromSkeletalMesh). 빌드는 쿠킹과 같은 입력 고르기에 고정밀 영향을
// 쓴다. 새 천: 이름(이름 규칙), 공유 설정은 천이 있으면 0번 천 값, LOD 0 하나(칠한 map
// {None, MaxDistance, 켬, 0}), lodMap은 원본 LOD 수만큼 ClothNoLod, 쓰는 본·기준 본 0이다.
// 섹션은 묶지 않는다(BindCloth).
//
// 사용 예:
//   ClothFromSectionSettings settings;
//   settings.name = "Skirt";
//   auto index = CreateClothFromSection(mesh, context, 0, 2, settings, &failure);
//
// 반환: 새 천 번호다.
// 오류: LOD·섹션 번호 밖·지을 원본이 없는 LOD·빈 섹션·섹션이 이미 묶임(UE HasClothingData)
// ClothEditSection, 굽는 pose가 없음 ClothEditBakePose(index = 원본 LOD), 추출
// 오류(ExtractClothSection), 이름 ClothEditName, 원본 로드·빌드 오류는 그 진단, 할당 실패, Registry
// 오류.
ROCKS_MESHTOOLS_API Result<uint32>
CreateClothFromSection(SkeletalMesh& mesh, const ClothEditContext& context, uint32 lod,
                       uint32 section, const ClothFromSectionSettings& settings,
                       MeshDiagnostic* failure = nullptr) noexcept;

// settings.dataIndex번 천의 clothLod번 LOD를 섹션에서 만든다(UE CreateLodFromSkeletalMesh).
// 바꾸기는 그 LOD의 시뮬레이션 메시와 마스크만 새로 한다(LOD 설정은 그대로). 쓰는 본 이름은 이어
// 붙인다. 바인딩·lodMap은 바꾸지 않고, 그 천 모든 LOD의 전환 자료를 비운다.
//
// 사용 예(앞 LOD의 마스크를 옮겨 끝에 더하기):
//   ClothLodFromSectionSettings settings;
//   settings.clothLod = static_cast<uint32>(mesh.clothing[0].lods.Size());
//   settings.remapMasks = true;
//   auto made = CreateClothLodFromSection(mesh, context, 1, 0, settings, &failure);
//
// 반환: 천 LOD 번호다.
// 오류: 천·천 LOD 번호 밖 ClothEditTarget, 섹션이 이미 묶임과 CreateClothFromSection의 섹션 오류
// ClothEditSection·ClothEditBakePose, 추출 오류, 마스크를 옮길 수 없음(원본 LOD에 삼각형이 없거나
// 옮긴 값이 유한하지 않음) ClothEditRemap(index = 원본 천 LOD), 할당 실패.
ROCKS_MESHTOOLS_API Result<uint32>
CreateClothLodFromSection(SkeletalMesh& mesh, const ClothEditContext& context, uint32 lod,
                          uint32 section, const ClothLodFromSectionSettings& settings,
                          MeshDiagnostic* failure = nullptr) noexcept;

// source 메시의 천을 모두 차례로 mesh.clothing 끝에 더한다(UE CreateFromSourceAsset — Add
// Clothing). 값·마스크·정점 색·physics asset 참조를 옮긴다. 이름은 원본 이름이고 겹치면 번호를
// 붙인다. 쓰는 본은 이름으로 다시 찾는다. 없는 본은 루트로 두고 경고 ClothEditBone을 낸다. 공유
// 설정은 mesh에 천이 있으면 0번 천의 값이다. lodMap은 원본 LOD 수만큼 ClothNoLod이고 섹션은 묶지
// 않는다.
//
// 계약: source는 context.registry의 다른 메시 객체이고 호출자가 읽기 Borrow를 쥔다.
//
// 사용 예:
//   auto added = CopyClothFrom(mesh, context, other, &failure);
//   if (added && added.Value() == 0) { ... } // 원본에 천이 없다
//
// 반환: 더한 천 수다(원본에 천이 없으면 0 — 실패가 아니다).
// 오류: source가 mesh 자신 ClothEditTarget, mesh에 본이 없음 InvalidBoneHierarchy, 이름
// ClothEditName, 할당 실패, Registry·Name pool 오류.
ROCKS_MESHTOOLS_API Result<uint32> CopyClothFrom(SkeletalMesh& mesh,
                                                 const ClothEditContext& context,
                                                 const SkeletalMesh& source,
                                                 MeshDiagnostic* failure = nullptr) noexcept;

// lod번 원본 LOD의 section번 섹션을 dataIndex번 천의 clothLod번 LOD에 묶는다(UE
// UClothingAssetCommon::BindToSkeletalMesh). lodMap[lod] = clothLod, 바인딩을 섹션 순서 자리에 넣고
// 기준 본을 다시 계산한다.
//
// 오류: LOD·섹션 번호 밖·원본 없는 LOD·섹션이 이미 묶임 ClothEditSection, 천 번호 밖
// ClothEditTarget, 천 LOD 번호 밖(UE Error_NoClothingLod)·천 LOD가 이미 매핑됨·lodMap[lod]가 다른
// 천 LOD ClothEditBind(index = lod), 메시 본 계층이 ValidateBoneHierarchy를 통과하지 못함
// InvalidBoneHierarchy(index = 본 — 기준 본 계산 전, 쿠킹과 같음), 할당 실패.
ROCKS_MESHTOOLS_API Result<void> BindCloth(SkeletalMesh& mesh, const ClothEditContext& context,
                                           uint32 lod, uint32 section, uint32 dataIndex,
                                           uint32 clothLod,
                                           MeshDiagnostic* failure = nullptr) noexcept;

// lod번 원본 LOD의 section번 섹션 바인딩을 지우고 그 천의 lodMap[lod]를 ClothNoLod로 둔다(UE
// UnbindFromSkeletalMesh).
//
// 반환: 바인딩이 있었는지다(없으면 거짓 — 실패 아님).
// 오류: LOD 번호 밖 ClothEditSection.
ROCKS_MESHTOOLS_API Result<bool> UnbindCloth(SkeletalMesh& mesh, const ClothEditContext& context,
                                             uint32 lod, uint32 section,
                                             MeshDiagnostic* failure = nullptr) noexcept;

// dataIndex번 천을 지운다: 모든 LOD에서 그 천 바인딩을 지우고 뒤 천을 가리키는 바인딩 번호를 1
// 줄인다.
//
// 오류: 천 번호 밖 ClothEditTarget, Registry 오류.
ROCKS_MESHTOOLS_API Result<void> DeleteCloth(SkeletalMesh& mesh, const ClothEditContext& context,
                                             uint32 dataIndex,
                                             MeshDiagnostic* failure = nullptr) noexcept;

// dataIndex번 천 이름을 바꾼다(앞뒤 공백 자름 — UE SClothAssetSelector, 이름 규칙, 자기 자신은
// 겹침에서 뺀다).
//
// 반환: 실제 이름이다.
// 오류: 천 번호 밖 ClothEditTarget, 정리 뒤 빈 이름·None ClothEditName, Name pool 오류.
ROCKS_MESHTOOLS_API Result<Name> RenameCloth(SkeletalMesh& mesh, const ClothEditContext& context,
                                             uint32 dataIndex, StringView name,
                                             MeshDiagnostic* failure = nullptr) noexcept;

// dataIndex번 천의 마지막 LOD를 지운다. 그 LOD를 가리키는 lodMap 칸은 ClothNoLod, 그 (천, LOD)
// 바인딩은 지우고, 그 천 모든 LOD의 전환 자료를 비운다.
//
// 오류: 천 번호 밖·LOD가 하나뿐 ClothEditTarget(index = dataIndex).
ROCKS_MESHTOOLS_API Result<void> DeleteLastClothLod(SkeletalMesh& mesh,
                                                    const ClothEditContext& context,
                                                    uint32 dataIndex,
                                                    MeshDiagnostic* failure = nullptr) noexcept;

// dataIndex번 천의 LOD 0 마스크를 아래 LOD에 차례로 옮긴다(UE Rebuild Asset Parameter Masks).
// LOD마다 마스크를 모두 바꾼다: 앞 LOD의 이름·대상·켬과 옮긴 값이다. 앞에서 옮긴 결과가 그다음
// LOD의 원본이다. 시뮬레이션 map과 고정 정점 수도 다시 구한다.
//
// 오류: 천 번호 밖·LOD가 하나뿐 ClothEditTarget(index = dataIndex), 옮길 수 없음
// ClothEditRemap(index = 원본 천 LOD), 할당 실패.
ROCKS_MESHTOOLS_API Result<void> RebuildClothMasks(SkeletalMesh& mesh,
                                                   const ClothEditContext& context,
                                                   uint32 dataIndex,
                                                   MeshDiagnostic* failure = nullptr) noexcept;

// 칠한 마스크를 끝에 더한다({"New Mask", 대상 None, 끔, 정점 수 × 0} — UE AddNewMask).
//
// 반환: 마스크 번호다.
// 오류: 천·천 LOD 번호 밖 ClothEditTarget, Name pool 오류, 할당 실패.
ROCKS_MESHTOOLS_API Result<uint32> AddClothMask(SkeletalMesh& mesh, const ClothEditContext& context,
                                                uint32 dataIndex, uint32 clothLod,
                                                MeshDiagnostic* failure = nullptr) noexcept;

// 마스크를 지운다.
// 오류: 천·천 LOD·마스크 번호 밖 ClothEditTarget, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> DeleteClothMask(SkeletalMesh& mesh,
                                                 const ClothEditContext& context, uint32 dataIndex,
                                                 uint32 clothLod, uint32 mask,
                                                 MeshDiagnostic* failure = nullptr) noexcept;

// 마스크 이름을 바꾼다(자르지 않음, 빈 이름과 "None" 거부 — MeshEditor 3.2절 10).
// 오류: 번호 밖 ClothEditTarget, 빈 이름과 "None" ClothEditName, Name pool 오류.
ROCKS_MESHTOOLS_API Result<void> RenameClothMask(SkeletalMesh& mesh,
                                                 const ClothEditContext& context, uint32 dataIndex,
                                                 uint32 clothLod, uint32 mask, StringView name,
                                                 MeshDiagnostic* failure = nullptr) noexcept;

// 마스크 대상을 바꾼다. None이면 마스크를 끈다.
// 오류: 번호 밖 ClothEditTarget, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> SetClothMaskTarget(SkeletalMesh& mesh,
                                                    const ClothEditContext& context,
                                                    uint32 dataIndex, uint32 clothLod, uint32 mask,
                                                    ClothWeightTarget target,
                                                    MeshDiagnostic* failure = nullptr) noexcept;

// 마스크를 켜거나 끈다. 켜면 같은 LOD·같은 대상의 다른 마스크를 끈다(UE ToggleEnabled).
// 오류: 번호 밖·대상 None 마스크 켜기 ClothEditTarget, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> SetClothMaskEnabled(SkeletalMesh& mesh,
                                                     const ClothEditContext& context,
                                                     uint32 dataIndex, uint32 clothLod, uint32 mask,
                                                     bool enabled,
                                                     MeshDiagnostic* failure = nullptr) noexcept;

// 같은 천 LOD의 from 마스크 값을 to 마스크에 복사한다(UE Copy Mask).
// 오류: 번호 밖 ClothEditTarget, 할당 실패.
ROCKS_MESHTOOLS_API Result<void> CopyClothMask(SkeletalMesh& mesh, const ClothEditContext& context,
                                               uint32 dataIndex, uint32 clothLod, uint32 from,
                                               uint32 to,
                                               MeshDiagnostic* failure = nullptr) noexcept;

// 같은 천 LOD의 시뮬레이션 정점 색을 마스크 값으로 옮긴다(UE Copy From Vertex Color). 값 = 채널 /
// 255 × scale이다. 마스크가 이미 그 값이면 메시를 건드리지 않는다.
//
// 사용 예:
//   auto copied = CopyClothMaskFromVertexColor(mesh, context, cloth, clothLod, mask,
//                                              ClothColorChannel::Red, 100.0f, &failure);
//
// 오류: 번호 밖 ClothEditTarget, 천 LOD에 색이 없음 ClothEditVertexCount(index = 색 수), 유한하지
// 않은 값은 ClothNonFinite(index = 정점 번호), 할당 실패.
ROCKS_MESHTOOLS_API Result<void>
CopyClothMaskFromVertexColor(SkeletalMesh& mesh, const ClothEditContext& context, uint32 dataIndex,
                             uint32 clothLod, uint32 mask, ClothColorChannel channel, float scale,
                             MeshDiagnostic* failure = nullptr) noexcept;

// 마스크 값을 통째로 바꾼다(칠하기 한 획의 결과 — MeshEditor 14.4절). values 길이는 그 천 LOD의
// 시뮬레이션 정점 수다.
//
// 사용 예:
//   SetClothMaskValues(mesh, context, cloth, clothLod, mask, painted.View(), &failure);
//
// 오류: 번호 밖 ClothEditTarget, 길이가 다르면 ClothEditVertexCount(index = 값 수), 유한하지 않은
// 값은 ClothNonFinite(index = 정점 번호), 할당 실패.
ROCKS_MESHTOOLS_API Result<void> SetClothMaskValues(SkeletalMesh& mesh,
                                                    const ClothEditContext& context,
                                                    uint32 dataIndex, uint32 clothLod, uint32 mask,
                                                    Span<const float> values,
                                                    MeshDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
