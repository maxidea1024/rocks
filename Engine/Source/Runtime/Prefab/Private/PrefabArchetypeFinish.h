#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <ObjectSerialization/ObjectGraph.h>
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

// 원형을 이룰 부품이다(앞 단계가 판정을 끝낸 값 — FinishPrefabArchetype이 옮겨 갖는다).
struct PrefabArchetypeParts {
    explicit PrefabArchetypeParts(Allocator& allocator) noexcept
        : body(allocator), nodeInfo(allocator), bodyTypes(allocator), bodySubobjects(allocator),
          judged(allocator), nodePaths(allocator), paths(allocator), issues(allocator),
          layered(allocator), aliases(allocator) {
    }

    AssetId asset{};
    // variant 기준 prefab이다(아니면 빈 id — PrefabArchetype::VariantBase).
    AssetId variantBase{};
    ContentHash resolvedRevision{};
    ClassDefaultsConfiguration configuration = ClassDefaultsConfiguration::Editor;
    Array<uint8> body;
    Array<PrefabNodeInfo> nodeInfo;
    Array<WorldBodyType> bodyTypes;
    Array<WorldBodySubobject> bodySubobjects;
    // bodyTypes·bodySubobjects 표 판정이다.
    WorldBodyTableCheck judged;
    // 노드마다 경로 번호다(비면 모두 0 — 평범한 원형).
    Array<uint32> nodePaths;
    // 경로 표다(비면 빈 경로 하나 — 평범한 원형). 있으면 0번이 빈 경로여야 한다.
    Array<PrefabArchetypePath> paths;
    Array<PrefabArchetypeIssue> issues;
    // 편집기 층 원형 표다(평범한 원형·펼친 원형은 빈다 — 15.29.15절).
    Array<PrefabLayeredNested> layered;
    // 편집기 층 원형의 기준 원형이다(layered와 함께 — 15.29.20절 층 재료).
    SharedPtr<const PrefabArchetype> layeredBase;
    // 주소 별칭이다(from 경로는 비지 않고 MaxPrefabNestingDepth 이하 — 호출자가 거른다).
    Array<PrefabArchetypePartAlias> aliases;
    // 참이면 대상 없는 별칭이 손상(CorruptData·PrefabNodeTableMismatch)이다(본문만 있는 해석 —
    // 저장은 대상 있는 별칭만 쓴다). 거짓이면 대상 없는 별칭을 버린다(펼친 원형 — 층 집합이 대상을
    // 지운 경우).
    bool aliasTargetsRequired = false;
    // 펼친 층 원형 하나라도 기본값 지문이 달랐는지다(15.17절).
    bool layerChangedDefaults = false;
};

// parts로 원형을 만든다: 본문 타입 lease(MayHoldSoftEntityIds 판정), 노드 주소 Entity와 색인, table
// (본문 NodeTable — nodeInfo와 같은 길이)의 Outer 없는 노드로 root 목록. 어느 스레드에서나 부른다.
//
// 오류(failure 진단 — asset = parts.asset): 부품 모양 위반(nodePaths·table 길이, 경로 번호 범위,
// 0번이 빈 경로가 아님, 1번 이후가 빈 경로, 경로 원소가 빈 Guid, 같은 경로 행 둘, 경로와
// transforms 길이 다름, 경로가 MaxPrefabNestingDepth보다 김, 별칭 from 경로가 비거나 한도보다
// 김 — 호출자 계약 위반) InvalidArgument와 Error 로그, 노드 주소 Entity 겹침 InvalidArgument·
// PrefabDuplicateNodeGuid와 Error 로그(15.17절), aliasTargetsRequired인데 대상 없는 별칭
// CorruptData·PrefabNodeTableMismatch와 Error 로그, 한 주소 Entity에 별칭 둘(같은 from 반복
// 포함) InvalidArgument·PrefabDuplicateNodeGuid와 Error 로그, 미등록 타입 NotFound, 할당 실패.
// 정상 노드와 같은 주소의 별칭(가려진 별칭)은 표에 넣지 않는다(16.32.6절).
// 시험이 직접 부르므로 내보낸다(공개 헤더에는 없다).
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
FinishPrefabArchetype(Allocator& allocator, TypeRegistry& types, PrefabArchetypeParts&& parts,
                      Span<const GraphNodeTableEntry> table, AssetDiagnostic* failure) noexcept;

// 패키지에서 읽은 asset 별칭 aliases의 형식을 본다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md
// 16.32.6절 U14 검증): 수 MaxPrefabNodeAliases 이하, from 경로가 비지 않고 MaxPrefabNestingDepth
// 이하이며 원소 0 없음, from·to 노드 0 아님, (from 경로 사전 순, from 노드) 정렬·같은 from 하나,
// 본문 없는 prefab(hasBody 거짓)·variant에 별칭 없음. 대상이 본문에 있는지는 Finish가 본다.
//
// 오류(failure 진단 — asset): 위반 CorruptData·CorruptPackage와 Error 로그.
Result<void> CheckPrefabAssetAliases(AssetId asset, Span<const PrefabNodeAlias> aliases,
                                     bool hasBody, bool variant, AssetDiagnostic* failure) noexcept;

// asset 별칭 aliases를 부품 별칭(대상 = (빈 경로, to))으로 out 끝에 더한다. 오류: 할당 실패.
Result<void> AppendPrefabAssetAliasParts(Span<const PrefabNodeAlias> aliases,
                                         Array<PrefabArchetypePartAlias>& out) noexcept;

// 두 인스턴스 경로(Guid 사슬)가 같은지 본다 — 원형 색인과 펼치기 교차 행이 같이 쓴다.
bool SamePrefabInstancePath(Span<const Guid> left, Span<const Guid> right) noexcept;

// 층 원형 layer의 펼친 별칭을 접두 prefix로 올려 out 끝에 더한다(16.32.6절 펼친 원형): from은
// prefix ++ from, 대상은 prefix ++ 그 노드의 정규 주소다. 올린 from이 MaxPrefabNestingDepth보다
// 길면 버린다(풀기 전에는 그 깊이 주소를 만들 수 없었다). 오류: 할당 실패.
Result<void> AppendPrefabLayerAliasParts(const PrefabArchetype& layer, Span<const Guid> prefix,
                                         Array<PrefabArchetypePartAlias>& out) noexcept;

} // namespace rocks
