#pragma once

#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Mesh/Common/MeshReductionSettings.h>
#include <TargetProfiles/MeshLodGroup.h>

// 정적 메시와 LOD 그룹을 잇는 함수다(Docs/Design/MeshAnimationAssets 5.8.2절, UE
// FStaticMeshLODGroup::GetSettings와 UStaticMesh::SetLODGroup). 그룹의 값은 대상 프로파일의
// meshLodGroups에 있다.
namespace rocks {

class NamePool;
class StaticMesh;

// 이름이 name인 그룹을 profile에서 찾는다. None이거나 테이블에 없으면 null이고 오류가 아니다.
// names는 name을 만든 pool이다. 돌려준 포인터는 profile을 고치거나 없앨 때까지 쓸 수 있다. 오류:
// 이름을 읽지 못함.
//
// 사용 예:
//   auto group = FindStaticMeshLodGroup(profile, *registry.Names(), mesh.lodGroup);
//   if (!group) { return Result<void>::Failure(group.Error()); }
ROCKS_MESHTOOLS_API Result<const MeshLodGroup*>
FindStaticMeshLodGroup(const TargetProfile& profile, NamePool& names, Name name) noexcept;

// 그룹이 LOD lod에 주는 축소 설정의 기본값이다. 비율은 basePercent × lodPercent^lod이고, 최대 수는
// 앞 LOD의 것을 넘지 않는다. 기준 LOD는 0이다.
ROCKS_MESHTOOLS_API MeshReductionSettings MeshLodGroupReduction(const MeshLodGroup& group,
                                                                uint32 lod) noexcept;

// 메시의 LOD lod 축소 설정에 그룹의 보정을 적용한 값이다. 쿠킹이 쓰는 값이고 메시에는 쓰지 않는다.
// 비율은 배수를 곱하고, 나머지는 더한 뒤 쓸 수 있는 범위로 자른다. 최대 수와 기준 LOD는 그대로다.
//
// 사용 예:
//   const MeshReductionSettings used =
//       group != nullptr ? AdjustMeshReduction(*group, lod.reduction, index) : lod.reduction;
ROCKS_MESHTOOLS_API MeshReductionSettings AdjustMeshReduction(const MeshLodGroup& group,
                                                              const MeshReductionSettings& settings,
                                                              uint32 lod) noexcept;

// 메시의 스트리밍 LOD 수 설정 value(StaticMesh::numStreamedLods를 플랫폼으로 푼 값)를 쿠킹한 메시의
// 수로 바꾼다. 음수(StaticMeshGroupStreamedLods)면 그룹의 값이고, 그룹이 없거나 스트리밍을 지원하지
// 않으면 0이다. 결과는 0 이상 cookedLods − 1 이하다.
ROCKS_MESHTOOLS_API int32 StaticMeshStreamedLodCount(int32 value, const MeshLodGroup* group,
                                                     uint32 cookedLods) noexcept;

// 메시의 LOD 그룹을 name으로 바꾸고 group의 기본값을 쓴다. group이 null이면(None이거나 테이블에
// 없는 이름) 이름만 쓴다. 아니면 다음을 차례로 한다.
// - LOD 수를 lodCount로 맞춘다. 많으면 뒤 LOD를 지운다. LOD가 하나도 없는 메시는 줄일 원본이
// 없으므로
//   수를 바꾸지 않는다.
// - 모든 LOD의 축소 설정을 기본값으로 바꾸고, 가져온 축소 결과(baked 원본)를 지운다.
// - 새 설정이 줄이는 뒤 LOD는 자기 원본과 원본 파일 기록을 지운다. LOD 0에서 만들게 된다. 그룹
// 이름이
//   달라졌으면 그 LOD의 섹션 정보도 지운다.
// - 라이트맵 해상도를 쓰고 화면 크기를 자동으로 정하게 한다.
//
// 오류(아무것도 쓰지 않는다): 할당 실패.
//
// 사용 예:
//   auto group = FindStaticMeshLodGroup(profile, names, name);
//   if (auto set = SetStaticMeshLodGroup(mesh, name, group.Value()); !set) { return set; }
ROCKS_MESHTOOLS_API Result<void> SetStaticMeshLodGroup(StaticMesh& mesh, Name name,
                                                       const MeshLodGroup* group) noexcept;

} // namespace rocks
