#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <World/EntityRemap.h>

// 배치 구성 걷기 공용 부품이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절 레벨 복제 배치
// hook, 26-Pf7fDuplicate.ko.md 16.34.2절 D3 prefab 복제 — 둘이 같이 쓴다).
namespace rocks {

struct PrefabPlacement;

namespace prefab_editor_detail {

// placement prefab의 구성을 걸어 펼친 노드 지역 Entity 상위 집합을 out 끝에 더한다(15.27절 — 원형을
// 해석하지 않고 assets의 열린 패키지 찾기만 쓴다). 배치 자기 overrides 주소·추가 노드·추가 중첩도
// 더한다. 값은 틀 밖 지역 값 e다 — 배치 안 Entity는 PrefabInstanceEntity(instanceGuid, 틀, e)다.
// 같은 값이 여러 번 들어갈 수 있다(호출자가 정렬·중복 제거한다). 레벨 복제 hook과 달리 엄격하다: 못
// 읽은 prefab·한도를 넘는 가지는 Error 로그와 실패다(prefab 복제의 구성 대상은 모두 열린 Hard
// 의존이다 — 26-Pf7fDuplicate.ko.md 16.34.2절 D3).
//
// 사용 예:
//   Array<Guid> nodes(allocator);
//   if (auto added = AddPrefabPlacementEntities(&assets, placement, nodes); !added) {
//       return added;
//   }
//
// 오류: 찾을 수 없는 prefab(찾기 없음·열리지 않음) NotFound, 찾기 오류·대표가 PrefabAsset 아님
// TypeMismatch·찾기가 null handle InvalidArgument, 중첩 깊이·기준 사슬·걷기 한도 초과(순환 포함)
// CapacityExceeded, 할당 실패.
Result<void> AddPrefabPlacementEntities(const EntityRemapAssets* assets,
                                        const PrefabPlacement& placement,
                                        Array<Guid>& out) noexcept;

} // namespace prefab_editor_detail

} // namespace rocks
