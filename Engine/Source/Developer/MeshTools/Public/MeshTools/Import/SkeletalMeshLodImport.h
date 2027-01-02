#pragma once

#include <AnimationTools/SkeletonImport.h>
#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <MeshTools/Clothing/ClothingEditing.h>
#include <MeshTools/Import/MeshLodImport.h>

// 스킨 메시 LOD 하나를 파일에서 읽은 원본으로 만들거나 바꾸는 함수들이다(Docs/Design/MeshEditor
// 10.14절 3 — UE FLODUtilities::SetCustomLOD). 차례는 PrepareSkeletalLodSource(본 검사와 본 번호
// 바꾸기 — 메시를 바꾸지 않음) → StageMeshSource → 편집 안에서 ImportSkeletalMeshLod다.
namespace rocks {

class SkeletalMesh;

// 파일의 본이 메시와 맞지 않는 까닭이다.
enum class SkeletalLodIssue : uint8 {
    None,
    // 파일에 본이 없다.
    NoBones,
    // 뿌리 본의 이름이 다르다(bone = 파일, expected = 메시).
    RootBone,
    // 파일의 본이 메시에 없다(bone).
    MissingBone,
    // 본의 부모가 다르다(bone, found = 파일의 부모, expected = 메시의 부모).
    BoneParent,
    // 메시 소켓(found)이 쓰는 본(bone)이 파일에 없다.
    SocketBone,
};

struct SkeletalLodDiagnostic {
    SkeletalLodIssue issue = SkeletalLodIssue::None;
    Name bone{};
    Name found{};
    Name expected{};
};

// source(파일에서 읽은 원본 — 본 번호는 bones의 번호)를 mesh에 넣을 수 있게 고친다.
// - 파일의 본을 검사하고(SkeletalLodIssue 차례) 영향의 본 번호를 이름으로 메시 번호로 바꾼다.
//   파일의 기준 자세는 쓰지 않는다.
// - previous(그 LOD의 옛 원본, 없으면 null)의 가중치 프로필 가운데 메시가 아는 것을 옮긴다. 정점
//   수가 같으면 파일에 같은 이름이 있어도 옛 것이 남는다(UE). 다르면 옮기지 않고, 파일에도 없는
//   이름을 dropped에 더한다.
//
// 사용 예:
//   SkeletalLodDiagnostic problem;
//   auto ready = PrepareSkeletalLodSource(mesh, read.bones.View(), previous, names, read.source,
//                                         dropped, &problem);
//
// 오류: 본이 맞지 않음 InvalidArgument(problem에 까닭 — source는 그대로), 이름 intern 오류, 할당
// 실패(source는 일부를 고친 뒤일 수 있어 버린다).
ROCKS_MESHTOOLS_API Result<void>
PrepareSkeletalLodSource(const SkeletalMesh& mesh, Span<const SkeletonImportBone> bones,
                         const MeshSource* previous, NamePool& names, MeshSource& source,
                         Array<Name>& dropped, SkeletalLodDiagnostic* problem = nullptr) noexcept;

// 원본 LOD lod를 input으로 만들거나(lod == LOD 수) 바꾼다. ImportStaticMeshLod의 규칙에 더해:
// - 새 LOD의 화면 크기는 앞 LOD의 절반이다. 모든 천의 lodMap을 한 칸 늘린다(쓰지 않음).
// - 축소 설정은 늘 "줄이지 않음"이고 기준은 자기 번호다(UE — 정적 메시와 다르다).
// - 있는 LOD의 화면 크기·hysteresis·뺄 본 목록·굽는 pose는 그대로다. lodMaterialMap과 우선 섹션은
//   섹션과 같은 규칙으로 옮긴다.
// - 천 바인딩은 떼었다가 이름이 같은 묶음에 다시 붙인다. 붙이지 못한 천은 lost에 더한다
//   (이 LOD를 줄여 만드는 LOD의 천도 그렇다).
//
// 오류: ImportStaticMeshLod와 같다.
ROCKS_MESHTOOLS_API Result<void> ImportSkeletalMeshLod(SkeletalMesh& mesh,
                                                       const MeshLodImportContext& context,
                                                       uint32 lod, MeshLodImportInput&& input,
                                                       Array<LostClothBinding>& lost) noexcept;

// 원본이 있는 LOD lod의 원본을, 편집기에서 고친 input으로 바꾼다(UE USkeletalMesh::
// CommitMeshDescription — Docs/Design/MeshModeling 3.3절). 섹션 정보, 머티리얼 맵, 우선 섹션, 천
// 바인딩은 ImportSkeletalMeshLod와 같은 규칙으로 새 묶음을 따라간다. 파일에서 온 것이 아니므로
// LOD의 나머지는 그대로다: 빌드와 축소 설정, 파일 기록, 기본 메시와 함께 임포트했는지. baked
// 원본은 옛 원본을 줄인 것이라 지운다. input.file과 recompute 값은 쓰지 않는다. LOD 0도 된다.
//
// 사용 예(편집 명령 안):
//   auto edited = EditSkeletalMeshLodSource(mesh, context, lod, Move(input), lost);
//
// 오류: 없는 LOD이거나 원본이 없으면 InvalidArgument(아무것도 쓰지 않는다), 나머지는
// ImportStaticMeshLod와 같다.
ROCKS_MESHTOOLS_API Result<void> EditSkeletalMeshLodSource(SkeletalMesh& mesh,
                                                           const MeshLodImportContext& context,
                                                           uint32 lod, MeshLodImportInput&& input,
                                                           Array<LostClothBinding>& lost) noexcept;

} // namespace rocks
