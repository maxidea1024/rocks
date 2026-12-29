#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Mesh/SkeletalMesh/SkeletalMeshReductionSettings.h>
#include <MeshTools/Clothing/ClothingEditing.h>

// 스킨 메시의 LOD 수·축소 설정 쓰기와 LOD 지우기다(Docs/Design/MeshEditor 19장). 메시 편집기
// Details가 쓴다.
//
// 세 함수는 LOD가 쓰는 원본이 달라지면 섹션 번호로 적은 값(섹션 정보, lodMaterialMap, 우선 섹션, 천
// 바인딩)을 묶음 이름으로 짝지어 옮긴다. 이름은 부르는 쪽이 준다. 원본은 메시를 빌린 동안 열 수
// 없기 때문이다. 이름의 글은 함수가 돌아올 때까지만 살면 된다.
//
// 할당에 실패하면 메시와 lost의 일부를 고친 뒤일 수 있다. 부르는 쪽이 편집을 취소해 되돌린다
// (EditFields는 실패한 편집을 스스로 취소한다. 바깥 Transaction 안이면 그것을 취소한다).
namespace rocks {

class SkeletalMesh;

// 원본 LOD 하나에 든 두 원본의 묶음 이름이다(ReadGroupSlotNames). 읽지 못했거나 없는 원본은 비워
// 둔다. 그러면 섹션을 같은 번호끼리 짝짓는다.
struct SkeletalLodGroupNames {
    Span<const StringView> source;
    Span<const StringView> bakedSource;
};

// 원본 LOD 하나에 쓸 축소 설정이다.
struct SkeletalMeshLodChange {
    uint32 lod = 0;
    SkeletalMeshReductionSettings reduction;
};

// 한 번에 적용할 LOD 설정이다.
struct SkeletalMeshLodSettingsEdit {
    // 새 LOD 수(1–SkeletalMeshMaxLods)다. 비우면 그대로다.
    Optional<uint32> lodCount;
    // LOD마다의 변경이다. 같은 LOD가 여러 번이면 마지막 것이 남는다.
    Span<const SkeletalMeshLodChange> changes;
    // LOD 차례의 묶음 이름이다. LOD 수보다 짧으면 나머지는 이름이 없는 것으로 본다.
    Span<const SkeletalLodGroupNames> groups;
};

// edit를 메시에 쓴다(UE FPersonaMeshDetails::OnApplyChanges). 바꾼 것이 있으면 참이다(같은 값만이면
// 거짓 — EditFields 쓰기 함수 계약).
// - 축소 설정이 바뀐 LOD의 baked 원본(교환 경로가 가져온 축소 결과)은 지운다. 결과에 효과가 없어
//   편집기가 보이지 않는 필드만 다르면 지우지 않는다.
// - LOD를 줄이면 뒤 LOD와 그 섹션 정보, 천마다의 lodMap 칸을 지운다.
// - LOD를 늘리면 원본 없는 LOD를 더한다. 앞 LOD가 다른 LOD를 줄인 것이면 그 축소 설정에서 비율만
//   절반이고, 아니면 앞 LOD를 1/4로 줄인다. 화면 크기는 앞 LOD의 절반이고, hysteresis·뺄 본·우선
//   본·머티리얼 맵은 앞 LOD의 값이다. 맵은 두 LOD가 쓰는 원본이 다르면 묶음 이름을 따라간다.
// - 기준 LOD의 섹션 값을 이어받던 LOD는 계속 이어받고, 자기 값을 쓰던 LOD는 그 값을 지킨다. 제
//   원본으로 돌아온 LOD는 이어받던 값을 자기 값으로 적는다.
// - 묶음이 없어져 떨어진 천은 lost에 더한다.
//
// 사용 예:
//   const SkeletalMeshLodChange change{.lod = 1, .reduction = edited};
//   auto changed = ApplySkeletalMeshLodSettings(
//       mesh,
//       {.lodCount = 3, .changes = Span<const SkeletalMeshLodChange>(&change, 1), .groups = names},
//       lost);
//
// 오류: 없는 LOD 번호, 범위 밖 LOD 수, 새로 고른 기준 LOD를 쓸 수 없음(뒤 LOD이거나 원본 없는 자기
// 번호)이면 InvalidArgument(아무것도 쓰지 않는다), 할당 실패 OutOfMemory.
ROCKS_MESHTOOLS_API Result<bool>
ApplySkeletalMeshLodSettings(SkeletalMesh& mesh, const SkeletalMeshLodSettingsEdit& edit,
                             Array<LostClothBinding>& lost) noexcept;

// 원본 LOD lod를 지운다(UE FLODUtilities::RemoveLOD). 뒤 LOD는 번호가 하나씩 당겨지고, 섹션
// 정보·lodMap·축소 기준의 번호도 따라간다. 뒤 LOD의 모양은 남는다:
// - 제 원본을 쓰던 LOD를 지우면, 그것을 줄이던 원본 없는 첫 LOD가 원본·빌드 설정·파일 기록·morph
//   기록을 물려받아 스스로 줄인다. 지운 LOD를 줄이던 다른 LOD는 물려받은 LOD를 줄인다.
// - 물려받을 LOD가 없으면 지운 LOD의 기준을, 그것도 없으면 앞의 직접 만든 LOD를 줄인다.
// - 지운 LOD를 줄이던 LOD의 비율과 절대 수는 결과의 크기가 남게 고친다(수는 어림한 값이다).
// - 화면 크기는 자리를 따른다: 뒤 LOD는 앞 LOD가 쓰던 값을 받는다.
// - 지운 LOD에서 이어받던 섹션 값은 그 LOD에 적고, 지운 LOD에서 빠졌던 섹션은 disabled가 된다.
// minLod·generateUpToLodIndex와 가중치 프로필의 시작 LOD는 고치지 않는다(UE와 같다).
//
// 사용 예:
//   if (auto removed = RemoveSkeletalMeshLod(mesh, 2, names, lost); !removed) { return removed; }
//
// 오류: LOD 0이거나 없는 번호면 InvalidArgument(아무것도 쓰지 않는다), 할당 실패.
ROCKS_MESHTOOLS_API Result<void> RemoveSkeletalMeshLod(SkeletalMesh& mesh, uint32 lod,
                                                       Span<const SkeletalLodGroupNames> groups,
                                                       Array<LostClothBinding>& lost) noexcept;

// 원본 LOD lod가 가진 원본·baked 원본과 그 파일·morph 기록을 지운다(UE Remove Geometry). 그 뒤 이
// LOD는 다른 LOD를 줄여 만든다. 기준이 자기 번호였으면 바로 앞 LOD로 바꾼다. 줄이지 않던 설정이면
// 전의 크기가 남게 목표를 고친다.
//
// 사용 예:
//   auto removed = RemoveSkeletalMeshLodGeometry(mesh, 1, names, lost);
//
// 오류: LOD 0이거나 없는 번호이거나 지울 원본이 없으면 InvalidArgument(아무것도 쓰지 않는다), 할당
// 실패.
ROCKS_MESHTOOLS_API Result<void>
RemoveSkeletalMeshLodGeometry(SkeletalMesh& mesh, uint32 lod,
                              Span<const SkeletalLodGroupNames> groups,
                              Array<LostClothBinding>& lost) noexcept;

} // namespace rocks
