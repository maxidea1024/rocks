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
