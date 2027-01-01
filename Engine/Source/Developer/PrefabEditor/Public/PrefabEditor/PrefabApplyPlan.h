#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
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

// 목표 표에서 부모 목표에서 자식 목표로 가는 걸음이다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md
// 16.29.13절 목표 표).
enum class PrefabApplyTargetStep : uint8 {
    // 0번 목표 — I의 prefab P(빈 접두)다.
    Root,
    // variant 부모의 기준 prefab이다(접두 그대로 — 사이 층은 부모의 V).
    Base,
    // 비variant 부모의 저장 중첩 h의 prefab이다(접두 + [h] — 사이 층은 부모의 nested[h]).
    Nested,
    // variant 부모의 V가 더한 추가 중첩 h의 prefab이다(접두 + [h] — 사이 층은 부모의 V).
    VariantAdded,
    // I가 더한 추가 중첩 h의 prefab이다(부모는 P — 사이 층이 없다).
    InstanceAdded
};

// Apply 목표 하나다(I가 쓰는 층 원형 — 16.29.13절).
struct PrefabApplyTarget {
    explicit PrefabApplyTarget(Allocator& allocator) noexcept : prefix(allocator) {
    }

    // 목표 prefab과 plan을 만들 때의 해석 revision이다.
    AssetId asset{};
    ContentHash revision{};
    // I 주소 체계에서 이 목표 뿌리까지의 경로 접두다(중첩 NodeGuid 사슬).
    Array<Guid> prefix;
    // 부모 목표 번호다(0번 목표는 0).
    uint32 parent = 0;
    PrefabApplyTargetStep step = PrefabApplyTargetStep::Root;
    // 목표 prefab이 variant인지다.
    bool variant = false;
};

// 준비 입력이다.
struct PrefabApplyPlanInput {
    // 편집 세션 fill이 채운 수집 입력이다(addedRoots·guids·명시 열쇠 — CapturePrefabPlacement와
    // 같다, numbers·frameMismatches 출력 칸은 쓰지 않는다).
    PrefabPlacementCaptureInput capture;
    // S를 variant 층 하나로 분류하는지다. Apply는 인스턴스 prefab P가 variant(기준 있는
    // prefab)인지로 준다(편집기가 P 저장물의 base로 정한다). variant면 층이 하나라 CrossLayer가
    // 없다. archetypes가 있으면 P 원형 VariantBase와 같아야 한다(다르면 InvalidArgument). Make
    // variant는 P가 무엇이든 참으로 주고 archetypes를 주지 않는다(새 V는 P 주소 체계의 층 하나다 —
    // Docs/Design/Prefab/ 21-Pf7dMakeVariant.ko.md 16.30.1절 D1).
    bool variant = false;
    // 목표 표를 만들 원형 공급이다(편집기는 늘 준다 — null이면 목표 표는 P 하나이고 target은 0만
    // 받는다). PlanPrefabApply가 돌아올 때까지 살아 있어야 한다.
    const PrefabPlacementArchetypes* archetypes = nullptr;
    // 0이 아니면 결과 plan은 목표 표의 그 목표 기준이다(16.29.13절 목표 기준 plan).
    uint32 target = 0;
};

// 준비 결과다. 실패하면 모든 칸이 빈다.
struct PrefabApplyPlan {
    explicit PrefabApplyPlan(Allocator& allocator) noexcept
        : set(allocator), values(allocator), keys(allocator), added(allocator), removed(allocator),
          carried(allocator), layers(allocator), paths(allocator), links(allocator),
          skippedStates(allocator), targets(allocator), valueTargets(allocator),
          keyTargets(allocator), addedTargets(allocator), removedTargets(allocator),
          valueOrigins(allocator), keyOrigins(allocator), addedOrigins(allocator),
          removedOrigins(allocator) {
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
    // 목표 표다(0번은 P — 너비 우선, 같은 부모 아래 (접두, asset) 순, 어느 항목이든 닿는 목표와 그
    // 조상만). 목표 기준 plan도 P 기준 표를 그대로 지닌다.
    Array<PrefabApplyTarget> targets;
    // 이 plan의 기준 목표 번호다(0이면 P 기준). 0이 아니면 set·분류·layers·paths·links는 그 목표
    // 주소 체계이고 variant는 그 목표가 variant인지다.
    uint32 target = 0;
    // 항목마다 닿는 가장 안쪽 목표 번호다(set의 같은 이름 칸과 길이가 같다). 항목이 닿는 목표는 그
    // 번호와 그 조상이다.
    Array<uint32> valueTargets;
    Array<uint32> keyTargets;
    Array<uint32> addedTargets;
    Array<uint32> removedTargets;
    // 항목마다 P 기준 plan의 같은 종류 항목 번호다(목표 0이면 항등).
    Array<uint32> valueOrigins;
    Array<uint32> keyOrigins;
    Array<uint32> addedOrigins;
    Array<uint32> removedOrigins;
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
// 목표(16.29.13절): archetypes가 있으면 목표 표와 항목마다 닿는 목표를 낸다. input.target이 k(0
// 아님)면 I가 지금 원형과 같은지(전파 키 판정) 본 뒤, 목표 k에 닿는 항목만 남겨 접두를 벗기고
// SoftEntityId를 목표 frame으로 옮겨 목표 원형 기준으로 다시 분류한다(옮긴 항목은 없다, origins가
// P 기준 번호다). archetypes가 있으면 target 0 plan도 목표 표를 만들려고 I가 쓰는 모든 층
// prefab을 공급에서 푼다 — 그 가운데 하나만 풀지 못해도 실패한다(archetypes 없는 P 기준 plan은
// 지금 원형 공급을 보지 않는다). 수집 진단(issues의 위치)은 목표와 상관없이 P 기준 plan 번호다 —
// 목표 plan 번호로 보려면 origins로 옮긴다.
//
// 오류: 추적하지 않은 id Unsupported, 낡은 id StaleHandle, CollectPrefabOverrides의 오류,
// 인스턴스의 객체에 native 편집 데이터(지형, 칠한 식생)가 있음 Unsupported·PrefabUnsaveableNode,
// 수집 번호 대응에 없는 살아 있는 항목 주소 InvalidArgument(Error 로그 — 계약 위반), 참조 걷기 오류
// (손상 CorruptData·TypeMismatch 등), 원형 공급 오류(Error 로그), input.variant가 P 원형과 다름·
// archetypes 없이 target이 0 아님·target이 목표 표 밖·target 0 아님인데 I가 낡음 InvalidArgument
// (Error 로그), 목표 집합의 참조 번호를 믿고 다시 쓸 수 없음 InvalidArgument(Error 로그 —
// PrefabOverrideNeedsReview 진단), 할당 실패.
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

// Make variant가 새 variant로 옮길 항목을 moved에 (종류, 위치) 순으로 담는다(Docs/Design/Prefab/
// 21-Pf7dMakeVariant.ko.md 16.30.1절 D2 — 데이터만 본다). 옮길 항목은 Applicable 항목 가운데
// ClosePrefabApplySelection의 닫힘이 비올림 항목을 끌지 않는 가장 큰 닫힌 집합이다. 계산은 반대
// 방향 고정점이다: 비올림 항목에서 시작해, 남는 항목을 끄는 항목을 남긴다(추가 조상·자손과 값·key
// ↔ 그 추가 노드는 양방향, 남는 추가 중첩 G의 층 항목, 남는 추가 항목을 가리키는 링크 from). 닫힘이
// 붙잡은 Applicable 항목마다 issues에 {PrefabApplySkipped, 종류, 위치, 노드}(Info)를 낸다.
// 비올림 항목은 진단하지 않는다(분류 표가 까닭이다). plan은 variant 분류(input.variant 참)를
// 기대한다 — 비variant 분류의 CrossLayer 항목은 남는다.
//
// 사용 예:
//   Array<PrefabOverrideEntryRef> moved(allocator);
//   if (auto ok = ClosePrefabVariantSelection(plan, moved, &issues); !ok) { return ok; }
//
// 오류: plan 표 길이가 set과 다름 InvalidArgument(Error 로그), 할당 실패. 실패하면 moved는 빈다.
ROCKS_PREFABEDITOR_API Result<void>
ClosePrefabVariantSelection(const PrefabApplyPlan& plan, Array<PrefabOverrideEntryRef>& moved,
                            Array<PrefabOverrideIssue>* issues = nullptr) noexcept;

// P 기준 plan base 번호로 고른 항목 fromBase를 목표 기준 plan target 번호로 옮겨 out에 (종류, 위치)
// 순으로 담는다(16.29.13절 고른 항목 옮기기 — 데이터만 본다). target에 없는 항목은 빼고 issues에
// {PrefabApplySkipped, 종류, 위치, 노드}(Info — 위치·노드는 base 기준)를 낸다. 겹친 항목은 한
// 번이다.
//
// 사용 예(편집기 — "Apply to Prefab 'N'"):
//   Array<PrefabOverrideEntryRef> picked(allocator);
//   if (auto ok = TranslatePrefabApplySelection(planP, planN, selected, picked, &issues); !ok) {
//       return ok;
//   }
//
// 오류: base가 P 기준 plan(target 0)이 아니거나 target이 base의 목표 plan이 아님(target 0·표 밖,
// instanceGuid·asset·목표 표 내용 다름, origins 길이가 set과 다르거나 오름차순·base 표 안이 아님)·
// base 종류 표 범위 밖 위치·집합 종류가 아님 InvalidArgument(Error 로그), 할당 실패. 실패하면
// out은 빈다.
ROCKS_PREFABEDITOR_API Result<void>
TranslatePrefabApplySelection(const PrefabApplyPlan& base, const PrefabApplyPlan& target,
                              Span<const PrefabOverrideEntryRef> fromBase,
                              Array<PrefabOverrideEntryRef>& out,
                              Array<PrefabOverrideIssue>* issues = nullptr) noexcept;

} // namespace rocks
