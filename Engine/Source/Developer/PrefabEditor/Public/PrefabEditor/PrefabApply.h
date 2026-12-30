#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <PrefabEditor/PrefabApplyPlan.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabRebase.h>

// Apply to source 마무리다(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.28.8절, 19-Pf7c2Apply.ko.md
// 16.29.12절 PF7c2c — UE 5.8 FKismetEditorUtilities::ApplyInstanceChangesToBlueprint 대응, Unity
// PrefabUtility.ApplyObjectOverride). 인스턴스 I에서 고른 항목을 원형 P 또는 안쪽 목표 T(I가 쓰는
// 중첩·기준 prefab — 20-Pf7c3Inner.ko.md 16.29.13절, Unity "Apply to Prefab 'X'")에 올린다: 적용
// 전용 편집 World에 T와 그 값을 덮던 사이 층을 apply 입력으로 열어 안쪽부터 저장하고, 원 World의
// 인스턴스를 새 원형으로 전파한 뒤 올린 항목의 명시 표지를 지운다.
//
// 스레드: 편집기 게임 스레드(두 World·EditorPackageSet 소유 스레드) 전용이다. Tick·hook 안에서
// 부르지 않는다(Settle이 Busy로 거부한다).
namespace rocks {

// Apply 입력이다. 포인터·Span은 ApplyPrefabInstance가 돌아올 때까지 살아 있어야 한다.
struct PrefabApplyInput {
    // I가 사는 편집 World의 배치 서비스다(전파 대상 World).
    PrefabLevelPlacements* source = nullptr;
    // 원 World의 편집기 sync다(null 가능 — null이면 레벨 인스턴스는 전파하지 않으므로 I는 sessions
    // 원소여야 한다).
    PrefabPlacementSync* sync = nullptr;
    // 원 World에 열린 편집 세션이다(전파 대상이고, 그 Asset()은 열린 편집기다 — 16.29.3절 S2. 그
    // RetypedFields()도 센다 — 16.41.5절 J2).
    Span<PrefabEditSession* const> sessions{};
    // 전파의 세션 입력 콜백이다(RebasePrefabWorldInstances와 같다).
    PrefabSessionInputs sessionInputs;
    // 올릴 인스턴스 I다(원 World의 추적 인스턴스).
    PrefabInstanceId instance;
    // plan을 만든 준비 입력이다(다시 모아 plan과 대조한다 — 16.29.2절 R2).
    const PrefabApplyPlanInput* prepare = nullptr;
    // PlanPrefabApply 결과다(편집기가 목록으로 보여 준 것).
    const PrefabApplyPlan* plan = nullptr;
    // 사용자가 고른 항목이다(비면 Applicable 항목 전부 — ClosePrefabApplySelection).
    Span<const PrefabOverrideEntryRef> selection{};
    // 편집기가 연 prefab 편집기의 에셋이다(저장할 prefab이 있으면 거부 — 16.29.1절 F6).
    Span<const AssetId> openAssets{};
    // 적용 전용 편집 World의 배치 서비스와 그 Level이다(source와 다른 World — Apply 동안만 쓰고
    // 끝에 비운다).
    PrefabLevelPlacements* scratch = nullptr;
    ObjectHandle scratchLevel;
    // 저장할 prefab 패키지를 여는 편집기 패키지 집합과 쥔 에셋 DB 잠금이다(SavePrefab).
    EditorPackageSet* set = nullptr;
    const AssetDatabaseLock* lock = nullptr;
    // I의 명시 override 표지다(null 가능 — 올린 항목의 표지를 지운다).
    PrefabExplicitOverrides* explicitOverrides = nullptr;
    // 전파 선택이다(before면 전파 결과마다 undo 입력).
    PrefabRebaseOptions rebase;
    // 원 World에 연 레벨들의 RetypedField 보고 수 합이다(LevelOpenResult::retypedFields — I가 세션
    // 원소여도 같은 World의 레벨 수를 준다, 레벨이 없으면 0). sessions 각각의 RetypedFields()와
    // 더해 0이 아니면 아무것도 바꾸기 전에 Unsupported·NewerVersion으로 거부한다(Docs/Design/Prefab
    // 16.41.5절 PF7h2 — 클래스 기본값으로 되돌린 값을 다른 asset에 굳히지 않는다).
    uint32 sourceRetypedFields = 0;
};

// 저장 하나의 결과다(목표 T 또는 사이 층 X — 16.29.13절 저장·전파·표지).
struct PrefabApplySave {
    // 저장한 prefab이다.
    AssetId asset{};
    // 디스크까지 저장했는지다.
    bool saved = false;
    // 메모리의 prefab이 바뀌었는지다(saved이거나, 칸 쓰기 뒤 디스크 저장이 실패함 — SavePrefab
    // 규칙). 참이면 undo 재료(previousRevision)를 등록해야 한다.
    bool written = false;
    // 저장 결과다(saved일 때만 뜻이 있다).
    PrefabSaveResult save;
    // 저장 전 contentRevision이다(undo 재료 — 패키지 undo는 편집기가 맡는다).
    ContentHash previousRevision{};
    // 저장 전 revision 읽기·열기·저장 오류다(없으면 None).
    ErrorCode error = ErrorCode::None;
};

// Apply 결과다. 실패해도 그때까지의 결과를 담는다(저장 뒤 전파 실패 — 저장은 되돌리지 않는다).
struct PrefabApplyResult {
    explicit PrefabApplyResult(Allocator& allocator) noexcept
        : saves(allocator), issues(allocator), rebased(allocator) {
    }

    // 저장마다 결과다(저장 순서 — T가 먼저, 그 뒤 뿌리 쪽 사이 층. 첫 실패 원소에서 끝난다).
    Array<PrefabApplySave> saves;
    // 계획한 저장이 모두 디스크까지 끝났는지다.
    bool saved = false;
    // 메모리가 바뀐 저장이 하나라도 있는지다. 참이면 전파를 했다.
    bool written = false;
    // 고르기·나누기·미리 빼기·열기 진단이다(PrefabApplySkipped·병합·빼기·spawn·놓기 진단).
    Array<PrefabOverrideIssue> issues;
    // 원 World 전파 결과다(RebasePrefabWorldInstances 대상 순).
    Array<PrefabRebaseResult> rebased;
    // 전파 뒤 I의 id다(전파 전 실패면 instance, I를 잃었으면 무효).
    PrefabInstanceId current;
};

// input.instance(I)의 고른 항목을 목표 T에 올린다(16.29.12절 PF7c2c, 16.29.13절 안쪽 목표). plan이
// P 기준(target 0)이면 T = P(plan.asset)이고, 목표 기준 plan이면 T =
// plan.targets[target].asset이다. 순서:
//   1. 입력 검사(필수 칸, scratch ≠ source, 두 World가 편집 World·편집기 구성, 같은 Name pool,
//      sync가 source의 것, null 세션 없음, explicitOverrides가 prepare의 표지와 같은 객체, I가 전파
//      대상 — 전파가 아무것도 하지 않고 거부할 입력을 저장 전에 막는다, 원 World가 형이 바뀐
//      값을 읽었으면 거부 — 16.41.5절 PF7h2)
//   2. T 열린 편집기 거부(openAssets·sessions의 Asset())
//   3. 같은 준비 입력으로 다시 모아 plan과 대조(정체·목표 표·기준 목표·HashPrefabOverrideSet) — 그
//      뒤는 다시 모은 plan을 쓴다
//   4. 고르기 닫기·층 나누기(닫힌 목록이 비면 아무것도 하지 않고 성공 — Info 로그). 목표 기준
//      plan이면 source 공급의 T 평범한 원형으로 나눈다
//   5. 사이 층 미리 빼기(T에서 P까지 길의 걸음 부모 X마다 O' = Subtract(O, D) —
//      InstanceAdded 걸음과 O' = O인 X는 저장하지 않는다)
//   6. 바뀌는 사이 층 열린 편집기 거부
//   7. 표지 열쇠(목표 기준 plan이면 같은 준비 입력의 P 기준 plan으로 origins를 따라 옮긴다)
//   8. 안쪽부터 저장(T → … → P): 저장마다 저장 전 contentRevision, 적용 World에 apply 입력으로
//      열기(실패 정리는 열기 몫 — Apply는 Settle만), Settle 뒤 SavePrefab, 세션 닫기(세션 Actor·
//      중첩·variant 인스턴스 파괴 요청, Settle). 첫 실패(읽기·열기·저장 — 디스크 실패
//      포함·닫기)에서 멈춘다
//   9. 메모리가 바뀐 저장이 있으면(written) 원 World RebasePrefabWorldInstances 한 번
//   10. 계획한 저장이 모두 written이고 I가 새 원형으로 갱신됐으면 올린 항목의 명시 표지 지우기(값:
//       단위와 그 아래, key: 최상위 key, 추가·삭제 노드: 노드 통째 — 열쇠는 P 기준 plan 주소)
// 첫 저장이 메모리를 바꾸기 전에 실패하면 모든 prefab·I는 그대로다. 안쪽 저장 뒤 바깥 저장이
// 실패하면(부분 성공) 바뀐 prefab은 남기고 전파한 뒤 표지는 그대로 둔다(남은 사이 층이 아직 값을
// 가린다). 전파는 source World만 한다(다른 열린 편집 World는 편집기가 World마다
// RebasePrefabWorldInstances — P7-D5). out과 failure는 들어올 때 비운다.
//
// 계약: prepare.capture.guids는 같은 handle에 늘 같은 NodeGuid를 준다(세션 표·sync 표처럼 기억한다
// — 매번 새로 발급하면 다시 모은 S가 plan과 달라 늘 거부된다). prepare.capture.addedRoots는 plan과
// Apply 사이에 같은 Actor다. 전파 Capture에 표지를 주는 sync fill·세션 fill도 explicitOverrides와
// 같은 객체를 준다(다르면 전파는 다른 표지로 모으고 Apply는 이 표지를 지운다). sessions에 원
// World의 열린 세션을 모두 준다(빠진 세션의 인스턴스는 레벨 인스턴스로 전파된다). 목표 기준 plan을
// 쓰면 scratch의 원형 공급은 set과 같은 패키지 집합 메모리를 읽는다(안쪽 저장 뒤 사이 층 열기가 새
// 안쪽 원형으로 spawn하는 전제).
//
// 사용 예(편집기 — "Apply to Prefab 'N'"):
//   PrefabApplyInput apply;
//   apply.source = placements; apply.sync = sync; apply.sessions = sessions;
//   apply.instance = id; apply.prepare = &prepareN; apply.plan = &planN;
//   apply.selection = picked; apply.openAssets = openEditors;
//   apply.scratch = scratchPlacements; apply.scratchLevel = scratchLevel;
//   apply.set = &set; apply.lock = &lock; apply.explicitOverrides = &marks;
//   apply.rebase.before = true;
//   PrefabApplyResult result(allocator);
//   auto applied = ApplyPrefabInstance(allocator, apply, result, &diagnostic);
//   for (const PrefabApplySave& save : result.saves) {
//       if (save.written) { /* undo에 save.asset의 save.previousRevision 등록 */ }
//   }
//
// 오류(돌려준 오류 — failure 진단): 입력 검사 InvalidArgument(Error 로그), 원 World가 형이 바뀐
// 값을 읽음 Unsupported·NewerVersion(Error 로그), 열린 편집기 Unsupported(Error 로그),
// PlanPrefabApply의 오류, 다시 모은 결과가 plan과 다름 InvalidArgument(Error 로그), I 추적 항목
// 없음 StaleHandle, T 원형 공급 오류(Error 로그),
// ClosePrefabApplySelection·SplitPrefabApplyLayers의 오류, 미리 빼기 오류(사이 층 읽기·공급·
// 저장물이 목표 표와 다름 InvalidArgument·SubtractPrefabOverrideSet의 오류), 패키지 열기 오류,
// OpenPrefabAssetForEditing·SavePrefab의 오류, 할당 실패. 메모리를 바꾼 저장이 있으면 첫 저장
// 실패 오류(디스크 실패·바깥 층 실패), 없으면 전파의 첫 실패 오류, 없으면 세션 닫기(파괴·Settle)
// 오류다. 닫기가 실패하면 적용 World에 편집 Actor가 남아 다음 Apply가 AlreadyExists로 막힌다(Error
// 로그).
ROCKS_PREFABEDITOR_API Result<void>
ApplyPrefabInstance(Allocator& allocator, const PrefabApplyInput& input, PrefabApplyResult& out,
                    AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
