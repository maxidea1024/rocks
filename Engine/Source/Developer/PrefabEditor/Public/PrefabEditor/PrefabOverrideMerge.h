#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabOverrideIssue.h>

// 프리팹 Apply의 층 집합 병합이다(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.28.5·16.29.7·16.29.9절
// — UE에는 없는 자리: UE는 인스턴스 변경을 원형에 직접 쓴다). Apply가 고른 인스턴스 변경을 층마다
// 그 층 주소로 옮긴 집합(S_L)을 그 층이 이미 가진 집합(O — variant overrides 또는
// nested[i].overrides) 에 합쳐 새 층 집합 R을 만든다. spawn(층 원형, R)의 상태는 spawn(층 원형, O)
// 위에 S_L을 적용한 상태와 같다.
//
// 스레드: 데이터만 본다(World 없음). types를 쓰는 스레드라면 어디서나 부른다.
namespace rocks {

// base(O)와 apply(S_L)를 합친 집합을 out에 쓴다. out은 들어올 때 비우고 out의 allocator로 채운다.
//
// 인자:
// - allocator: 작업 메모리다(호출 안에서만 쓴다).
// - types: 노드 타입 조회(참조 번호 다시 쓰기)에 쓴다.
// - layer: O가 얹히는 층 원형이다 — variant면 기준 원형, 중첩 i면 N_i 원형. O에 추가 중첩이
//   있으면 그 층을 붙인 층 원형(MakePlacementLayeredArchetype)이다. 호출 동안 살아 있어야 한다.
// - base: 층이 가진 집합 O다. apply: 층으로 옮긴 인스턴스 변경 S_L이다. 둘은 layer에 O를 얹은
//   원형 A의 주소 체계가 아니라 각자의 주소 체계다 — S_L 원형 칸 주소는 O 원형 칸, O 추가 노드
//   (A에서는 원형 노드), layer 노드 가운데 하나여야 한다.
// - issues: 실패 진단을 하나 붙일 곳이다(null 가능 — kind·entry는 원인 항목, S_L 번호).
//
// 규칙: S_L 값은 같은 R 주소의 접두 겹침 O 값을, S_L key는 같은 (경로, keyKind, key) O key를,
// S_L 값은 그 진접두 아래 O key를 덮는다. S_L 삭제는 원형 노드면 R removed에 더하고 그 노드와 Outer
// 자손을 주소로 둔 O 항목·O 추가 노드를 버리며, O 추가 노드면 그 노드와 자손 추가 노드·그 항목을
// 버린다. S_L 추가 노드는 R 끝에 붙인다. payload·record의 참조 번호는 R 번호로 다시 쓴다.
//
// 사용 예:
//   PrefabOverrideSet merged(allocator);
//   Array<PrefabOverrideIssue> issues(allocator);
//   if (auto made = MergePrefabOverrideSets(allocator, types, *layer, variant.overrides, selected,
//                                           merged, &issues);
//       !made) {
//       return made;
//   }
//
// 오류: out이 base·apply와 같은 객체 InvalidArgument(out 그대로), base·apply·결과가
// ValidatePrefabOverrideSet(Caller)을 지나지 못함 그 오류(한도 CapacityExceeded, 그 밖
// InvalidArgument — 그 진단 코드), S_L 원형 칸 주소가 세 경우 어디에도 없음·지운 노드 아래 S_L
// 추가 노드 InvalidArgument와 PrefabOverridePathInvalid, S_L 추가 NodeGuid가 남은 O 추가 노드·O 빈
// 경로 원형 칸·layer 빈 경로 노드와 같음 InvalidArgument와 PrefabDuplicateNodeGuid, 같은 필드에서
// 통째 값과 key가 섞임·같은 타입의 버전이 다름·믿을 수 없는 참조 번호 다시 쓰기(모르는 멤버·옛
// 버전·타입 없는 고아 칸) InvalidArgument와 PrefabOverrideNeedsReview, 타입 등록 오류, 할당 실패
// OutOfMemory. 모든 실패는 Error 로그를 남긴다. 실패하면 out은 빈 집합이다.
ROCKS_PREFABEDITOR_API Result<void>
MergePrefabOverrideSets(Allocator& allocator, TypeRegistry& types, const PrefabArchetype& layer,
                        const PrefabOverrideSet& base, const PrefabOverrideSet& apply,
                        PrefabOverrideSet& out, Array<PrefabOverrideIssue>* issues) noexcept;

// 사이 층 빼기다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절 — Apply 안쪽 목표): 층이 가진
// 집합 O(base)에서 빼기 집합 D(erase)가 덮는 단위를 버린 집합을 out에 쓴다. 안쪽 목표가 올린 값을
// 바깥 층이 계속 덮지 않게 한다. out은 들어올 때 비우고 out의 allocator로 채운다.
//
// 인자:
// - layer·types: MergePrefabOverrideSets와 같다(O가 얹히는 저장 전 층 원형 — D 삭제의 Outer 자손
//   판정에 쓴다).
// - erase: D다. 원형 칸 주소(O 원형 칸·O 추가 노드·layer 노드 가운데 하나)와 값 경로·key·삭제만
//   본다. payload는 보지 않는다. 추가 칸이 없어야 한다.
// - issues: 실패 진단을 하나 붙일 곳이다(null 가능 — kind·entry는 D 항목).
//
// 규칙: D 값 경로와 같거나 그 아래인 O 값을 버리고, D 값 경로가 O key 경로의 접두(같음 포함)면 O
// key를 버린다. D key는 같은 (경로, keyKind, key)의 O key를 버린다. D 삭제는 병합 삭제 규칙대로 그
// 노드와 Outer 자손을 주소로 둔 O 항목·O 추가 노드와 그 자손을 버리고, R removed에는 더하지 않는다.
// 지운 노드·O에 없는 주소의 D 항목은 뺄 것이 없다.
//
// 사용 예(Apply 미리 빼기 — 첫 저장 전):
//   PrefabOverrideSet erased(allocator);
//   if (auto ok = SubtractPrefabOverrideSet(allocator, types, *oldLayer, nested.overrides, erase,
//                                           erased, &issues);
//       !ok) {
//       return ok;
//   }
//
// 오류: out이 base·erase와 같은 객체 InvalidArgument(out 그대로), O 검증 실패(그 진단), D 모양
// 위반 InvalidArgument와 PrefabOverridePathInvalid, D 원형 칸 주소가 세 경우 어디에도 없음
// InvalidArgument와 PrefabOverridePathInvalid, O 값이 D 값의 진조상·D key 필드에 O 통째 값
// InvalidArgument와 PrefabOverrideNeedsReview, O 참조 번호를 믿고 다시 쓸 수 없음 InvalidArgument와
// PrefabOverrideNeedsReview, 타입 등록 오류, 할당 실패. 모든 실패는 Error 로그를 남긴다. 실패하면
// out은 빈 집합이다.
ROCKS_PREFABEDITOR_API Result<void>
SubtractPrefabOverrideSet(Allocator& allocator, TypeRegistry& types, const PrefabArchetype& layer,
                          const PrefabOverrideSet& base, const PrefabOverrideSet& erase,
                          PrefabOverrideSet& out, Array<PrefabOverrideIssue>* issues) noexcept;

} // namespace rocks
