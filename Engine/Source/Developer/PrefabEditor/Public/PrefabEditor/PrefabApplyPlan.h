#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <PrefabEditor/PrefabPlacementSync.h>

// Apply to source 준비다(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.28.2절, 18-Pf7c1Plan.ko.md
// 16.29.10절 — UE ApplyInstanceChangesToBlueprint 대응, Unity 항목 단위 적용). 추적 인스턴스의 지금
// override 집합 S를 원형 주소 체계로 모으고 항목마다 원형으로 올릴 수 있는지 분류한다. 편집기는 이
// 분류를 목록으로 보여 주고, 사용자가 고른 항목을 ClosePrefabApplySelection으로 닫아 실제 올릴
// 목록을 얻는다.
//
// 스레드: World 소유 스레드(편집기 게임 스레드) 전용이다(ClosePrefabApplySelection은 데이터만
// 본다).
namespace rocks {

// 항목 분류다(16.28.2절 — 앞이 이긴다: Carried, InstanceScope, Placement, External, CrossLayer).
enum class PrefabApplyClass : uint8 {
    // 올릴 수 있다.
    Applicable,
    // 최상위 필드가 EditScope = Instance다(UE SkipInstanceOnlyProperties — 인스턴스에 남는다).
    InstanceScope,
    // 빈 경로 최상위 root의 relativeTransform·attachParent다(인스턴스 배치 위치 — UE root
    // transform 규칙).
    Placement,
    // 수집이 옮긴 고아·검토 항목이다(대상이 원형에 없거나 버전이 다르다).
    Carried,
    // SoftEntityId가 원형 노드·추가 Actor가 아닌 대상(레벨의 다른 Actor 등)을 가리킨다.
    External,
    // 층 밖을 가리키는 참조다: 중첩 층 항목이 다른 층을, 또는 본문 층 항목이 중첩 층을 행으로 담을
    // 수 없는 자리(Map 값·attachParent 등)로 가리킨다. 걸을 수 없는 자리가 있어도 여기다.
    CrossLayer
};

// 항목 하나가 가리키는 추가 항목이다(객체 참조 번호·SoftEntityId — 고르기 닫힘이 따라간다).
struct PrefabApplyLink {
    // 가리키는 항목이다(Value·Added).
    PrefabOverrideEntryRef from;
    // 가리킨 대상의 set.added 위치다.
    uint32 added = 0;
};

// 준비 입력이다.
struct PrefabApplyPlanInput {
    // 편집 세션 fill이 채운 수집 입력이다(addedRoots·guids·명시 열쇠 — CapturePrefabPlacement와
    // 같다, numbers·frameMismatches 출력 칸은 쓰지 않는다).
    PrefabPlacementCaptureInput capture;
    // 인스턴스 prefab P가 variant(기준 있는 prefab)인지다. 편집기가 P 저장물의 base로 정한다.
    // variant면 층이 하나라 CrossLayer가 없다.
    bool variant = false;
};

// 준비 결과다. 실패하면 모든 칸이 빈다.
struct PrefabApplyPlan {
    explicit PrefabApplyPlan(Allocator& allocator) noexcept
        : set(allocator), values(allocator), keys(allocator), added(allocator), removed(allocator),
          carried(allocator), layers(allocator), paths(allocator), links(allocator),
          skippedStates(allocator) {
    }

    // 인스턴스의 지금 집합 S다(원형 주소 체계 — CollectPrefabOverrides 결과).
    PrefabOverrideSet set;
    // 항목마다 분류다(set의 같은 이름 칸과 길이가 같다).
    Array<PrefabApplyClass> values;
    Array<PrefabApplyClass> keys;
    Array<PrefabApplyClass> added;
    Array<PrefabApplyClass> removed;
    // 수집이 옮긴 항목이다((종류, 위치) 순 — PrefabCollectInput::carriedOut).
    Array<PrefabOverrideEntryRef> carried;
    // 주소마다 층 표지다(set.addresses와 길이가 같다): 빈 Guid는 본문 층(variant면 모든 주소),
    // 그 밖은 중첩 층 경로 머리 NodeGuid다. 추가 주소는 부모 주소의 층이고 최상위 추가 노드는 본문
    // 층이다. 추가 주소 칸이 빈 Guid가 아니면 그 추가 노드는 중첩 층으로 가 노드 Entity가 바뀐다
    // (늘 부모가 있는 비Actor라 SoftEntityId 참조 — 소유 Actor·이름 — 는 그대로다,
    // Docs/Design/Prefab/19-Pf7c2Apply.ko.md PF7c2c2).
    Array<Guid> layers;
    // 주소마다 원형 경로 번호다(PrefabArchetype::Paths() 번호 — 추가 주소 0, 원형에 없는 주소
    // PrefabIssueNoPath). 진단 path 칸에 쓴다.
    Array<uint32> paths;
    // 항목 → 추가 항목 참조다((from, added) 순, 겹침 없음).
    Array<PrefabApplyLink> links;
    // 수집이 기록하지 못한 상태 진단이다(PrefabOverridePathInvalid — Event 바인딩 차이·root 바꿈·
    // 앵커 없이 뗀 root·추가 루트를 인스턴스 노드에 붙임·쓰지 못한 명시 단위). 그 상태는 S에 없어
    // 올라가지 않는다. 코드는 수집 코드 그대로다.
    Array<PrefabOverrideIssue> skippedStates;
    bool variant = false;
    // 추적 항목의 지역 instanceGuid·원형 에셋·해석 revision이다(적용 때 연 저장물과 대조한다).
    Guid instanceGuid;
    AssetId asset{};
    ContentHash resolvedRevision{};
};

// 추적 인스턴스 instance의 S를 모으고 분류해 out에 담는다(16.29.10절). 부착 인스턴스도 받는다
// (CapturePrefabPlacement와 달리 추적 항목에서 CollectPrefabOverrides를 직접 부른다 — spawned·
// carried는 추적 항목 overrides·unapplied). issues는 수집 진단을 끝에 붙인다(null이면 수집이
// 로그로 남긴다). failure는 수집의 failure다.
//
// 분류(16.29.10절 표): 값 항목은 Carried(옮김), InstanceScope(최상위 필드 EditScope = Instance),
// Placement(빈 경로 원형 최상위 root의 relativeTransform·attachParent), External(SoftEntityId가 S
// 주소 Entity 어디에도 없음), CrossLayer(variant가 아닐 때 — 참조 대상 주소의 층이 다름, 본문
// 층 → 중첩 층은 IsPrefabCrossReferenceSlot이 거짓인 자리만, 걸을 수 없는 자리가 있음) 순으로
// 앞이 이긴다. key 항목은 Carried·InstanceScope, 추가 항목은 Carried·External·CrossLayer(record
// 기준, owner는 그 추가 노드), 삭제 항목은 늘 Applicable이다.
//
// 사용 예(편집기 — Apply 목록):
//   PrefabApplyPlanInput input;
//   input.capture = filled;   // 편집 세션 fill
//   input.variant = !asset.base.IsNull();
//   PrefabApplyPlan plan(allocator);
//   if (auto planned = PlanPrefabApply(prefabs, id, input, plan, &issues); !planned) {
//       return planned;
//   }
//
// 오류: 추적하지 않은 id Unsupported, 낡은 id StaleHandle, CollectPrefabOverrides의 오류, 수집
// 번호 대응에 없는 살아 있는 항목 주소 InvalidArgument(Error 로그 — 계약 위반), 참조 걷기 오류
// (손상 CorruptData·TypeMismatch 등), 할당 실패.
ROCKS_PREFABEDITOR_API Result<void> PlanPrefabApply(PrefabWorld& prefabs, PrefabInstanceId instance,
                                                    const PrefabApplyPlanInput& input,
                                                    PrefabApplyPlan& out,
                                                    Array<PrefabOverrideIssue>* issues = nullptr,
                                                    AssetDiagnostic* failure = nullptr) noexcept;

// 고른 항목 selected를 닫아 closed에 (종류, 위치) 순으로 겹침 없이 담는다(16.28.2절·16.29.1절 F1
// — 데이터만 본다). selected가 비면 Applicable 항목 전부를 고른 것으로 본다.
//
// 닫힘(고정점까지): 추가 항목은 조상·자손 추가 항목과 그 추가 주소를 주소로 둔 값·key 항목을, 값·
// key 항목은 그 주소의 추가 항목을, 모든 항목은 plan.links의 대상 추가 항목을 끌어온다. 층 머리가
// 추가 중첩 G(NestedInstance 추가 항목 NodeGuid)인 항목은 삭제 항목까지 G 추가 항목을
// 끈다(18-Pf7c1Plan 16.29.11절). 그 밖에 삭제 항목은 혼자다. 직접 고른 비올림 항목은 빼고 issues에
// {PrefabApplySkipped, 종류, 위치, 노드}를 낸다 (Info). 닫힘이 끌어온 비올림 항목이 있으면 실패다.
//
// 사용 예:
//   Array<PrefabOverrideEntryRef> closed(allocator);
//   if (auto closedOk = ClosePrefabApplySelection(plan, picked.View(), closed, &issues);
//       !closedOk) { /* issues의 PrefabApplySkipped가 끌려온 항목이다 */ }
//
// 오류: 종류 표 범위 밖 위치 InvalidArgument(Error 로그), 끌어온 비올림 항목 InvalidArgument(Error
// 로그와 그 항목마다 PrefabApplySkipped 진단), plan 표 길이가 set과 다름 InvalidArgument, 할당
// 실패. 실패하면 closed는 빈다(그때까지 낸 진단은 남는다).
ROCKS_PREFABEDITOR_API Result<void>
ClosePrefabApplySelection(const PrefabApplyPlan& plan, Span<const PrefabOverrideEntryRef> selected,
                          Array<PrefabOverrideEntryRef>& closed,
                          Array<PrefabOverrideIssue>* issues = nullptr) noexcept;

} // namespace rocks
