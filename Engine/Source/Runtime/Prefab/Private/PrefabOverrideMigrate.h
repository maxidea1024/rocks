#pragma once

#include "PrefabOverrideApply.h"

// override 집합 마이그레이션이다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.2절
// PF7g1). spawn·펼치기·공개 MigratePrefabOverrideSet가 계획(BuildOverridePlan) 뒤에 부른다. 올린
// 것이 있으면 호출자가 올린 집합으로 계획을 다시 만든다(M1).
namespace rocks::prefab_override_apply {

// plan(layers로 plan.set에서 만든 계획)이 가리키는 원형에 맞춰 plan.set을 올린다(M2–M7).
//
// - 값·key 항목: 대상 노드 타입의 typeVersions 행이 지금 버전보다 낮고 타입 migrate가 있으면
//   주소마다 부분 Record로 묶어 올린다. 타입 단위로 전부 아니면 무다(M5). 노드 없는 주소는 후보
//   규칙(M2a)으로 타입을 정한다. cooked면 EditorOnly 경로 항목은 빼고 그대로 둔다(M2b).
// - 추가 노드 Record: 버전이 낮고 migrate가 있으면 노드마다 올린다(M6).
//
// - 사라진 root의 자리: 원형의 ReplacedRoots()에 있는 옛 root 주소의 배치 항목을 새 root 주소로
//   옮긴다(MoveReplacedRootOverrides).
//
// 올린 것이 있으면 out(빈 집합 — 그 allocator로 채운다)에 올린 집합을 쓰고 true다. 없으면 out을
// 건드리지 않고 false다. 한 타입·노드를 올리지 못하면 로그를 남기고 그 항목을 그대로 둔다(적용이
// 지금처럼 검토한다). 올린 집합이 형식 검증을 통과하지 못하면 Error 로그를 남기고 out을 비운 뒤
// false다. allocator는 임시 메모리다. registry 소유 스레드 전용은 아니다(types 조회만 한다).
//
// 오류: 타입 조회의 NotFound 밖 오류, 할당 실패.
Result<bool> MigrateOverrideSet(Allocator& allocator, TypeRegistry& types,
                                Span<const OverridePlanLayer> layers, const OverridePlan& plan,
                                bool cooked, PrefabOverrideSet& out) noexcept;

// set의 값 항목을 집합 규칙의 순서(주소, 경로 사전 순)로 놓는다.
void SortOverrideValues(PrefabOverrideSet& set) noexcept;

// 값 항목의 경로 path가 root의 배치 필드(relativeTransform·attachParent·attachSocket·절대 플래그)나
// 그 멤버를 고친 것인지다.
bool IsRootPlacementPath(Span<const Guid> path) noexcept;

// set에서 사라진 root의 배치(relativeTransform·attachParent·attachSocket·절대 플래그)를 고친 값
// 항목을 그 자리를 이어받은 root의 주소로 옮긴다(Docs/Design/Prefab/39-VanishedSubobjects.ko.md
// 16.46.6절). 새 root에 같은 자리를 고친 항목이 이미 있으면 그것이 이기고 옛 항목은 버린다. 옛
// root의 다른 항목은 옛 주소에 남는다(고아로 보관된다). layers는 BuildOverridePlan에 준 것과 같다.
//
// 옮긴 것이 있으면 out(빈 집합 — 그 allocator로 채운다)에 옮긴 집합을 쓰고 true다. 없으면 out을
// 건드리지 않고 false다. 새 root의 주소를 집합에 끼워야 하는데 스키마로 풀 수 없는 값이 있어 번호를
// 다시 매길 수 없으면 Warning을 남기고 그 root는 그대로 둔다. 오류: 타입 조회의 NotFound 밖 오류,
// 할당 실패.
Result<bool> MoveReplacedRootOverrides(Allocator& allocator, TypeRegistry& types,
                                       Span<const OverridePlanLayer> layers,
                                       const PrefabOverrideSet& set,
                                       PrefabOverrideSet& out) noexcept;

} // namespace rocks::prefab_override_apply
