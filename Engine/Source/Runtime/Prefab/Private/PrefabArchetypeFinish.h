#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabArchetype.h>

// 해석 3단계(타입 lease·주소 색인·root 목록)다(Docs/Design/Prefab 15.16절 PF6c1). 평범한 해석
// (ResolvePrefabArchetype)과 펼치기가 함께 쓴다.
namespace rocks {

// 원형 부품의 주소 별칭 하나다(from → 대상 주소 to — Docs/Design/Prefab/23-Pf7eUnpack.ko.md
// 16.32.6절 U14). Finish가 to를 정상 색인으로 노드 번호로 바꾼다.
struct PrefabArchetypePartAlias {
    explicit PrefabArchetypePartAlias(Allocator& allocator) noexcept
        : from(allocator), to(allocator) {
    }

    PrefabNodeAddress from;
    PrefabNodeAddress to;
};

// 원형 부품의 접두 별칭 하나다(from → 대상 경로 to — Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md
// 16.33.12절). Finish가 to를 경로 행 번호로 바꾼다(없으면 버린다).
struct PrefabArchetypePartPathAlias {
    explicit PrefabArchetypePartPathAlias(Allocator& allocator) noexcept
        : from(allocator), to(allocator) {
    }

    Array<Guid> from;
    Array<Guid> to;
};

// 원형을 이룰 부품이다(앞 단계가 판정을 끝낸 값 — FinishPrefabArchetype이 옮겨 갖는다).
struct PrefabArchetypeParts {
    explicit PrefabArchetypeParts(Allocator& allocator) noexcept
        : graphs(allocator), nodeInfo(allocator), nodePaths(allocator), paths(allocator),
          issues(allocator), layered(allocator), leases(allocator), aliases(allocator),
          pathAliases(allocator), replacedRoots(allocator) {
    }

    AssetId asset{};
    // variant 기준 prefab이다(아니면 빈 id — PrefabArchetype::VariantBase).
    AssetId variantBase{};
    ContentHash resolvedRevision{};
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor;
    // 부분 그래프다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E1 — 이어진 구간이 노드
    // 전부를 덮는다, 노드 0개면 빈다). 그래프마다 표 판정(judged)이 끝나 있다. importTypes는
    // Finish가 채운다(들어올 때 비어 있어야 한다).
    Array<PrefabArchetypeGraph> graphs;
    Array<PrefabNodeInfo> nodeInfo;
    // 노드마다 경로 번호다(비면 모두 0 — 평범한 원형).
    Array<uint32> nodePaths;
    // 경로 표다(비면 빈 경로 하나 — 평범한 원형). 있으면 0번이 빈 경로여야 한다.
    Array<PrefabArchetypePath> paths;
    Array<PrefabArchetypeIssue> issues;
    // 편집기 층 원형 표다(평범한 원형·펼친 원형은 빈다 — 15.29.15절).
    Array<PrefabLayeredNested> layered;
    // 편집기 층 원형의 기준 원형이다(layered와 함께 — 15.29.20절 층 재료).
    SharedPtr<const PrefabArchetype> layeredBase;
    // 층 원형이 쥘 상주 lease다(16.37.3절 B9 3).
    Array<AssetLease> leases;
    // lease를 이을 앞 원형이다(RefreshVanishedPrefabArchetype — 없으면 null).
    SharedPtr<const PrefabArchetype> leaseSource;
    // 주소 별칭이다(from 경로는 비지 않고 MaxPrefabNestingDepth 이하 — 호출자가 거른다).
    Array<PrefabArchetypePartAlias> aliases;
    // 참이면 대상 없는 별칭이 손상(CorruptData·PrefabNodeTableMismatch)이다(본문만 있는 해석 —
    // 저장은 대상 있는 별칭만 쓴다). 거짓이면 대상 없는 별칭을 버린다(펼친 원형 — 층 집합이 대상을
    // 지운 경우).
    bool aliasTargetsRequired = false;
    // 접두 별칭이다(from은 2..MaxPrefabNestingDepth, to는 from보다 짧음 — 호출자가 거른다). 대상
    // 경로 행이 없으면 버린다.
    Array<PrefabArchetypePartPathAlias> pathAliases;
    // 참이면 사슬이 이어지지 않는 접두 별칭이 손상(CorruptData·PrefabNodeTableMismatch)이다(쿠킹
    // 입력 — 쿠커는 이어지는 것만 쓴다, Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C3).
    bool pathAliasRowsRequired = false;
    // 펼친 층 원형 하나라도 기본값 지문이 달랐는지다(15.17절).
    bool layerChangedDefaults = false;
    // 사라진 선언 부분을 정리하며 남긴 내용이다(PrefabRefreshNotes — 펼치기는 층마다 모은다).
    Array<PrefabReplacedRoot> replacedRoots;
    bool emptiedRequired = false;
};

// parts로 원형을 만든다: 본문 타입 lease(모든 그래프 표 — MayHoldSoftEntityIds 판정), 노드 주소
// Entity와 색인, table(원형 NodeTable — nodeInfo와 같은 길이, outer는 원형 번호 + 1 표기)의 Outer
// 없는 노드로 root 목록, 그래프 import 타입(NodeType으로 푼다). 어느 스레드에서나 부른다.
//
// 오류(failure 진단 — asset = parts.asset): 부품 모양 위반(nodePaths·table 길이, 그래프 구간이
// 이어지지 않거나 노드 전부를 덮지 않음·빈 그래프·MaxPrefabNodes 넘는 그래프·MaxPrefabGraphs 넘는
// 그래프 수·importTypes가 비지 않음, import가 범위 밖이거나 자기 그래프를 가리킴, 경로 번호 범위,
// 0번이 빈 경로가 아님, 1번 이후가 빈 경로, 경로 원소가 빈 Guid, 같은 경로 행 둘, 경로와
// transforms 길이 다름, 경로가 MaxPrefabNestingDepth보다 김, 별칭 from 경로가 비거나 한도보다
// 김 — 호출자 계약 위반) InvalidArgument와 Error 로그, 노드 주소 Entity 겹침 InvalidArgument·
// PrefabDuplicateNodeGuid와 Error 로그(15.17절), aliasTargetsRequired인데 대상 없는 별칭
// CorruptData·PrefabNodeTableMismatch와 Error 로그, 한 주소 Entity의 별칭이 다른 노드로
// 풀림 InvalidArgument·PrefabDuplicateNodeGuid와 Error 로그(같은 대상이면 함께 둔다 — 합성 주소,
// 같은 from·같은 대상은 하나로 둔다), 미등록 타입 NotFound, 할당 실패.
// 정상 노드와 같은 주소의 별칭(가려진 별칭)은 표에 넣지 않는다(16.32.6절). 접두 별칭은 대상 경로
// 행이 없으면 버리고, from이 2..MaxPrefabNestingDepth가 아니거나 대상이 from보다 짧지 않으면 계약
// 위반 InvalidArgument, 같은 from이 다른 대상으로 가면 InvalidArgument·PrefabDuplicateNodeGuid와
// Error 로그다(같은 대상이면 하나로 둔다 — 16.33.12절).
// 시험이 직접 부르므로 내보낸다(공개 헤더에는 없다).
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
FinishPrefabArchetype(Allocator& allocator, TypeRegistry& types, PrefabArchetypeParts&& parts,
                      Span<const GraphNodeTableEntry> table, AssetDiagnostic* failure) noexcept;

// graph(원형 부분 그래프)의 NodeTable을 out 끝에 더한다(Docs/Design/Prefab/
// 30-Pf8cPartialGraphs.ko.md 16.38.1절 E8 — outer는 그래프 지역 번호 + 1에서 원형 번호 + 1로
// 옮긴다, 0은 그대로). record는 graph.body를 가리킨다(참조 번호는 그래프 지역 번호 그대로). 펼치기·
// 쿠킹 평탄화·쿠킹 읽기가 이 함수로 표를 만들어 FinishPrefabArchetype에 넘긴다. 시험이 직접
// 부르므로 내보낸다.
// 오류: NodeTable 읽기 오류, 본문 노드 수가 graph.nodeCount와 다름 CorruptData(Error 로그 — Stage가
// 그래프마다 만든 handle을 이어 원형 번호로 쓰므로 어긋나면 handle이 밀린다), 할당 실패. 실패하면
// out은 그대로다.
ROCKS_PREFAB_API Result<void> AppendPrefabGraphNodeTable(Allocator& allocator,
                                                         const PrefabArchetypeGraph& graph,
                                                         Array<GraphNodeTableEntry>& out) noexcept;

// 부분 그래프 표 added를 합집합 into에 더한다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
// 16.38.1절 E6 — 쿠킹 asset의 bodyTypes·bodySubobjects는 그래프 표의 합집합이다). 둘 다 키 순
// 정렬(타입은 TypeId, subobject는 (owner, subobject) — WorldBody 표 순서)·같은 키 하나여야 하고
// 결과도 그렇다. 같은 키 행은 지문(schemaVersion·classDefaults, defaults)까지 같아야 한다(한 원형
// 안 같은 타입의 기본값 지문은 하나다).
//
// 사용 예(쿠킹 칸):
//   for (const PrefabArchetypeGraph& graph : archetype.Graphs()) {
//       if (auto merged = MergePrefabGraphTypes(graph.types.View(), types); !merged) { ... }
//   }
//
// 오류(로그 없음 — 호출자가 문맥과 함께 남긴다): added 정렬 위반·같은 키의 지문이 다름
// InvalidArgument, 할당 실패 OutOfMemory. 실패하면 into는 그대로다.
Result<void> MergePrefabGraphTypes(Span<const WorldBodyType> added,
                                   Array<WorldBodyType>& into) noexcept;
Result<void> MergePrefabGraphSubobjects(Span<const WorldBodySubobject> added,
                                        Array<WorldBodySubobject>& into) noexcept;

// 패키지에서 읽은 asset 별칭 aliases의 형식을 본다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md
// 16.32.6절 U14 검증): 수 MaxPrefabNodeAliases 이하, from 경로가 비지 않고 MaxPrefabNestingDepth
// 이하이며 원소 0 없음, from·to 노드 0 아님, 대상 경로 toPath는 MaxPrefabNestingDepth − 1 이하에
// 원소 0 없음, (from 경로 사전 순, from 노드) 정렬·같은 from 하나, variant에 별칭 없음, 본문 없는
// prefab(hasBody 거짓)에 본문 대상 별칭(toPath 빔) 없음(25-Pf7e3c2Session 16.33.16절 S12).
// 대상이 있는지는 Finish가 본다.
//
// 오류(failure 진단 — asset): 위반 CorruptData·CorruptPackage와 Error 로그.
Result<void> CheckPrefabAssetAliases(AssetId asset, Span<const PrefabNodeAlias> aliases,
                                     bool hasBody, bool variant, AssetDiagnostic* failure) noexcept;

// asset 별칭 aliases를 부품 별칭(대상 = (toPath, to))으로 out 끝에 더한다. 오류: 할당 실패.
Result<void> AppendPrefabAssetAliasParts(Span<const PrefabNodeAlias> aliases,
                                         Array<PrefabArchetypePartAlias>& out) noexcept;

// 층 원형 layer의 펼친 별칭을 접두 prefix로 올려 out 끝에 더한다(16.32.6절 펼친 원형): from은
// prefix ++ from, 대상은 prefix ++ 그 노드의 정규 주소다. 올린 from이 MaxPrefabNestingDepth보다
// 길면 버린다(풀기 전에는 그 깊이 주소를 만들 수 없었다). 오류: 할당 실패.
Result<void> AppendPrefabLayerAliasParts(const PrefabArchetype& layer, Span<const Guid> prefix,
                                         Array<PrefabArchetypePartAlias>& out) noexcept;

// 패키지에서 읽은 asset 접두 별칭 aliases의 형식을 본다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md
// 16.33.12·16.33.13절): 수 MaxPrefabPathAliases 이하, from 길이 2..MaxPrefabNestingDepth이고 원소
// 0 없음, to 0 아님, from 경로 사전 순 정렬·같은 from 하나, variant에 별칭 없음. to가 지금 중첩
// 배치인지는 보지 않는다(대상 중첩을 뒤에 풀었으면 노드 별칭·다음 접두 별칭으로 이어진다 — 사슬이
// 끊긴 별칭은 원형 마무리가 버린다).
//
// 오류(failure 진단 — asset): 위반 CorruptData·CorruptPackage와 Error 로그.
Result<void> CheckPrefabAssetPathAliases(AssetId asset, Span<const PrefabPathAlias> aliases,
                                         bool variant, AssetDiagnostic* failure) noexcept;

// 쿠킹 asset의 별칭 표 형식을 본다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C1·C3): 수 한도
// (MaxPrefabNodeAliases·MaxPrefabCookedPathAliases), 별칭 from 경로 1..MaxPrefabNestingDepth·대상
// 경로 MaxPrefabNestingDepth 이하·원소와 노드 0 없음, 접두 별칭 from 2..MaxPrefabNestingDepth·to
// 1..from보다 짧음·원소 0 없음, from 순 정렬·같은 from 하나. 대상이 있는지는 Finish가 본다.
//
// 오류(failure 진단 — asset): 위반 CorruptData·CorruptPackage와 Error 로그.
Result<void> CheckPrefabCookedAliases(AssetId asset, Span<const PrefabCookedAlias> aliases,
                                      Span<const PrefabCookedPathAlias> pathAliases,
                                      AssetDiagnostic* failure) noexcept;

// asset 접두 별칭 aliases를 부품 별칭(대상 = [to])으로 out 끝에 더한다. 오류: 할당 실패.
Result<void> AppendPrefabAssetPathAliasParts(Span<const PrefabPathAlias> aliases,
                                             Array<PrefabArchetypePartPathAlias>& out) noexcept;

// 층 원형 layer의 펼친 접두 별칭을 접두 prefix로 올려 out 끝에 더한다(16.33.12절): from은 prefix
// ++ from, 대상은 prefix ++ to다. 올린 from이 MaxPrefabNestingDepth보다 길면 버린다.
// 오류: 할당 실패.
Result<void> AppendPrefabLayerPathAliasParts(const PrefabArchetype& layer, Span<const Guid> prefix,
                                             Array<PrefabArchetypePartPathAlias>& out) noexcept;

// 층 원형 layer의 사라진 root 표를 접두 prefix로 올려 out 끝에 더한다. 올린 경로가
// MaxPrefabNestingDepth보다 길면 버린다. 오류: 할당 실패.
Result<void> AppendPrefabLayerReplacedRoots(const PrefabArchetype& layer, Span<const Guid> prefix,
                                            Array<PrefabReplacedRoot>& out) noexcept;

} // namespace rocks
