#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Result.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.h>
#include <Prefab/PrefabOverride.h>

// 프리팹 주소 별칭이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 U14). 중첩 인스턴스를 풀어
// 본문 노드가 된 노드의 옛 주소(풀린 중첩 NodeGuid로 시작하는 경로)를 새 본문 노드로 잇는다.
// 원형 FindNode가 별칭을 해석하고, 편집 파이프라인(병합·Apply plan·carry)은 입구에서
// CanonicalizePrefabOverrideSet로 옛 주소를 정규 주소로 바꾼 사본을 쓴다.
namespace rocks {

// left가 right보다 앞인지다(PrefabAsset::aliases 정렬 — from 경로 사전 순(GuidLess), 같으면 from
// 노드 GuidLess). to는 보지 않는다(같은 from은 하나다). 어느 스레드에서나 부른다.
//
// 사용 예:
//   algo::Sort(aliases.View(), &PrefabNodeAliasLess);
ROCKS_PREFAB_API bool PrefabNodeAliasLess(const PrefabNodeAlias& left,
                                          const PrefabNodeAlias& right) noexcept;

// left가 right보다 앞인지다(PrefabAsset::pathAliases 정렬 — from 경로 사전 순(GuidLess)). to는
// 보지 않는다(같은 from은 하나다). 어느 스레드에서나 부른다.
//
// 사용 예:
//   algo::Sort(pathAliases.View(), &PrefabPathAliasLess);
ROCKS_PREFAB_API bool PrefabPathAliasLess(const PrefabPathAlias& left,
                                          const PrefabPathAlias& right) noexcept;

// left가 right보다 앞인지다(PrefabAsset::cookedAliases 정렬 — Docs/Design/Prefab/29-Pf8Cook.ko.md
// 16.37.2절 C1: from 경로 사전 순(GuidLess), 같으면 from 노드 GuidLess). to는 보지 않는다(같은
// from은 하나다). 어느 스레드에서나 부른다.
//
// 사용 예(쿠커):
//   algo::Sort(aliases.View(), &PrefabCookedAliasLess);
ROCKS_PREFAB_API bool PrefabCookedAliasLess(const PrefabCookedAlias& left,
                                            const PrefabCookedAlias& right) noexcept;

// left가 right보다 앞인지다(PrefabAsset::cookedPathAliases 정렬 — from 경로 사전 순). 어느
// 스레드에서나 부른다.
//
// 사용 예(쿠커):
//   algo::Sort(pathAliases.View(), &PrefabCookedPathAliasLess);
ROCKS_PREFAB_API bool PrefabCookedPathAliasLess(const PrefabCookedPathAlias& left,
                                                const PrefabCookedPathAlias& right) noexcept;

// VisitPrefabAliasSources가 옛 경로마다 부르는 함수다(oldPath는 부르는 동안만 산다). 오류를
// 돌려주면 넓히기를 멈추고 그 오류를 돌려준다.
using PrefabAliasSourceVisitor = Result<void> (*)(Span<const Guid> oldPath, void* user) noexcept;

// archetype의 경로 path로 풀리는 옛 경로를 모두 visit에 넘긴다(path 자신은 빼고 — Docs/Design/
// Prefab/24-Pf7e3OneLevel.ko.md 16.33.12절 명시 표지): path 앞부분이 접두 별칭 대상 경로이면 그
// 부분을 from으로 바꾼 경로이고, 그 경로를 다시 넓힌다(바꿀 때마다 길어져 MaxPrefabNestingDepth를
// 넘는 경로는 만들지 않는다). 같은 옛 경로가 두 번 올 수 있다. 접두 별칭이 없으면 부르지 않는다.
// 앞부분 길이마다 대상 색인(PrefabArchetype::FirstPathAliasTo)으로 찾는다. 넓힌 옛 경로가 정방향
// 해석(FindNode)에서 같은 노드로 풀리는지는 보지 않는다(정상 노드가 가리거나 더 긴 별칭이 먼저 맞을
// 수 있다 — 쓰는 쪽이 FindNode로 확인한다).
// 어느 스레드에서나 부른다(archetype을 읽기만 한다).
//
// 사용 예(표지 옮기기 — 경로 행마다 옛 경로를 모은다):
//   auto visited = VisitPrefabAliasSources(archetype, row.path.View(), &CollectOldPath, &table);
//
// 오류: visit의 오류.
ROCKS_PREFAB_API Result<void> VisitPrefabAliasSources(const PrefabArchetype& archetype,
                                                      Span<const Guid> path,
                                                      PrefabAliasSourceVisitor visit,
                                                      void* user) noexcept;

// 두 인스턴스 경로(Guid 사슬)가 원소마다 같은지 본다(별칭 from 대조 — 원형 색인·펼치기 교차 행·
// 세션 풀기가 함께 쓴다). 어느 스레드에서나 부른다.
ROCKS_PREFAB_API bool SamePrefabInstancePath(Span<const Guid> left,
                                             Span<const Guid> right) noexcept;

// in의 원형 노드 주소를 archetype 정규 주소로 바꾼 사본을 out에 쓴다(16.32.6절 정규화): 원형 노드
// 주소(addresses 앞 archetypeNodes개)마다 archetype.FindNode(별칭 포함)로 찾아 그 노드의 정규
// 주소(경로 표 경로, NodeGuid)로 바꾼다. 찾지 못한 주소(고아)는 그대로 둔다. 추가 노드 주소와
// 값·key·추가·지우기·타입 버전 항목은 그대로다(항목은 주소 번호로 가리킨다). 원형에 별칭이 없으면
// 그대로 복사한다. out은 들어올 때 비우고 out의 allocator로 채운다. 어느 스레드에서나 부른다(둘 다
// 읽기만 한다).
//
// 사용 예(병합 입구):
//   PrefabOverrideSet canonical(allocator);
//   if (auto made = CanonicalizePrefabOverrideSet(archetype, set, canonical); !made) {
//       return made;
//   }
//
// collided를 주면 두 주소가 한 노드로 풀릴 때 거부하지 않는다: 뒤 주소(spawn이 겹침으로 진단하는
// 주소와 같다)를 바꾸지 않고 (*collided)[번호] = 1로 표시한다(Error 로그는 그대로). collided는
// 원형 노드 주소 수 길이로 0을 채워 돌려준다(원형에 별칭이 없으면 빈 배열). 수집 carry가 그
// 주소의 항목을 버리는 데 쓴다.
//
// 오류(failure 진단): collided 없이 두 주소가 한 노드로 풀림 InvalidArgument·PrefabAliasCollision과
// Error 로그, in과 out이 같은 객체 InvalidArgument, 할당 실패 OutOfMemory(out은 빈 집합).
ROCKS_PREFAB_API Result<void>
CanonicalizePrefabOverrideSet(const PrefabArchetype& archetype, const PrefabOverrideSet& in,
                              PrefabOverrideSet& out, AssetDiagnostic* failure = nullptr,
                              Array<uint8>* collided = nullptr) noexcept;

} // namespace rocks
