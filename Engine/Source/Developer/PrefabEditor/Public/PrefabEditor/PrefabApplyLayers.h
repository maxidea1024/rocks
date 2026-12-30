#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <World/LevelExpandedReference.h>

// Apply to source 층 나누기·주소 옮기기다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.11절 —
// 17-Pf7cApply.ko.md 16.28.4절). 닫은 고르기의 항목을 P 저장물의 층(본문·중첩 i·새 중첩 배치,
// variant면 V 하나)으로 나누고 그 층 주소 체계로 옮긴다. 결과는 Apply 열기 입력(16.28.6절)의
// 재료다.
//
// 스레드: 데이터만 본다(World 없음 — TypeRegistry 조회는 그 등록 규칙을 따른다).
namespace rocks {

// 본문 층 항목이 다른 층 노드를 가리키던 참조 자리 하나다(16.29.1절 R4 — 열기가 행으로 쓴다).
// 나누기는 그 자리를 0으로 둔다.
struct PrefabApplyCrossFix {
    explicit PrefabApplyCrossFix(Allocator& allocator) noexcept
        : path(allocator), target(allocator) {
    }

    // 참조를 담은 본문 층 집합 주소 번호다(1부터 — 값 항목은 그 주소, 추가 항목은 그 노드 자신).
    uint32 referrer = 0;
    // referrer 안 자리 경로다(필드 단계, 배열 원소면 indexed·index).
    Array<LevelExpandedReferenceStep> path;
    // P' frame 대상 주소다(원형 노드는 A 주소 그대로, 추가 노드는 ([층 머리], NodeGuid)).
    PrefabNodeAddress target;
    bool weak = false;
};

// 층 하나다.
struct PrefabApplyLayer {
    explicit PrefabApplyLayer(Allocator& allocator) noexcept : set(allocator), base(allocator) {
    }

    // 빈 Guid는 본문 층(variant면 V 층), 그 밖은 중첩 NodeGuid(P의 중첩 N_i 또는 새 중첩 배치 G)다.
    Guid head;
    // 새 중첩 배치면 그 NestedInstance 항목의 plan.set.added 위치 + 1이다(transform·prefab은 그
    // 항목에서 읽는다). 아니면 0이다.
    uint32 nestedAdded = 0;
    // 새 중첩 배치면 그 NestedInstance 항목의 prefab·transform 사본이다(열기는 plan 없이 이
    // 층만으로 배치를 만든다 — 16.29.12절). 아니면 0·기본값이다.
    AssetId prefab{};
    Transform transform;
    // 그 층 주소 체계로 옮긴 항목이다(중첩 층은 경로 머리를 벗긴 주소).
    PrefabOverrideSet set;
    // 미리 뺀 층이다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절 — Apply 사이 층): 참이면
    // 열기는 저장물의 그 자리 집합 O(variant 층은 V, 저장 중첩 층은 nested[head].overrides) 대신
    // base(O' = Subtract(O, D))를 쓴다. baseHash는 O의 HashPrefabOverrideSet이다(저장물이 그 뒤
    // 바뀌었으면 열기가 거부한다). 본문 층(비variant)·새 중첩 배치 층에는 둘 수 없다.
    bool replaced = false;
    PrefabOverrideSet base;
    ContentHash baseHash{};
};

// 나누기 결과다. 실패하면 비어 있다.
struct PrefabApplyLayers {
    explicit PrefabApplyLayers(Allocator& allocator) noexcept
        : layers(allocator), crossFixes(allocator) {
    }

    bool variant = false;
    // layers[0]은 늘 본문 층(비어도 둔다)이고 나머지는 head GuidLess 순이다(고른 항목이 있거나 새
    // 중첩 배치인 층만).
    Array<PrefabApplyLayer> layers;
    // (referrer, path) 순이다. variant면 비어 있다.
    Array<PrefabApplyCrossFix> crossFixes;
};

// plan의 닫은 고르기 closed를 층으로 나눠 out에 담는다(16.29.11절 — out의 앞 값은 버린다).
//
// archetype은 plan을 만든 추적 항목의 원형 A다(PrefabInstanceRecord::archetype — 층 원형이면 그것).
// 목표 기준 plan(plan.target이 0 아님 — Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절)이면 그
// 목표의 평범한 원형 T이고 plan.targets[target]의 asset·revision과 대조한다. 노드 타입은 A 본문
// NodeTable과 추가 노드 type·소유 subobject 표에서 얻는다(병합과 같다).
//
// 규칙: 층 표지는 plan.layers다. 비variant에서 NestedInstance 추가 항목은 본문 집합에 넣지 않고 새
// 중첩 배치 층(head = 그 NodeGuid, nestedAdded)이 된다. 층마다 원형 칸은 S 원형 칸 가운데 그 층
// 주소(중첩 층은 경로 머리를 벗김), 추가 칸은 고른 그 층 추가 노드다(S 순서). 값 payload·추가
// record의 참조 번호는 그 층 번호로 다시 쓰고, 본문 층 항목이 다른 층 노드를 가리키면 0과
// crossFixes 하나다. typeVersions는 그 층 항목 노드 타입의 행만 둔다. SoftEntityId는 바꾸지 않는다.
//
// 사용 예(Apply 준비):
//   Array<PrefabOverrideEntryRef> closed(allocator);
//   if (auto ok = ClosePrefabApplySelection(plan, picked, closed, &issues); !ok) { return ok; }
//   PrefabApplyLayers layers(allocator);
//   if (auto ok = SplitPrefabApplyLayers(types, *record->archetype, plan, closed.View(), layers,
//                                        &issues); !ok) { return ok; }
//
// 오류(Error 로그, 원인 항목이 있으면 issues에 PrefabApplySkipped 진단): archetype의 asset·
// resolvedRevision이 plan(목표 plan이면 그 목표 칸)과 다름, plan.target이 목표 표 밖, plan 표
// 길이가 set과 다름, closed가 (종류, 번호) 오름차순·겹침 없음이 아니거나 집합 종류가 아니거나 범위
// 밖이거나 Applicable이 아님, 고른 추가 항목의 추가 부모를 고르지 않음, 고르지 않은 추가 노드를
// 가리키는 참조, 중첩 층 항목이 다른 층을 가리킴, 다시 찾을 수 없는 자리의 층 밖 참조 —
// InvalidArgument. 스키마로 걸을 수 없는 자리에 바뀔 번호가 있음
// InvalidArgument(PrefabOverrideNeedsReview 진단), 노드 타입 lease 오류, 참조 걷기 오류, 결과
// 집합 검증 오류, 할당 실패.
ROCKS_PREFABEDITOR_API Result<void>
SplitPrefabApplyLayers(TypeRegistry& types, const PrefabArchetype& archetype,
                       const PrefabApplyPlan& plan, Span<const PrefabOverrideEntryRef> closed,
                       PrefabApplyLayers& out,
                       Array<PrefabOverrideIssue>* issues = nullptr) noexcept;

} // namespace rocks
