#pragma once

#include <Base/Types.h>
#include <ObjectSerialization/ObjectGraph.h>

// 프리팹 원형 한도다(Docs/Design/Prefab 3.8절·11.4절).
namespace rocks {

// 원형 하나의 노드 수 상한이다(Actor·Component·선언 subobject 모두).
inline constexpr uint32 MaxPrefabNodes = 4096;
// 원형 본문(graph v2 byte) 상한이다.
inline constexpr usize MaxPrefabBodyBytes = usize{64} * 1024 * 1024;
// 원형 본문의 필드·원소 누계와 값 하나의 크기 상한이다.
inline constexpr uint32 MaxPrefabTotalFields = 1u << 20;
inline constexpr uint32 MaxPrefabTotalElements = 1u << 22;
inline constexpr usize MaxPrefabValueBytes = usize{16} * 1024 * 1024;
// 일괄 spawn이 한 transaction(Commit 하나 — GC 정지 구간)에 올리는 노드 합 상한이자 펼친 원형
// 하나의 노드 합 상한이다(3.9절 — 넘으면 묶음을 나눈다,
// Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E2). 인스턴스 하나는 이 값 이하라
// 묶음마다 인스턴스가 적어도 하나다.
inline constexpr uint32 MaxPrefabInstanceNodes = 65536;
static_assert(MaxPrefabInstanceNodes >= MaxPrefabNodes);
// 펼친 원형의 부분 그래프 수 상한이다(16.38.1절 E2 — 그래프마다 MaxPrefabNodes 이하로 탐욕 묶기라
// 이웃한 두 그래프의 합이 MaxPrefabNodes를 넘으므로 실제로는 31 이하다. 쿠킹 형식 읽기 검사용).
inline constexpr uint32 MaxPrefabGraphs = 64;
// 부분 그래프 하나가 가리키는 다른 그래프 노드(graph import) 수 상한이다(16.38.2절 —
// MakePrefabGraphLimits의 외부 참조 수).
inline constexpr uint32 MaxPrefabGraphImports = MaxPrefabInstanceNodes;
// 쿠킹 원형 칸 한도다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6 — 부분 그래프로
// 펼친 원형 전체라 편집기 본문 한도보다 크다): 노드 수(PrefabAsset::nodeInfo·cookedNodePaths
// MaxElements), 경로 행 수(펼친 중첩 배치마다 — cookedPaths), 접두 별칭 수(층마다 올린 별칭 —
// cookedPathAliases). 넘으면 쿠킹 해석이 CorruptData·CorruptPackage다.
inline constexpr uint32 MaxPrefabCookedNodes = MaxPrefabInstanceNodes;
inline constexpr uint32 MaxPrefabCookedPaths = 65536;
inline constexpr uint32 MaxPrefabCookedPathAliases = 65536;
// 인스턴스 override 집합 한도다(Docs/Design/Prefab 3.8절·13.3절 — PrefabOverrideSet): 항목 합(값 +
// key + 추가 노드 + 삭제), 노드 주소 수, 항목 payload·key·Map 값·추가 노드 Record 하나의 byte, 집합
// 내용 byte 합(Guid 16·U32 4·byte 배열 길이의 합). 넘으면 CapacityExceeded·PrefabOverrideLimit다.
inline constexpr uint32 MaxPrefabOverrides = 65536;
inline constexpr uint32 MaxPrefabOverrideAddresses = 65536;
inline constexpr usize MaxPrefabOverrideValueBytes = usize{1} * 1024 * 1024;
inline constexpr usize MaxPrefabOverrideSetBytes = usize{64} * 1024 * 1024;
// variant·중첩 한도다(Docs/Design/Prefab 15.3절 — PF6): 기준 사슬 길이(층마다 센다), 중첩 경로
// 깊이(instancePath 길이), 본문 중첩 인스턴스 수(PrefabAsset::nested MaxElements와 같다), 본문에서
// 중첩 노드로 가는 참조 행 수(PrefabAsset::crossReferences MaxElements와 같다). 사슬·깊이를 넘으면
// CapacityExceeded·PrefabDepthExceeded, 행 수를 넘으면
// CapacityExceeded·PrefabCrossReferenceLimit다.
inline constexpr uint32 MaxPrefabBaseDepth = 16;
inline constexpr uint32 MaxPrefabNestingDepth = 16;
inline constexpr uint32 MaxPrefabNestedInstances = 4096;
inline constexpr uint32 MaxPrefabCrossReferences = 65536;
// 한 prefab의 주소 별칭 수 상한이다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 —
// PrefabAsset::aliases MaxElements와 같다). 넘으면 CorruptData·CorruptPackage다.
inline constexpr uint32 MaxPrefabNodeAliases = 65536;
// 한 prefab의 접두 별칭 수 상한이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.12절 —
// PrefabAsset::pathAliases MaxElements와 같고, 별칭 to가 중첩 배치라 중첩 배치 한도와 같다). 넘으면
// CorruptData·CorruptPackage다.
inline constexpr uint32 MaxPrefabPathAliases = 4096;
// 파생 틀·Entity 경로 길이 상한이다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O3 —
// PrefabPlacement::entityFrame MaxElements와 같다). 한 층 풀기는 주소를 얕게 하지만 Entity 경로는
// 그대로 두므로 주소 깊이(MaxPrefabNestingDepth)보다 넉넉하다. 만드는 쪽(풀기·저장)이 넘는 것을
// 거부하고, 해석 때 넘으면 CapacityExceeded·PrefabDepthExceeded다.
inline constexpr uint32 MaxPrefabEntityPathDepth = 64;
static_assert(MaxPrefabEntityPathDepth >= MaxPrefabNestingDepth + 1);

// 원형 본문 graph 한도다(노드 MaxPrefabNodes, 외부 참조 MaxPrefabGraphImports — 펼친 원형의 다른
// 부분 그래프 노드, byte MaxPrefabBodyBytes). 인코딩·NodeTable 읽기·해석이 같은 값을 쓴다. 저장
// prefab 본문은 외부 참조가 없다(import 타입 없이 Validate하므로 외부가 섞이면 손상 CorruptData다).
//
// 사용 예:
//   Array<GraphNodeTableEntry> nodes(allocator);
//   auto read = ReadGraphNodeTable(allocator, body, MakePrefabGraphLimits(), nodes);
ROCKS_PREFAB_API ObjectGraphLimits MakePrefabGraphLimits() noexcept;

} // namespace rocks
