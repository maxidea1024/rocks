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

// 원형을 이룰 부품이다(앞 단계가 판정을 끝낸 값 — FinishPrefabArchetype이 옮겨 갖는다).
struct PrefabArchetypeParts {
    explicit PrefabArchetypeParts(Allocator& allocator) noexcept
        : body(allocator), nodeInfo(allocator), bodyTypes(allocator), bodySubobjects(allocator),
          judged(allocator), nodePaths(allocator), paths(allocator), issues(allocator),
          layered(allocator) {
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
    // 펼친 층 원형 하나라도 기본값 지문이 달랐는지다(15.17절).
    bool layerChangedDefaults = false;
};

// parts로 원형을 만든다: 본문 타입 lease(MayHoldSoftEntityIds 판정), 노드 주소 Entity와 색인, table
// (본문 NodeTable — nodeInfo와 같은 길이)의 Outer 없는 노드로 root 목록. 어느 스레드에서나 부른다.
//
// 오류(failure 진단 — asset = parts.asset): 부품 모양 위반(nodePaths·table 길이, 경로 번호 범위,
// 0번이 빈 경로가 아님, 1번 이후가 빈 경로, 경로 원소가 빈 Guid, 같은 경로 행 둘, 경로와
// transforms 길이 다름, 경로가 MaxPrefabNestingDepth보다 김 — 호출자
// 계약 위반) InvalidArgument와 Error 로그, 노드 주소 Entity 겹침 InvalidArgument·
// PrefabDuplicateNodeGuid와 Error 로그(15.17절), 미등록 타입 NotFound, 할당 실패.
// 시험이 직접 부르므로 내보낸다(공개 헤더에는 없다).
ROCKS_PREFAB_API Result<SharedPtr<const PrefabArchetype>>
FinishPrefabArchetype(Allocator& allocator, TypeRegistry& types, PrefabArchetypeParts&& parts,
                      Span<const GraphNodeTableEntry> table, AssetDiagnostic* failure) noexcept;

} // namespace rocks
