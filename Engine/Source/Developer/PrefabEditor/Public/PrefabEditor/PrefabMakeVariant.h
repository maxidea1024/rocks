#pragma once

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <PrefabEditor/PrefabApply.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <PrefabEditor/PrefabRebase.h>

// Make variant다(Docs/Design/Prefab/21-Pf7dMakeVariant.ko.md 16.30절 — Unity "Create Prefab
// Variant", PrefabUtility.SaveAsPrefabAssetAndConnect). 인스턴스 I의 override를 새 prefab V(base =
// I의 prefab P)에 옮겨 저장하고, I를 V 인스턴스로 다시 spawn한다. I에는 V로 옮길 수 없는 항목
// (EditScope = Instance 값·root 배치·고아·레벨 밖 참조와 그것에 묶인 항목)만 남는다.
//
// 스레드: 편집기 게임 스레드(두 World·EditorPackageSet 소유 스레드) 전용이다. Tick·hook 안에서
// 부르지 않는다(Settle이 Busy로 거부한다).
namespace rocks {

// Make variant 입력이다. 포인터·Span은 MakePrefabVariant가 돌아올 때까지 살아 있어야 한다.
struct PrefabMakeVariantInput {
    // I가 사는 편집 World의 배치 서비스다.
    PrefabLevelPlacements* source = nullptr;
    // source의 편집기 sync다(I가 레벨 배치 인스턴스면 필수 — 그 fill로 I 상태를 모은다).
    PrefabPlacementSync* sync = nullptr;
    // 원 World에 열린 편집 세션이다(I가 세션 중첩 인스턴스인지 판정, 열린 편집기 판정, 형이 바뀐
    // 값 수 — 16.41.5절 J2이므로 전부 준다).
    Span<PrefabEditSession* const> sessions{};
    // 세션 인스턴스의 fill이다(없으면 세션 guids만 — RebasePrefabWorldInstances와 같다).
    PrefabSessionInputs sessionInputs;
    // 바꿀 인스턴스 I다(레벨 배치 인스턴스 또는 세션 Nested() 원소 — 세션 Variant()는 거부).
    PrefabInstanceId instance;
    // 새 variant V다. 편집기가 set.Create(path, PrefabAsset, V)로 만든 빈 prefab이어야 한다(다른
    // prefab을 덮지 않는다).
    AssetId variant{};
    // 편집기가 연 prefab 편집기의 에셋이다(V가 있으면 거부).
    Span<const AssetId> openAssets{};
    // 적용 전용 편집 World의 배치 서비스와 그 Level이다(source와 다른 World — 동안만 쓰고 끝에
    // 비운다).
    PrefabLevelPlacements* scratch = nullptr;
    ObjectHandle scratchLevel;
    // V 패키지를 여는 편집기 패키지 집합과 쥔 에셋 DB 잠금이다.
    EditorPackageSet* set = nullptr;
    const AssetDatabaseLock* lock = nullptr;
    // I의 명시 override 표지다(null 가능 — fill이 주는 표지와 같은 객체여야 한다. 옮긴 항목의
    // 표지를 지운다).
    PrefabExplicitOverrides* explicitOverrides = nullptr;
    // 다시 spawn 선택이다(before면 rebased.before가 undo 입력. respawnOnly는 늘 참으로 본다).
    PrefabRebaseOptions rebase;
    // 원 World에 연 레벨들의 RetypedField 보고 수 합이다(LevelOpenResult::retypedFields — I가 세션
    // 원소여도 같은 World의 레벨 수를 준다, 레벨이 없으면 0). sessions 각각의 RetypedFields()와
    // 더해 0이 아니면 아무것도 바꾸기 전에 Unsupported·NewerVersion으로 거부한다(Docs/Design/Prefab
    // 16.41.5절 PF7h2).
    uint32 sourceRetypedFields = 0;
};

// Make variant 결과다. 실패해도 그때까지의 결과를 담는다.
struct PrefabMakeVariantResult {
    explicit PrefabMakeVariantResult(Allocator& allocator) noexcept
        : issues(allocator), rebased(allocator) {
    }

    // V 저장 결과다(asset = V — written이면 편집기가 previousRevision으로 undo를 등록한다).
    PrefabApplySave save;
    // V로 옮긴 항목 수와 I에 남긴 항목 수다(값·key·추가·삭제 항목 합 — moved + kept = S 항목 수).
    uint32 moved = 0;
    uint32 kept = 0;
    // 분류·고르기(닫힘이 붙잡은 항목의 PrefabApplySkipped)·나누기·열기 진단이다.
    Array<PrefabOverrideIssue> issues;
    // I를 V로 다시 spawn한 결과다(rebased.before가 undo 입력 — 옛 원형과 S).
    PrefabRebaseResult rebased;
    // 끝난 뒤 I의 id다(다시 spawn 전 실패면 instance, 잃었으면 무효).
    PrefabInstanceId current;
};

// input.instance(I)를 새 variant input.variant(V)의 인스턴스로 바꾼다(16.30.3절). 순서:
//   1. 입력 검사(필수 칸, scratch ≠ source, 세 쪽 같은 Name pool, 두 World 편집 World·편집기 구성,
//      sync가 source의 것, null 세션 없음, I 추적, 레벨 인스턴스면 sync 있음·세션 원소면 Nested(),
//      원 World가 형이 바뀐 값을 읽었으면 거부(16.41.5절 PF7h2), V 0 아님·V ≠ I의 prefab P)
//   2. V 열린 편집기 거부
//   3. V가 빈 prefab인지(패키지를 열 수 있으면 연다)
//   4. 낡은 I 거부(전파 키 판정 — 먼저 전파)
//   5. fill(레벨은 sync, 세션은 sessionInputs)과 plan(S를 V 층 하나로 분류 — PlanPrefabApply
//      variant 참)
//   6. ClosePrefabVariantSelection → SplitPrefabApplyLayers(옮길 항목이 없어도 빈 층)
//   7. V 저장: 적용 World에 V를 P의 새 variant로 apply 입력과 열어(PrefabEditOpenInput::
//      variantBase) SavePrefab, 닫기
//   8. 저장이 메모리를 바꿨으면(written) 다시 모은 S가 plan과 같은지 보고 I를 V로 다시 spawn(옮긴
//      추가 노드·추가 중첩은 흡수돼 Entity가 같다 — 다음 기록은 S, 다음 Capture가 남는 항목으로
//      줄인다)
//   9. 저장이 메모리를 바꾸고 I가 V로 다시 spawn됐으면 옮긴 항목의 명시 표지 지우기
// 7이 메모리를 바꾸기 전에 실패하면 V·I는 그대로다. out과 failure는 들어올 때 비운다.
//
// undo: I 먼저 RespawnPrefabPlacementInstance(레벨)·RespawnPrefabEditInstance(세션)로
// rebased.before를 되돌리고, 그 뒤 V 패키지를 save.previousRevision으로 되돌린다.
//
// 사용 예(편집기 — "Create Prefab Variant"):
//   auto created = set.Create(path, GeneratedType<PrefabAsset>::Id(), variantId, &diagnostic);
//   PrefabMakeVariantInput make;
//   make.source = placements; make.sync = sync; make.sessions = sessions;
//   make.instance = id; make.variant = variantId; make.openAssets = openEditors;
//   make.scratch = scratchPlacements; make.scratchLevel = scratchLevel;
//   make.set = &set; make.lock = &lock; make.explicitOverrides = &marks;
//   make.rebase.before = true;
//   PrefabMakeVariantResult result(allocator);
//   auto made = MakePrefabVariant(allocator, make, result, &diagnostic);
//
// 오류(돌려준 오류 — failure 진단): 입력 검사 InvalidArgument(Error 로그), I 추적 항목 없음
// StaleHandle, 원 World가 형이 바뀐 값을 읽음 Unsupported·NewerVersion(Error 로그), V 열린 편집기
// Unsupported(Error 로그), V 패키지 열기 오류, V 대표 객체가 PrefabAsset 아님 TypeMismatch·빈
// prefab 아님 InvalidArgument(Error 로그), 낡은 I InvalidArgument(Error 로그)·키 판정 공급 오류,
// fill 오류, 표지가 fill의 것과 다름 InvalidArgument(Error 로그),
// PlanPrefabApply·ClosePrefabVariantSelection·SplitPrefabApplyLayers의 오류,
// OpenPrefabAssetForEditing·SavePrefab의 오류, 다시 모은 S가 plan과 다름 InvalidArgument(Error 로그
// — V는 남고 save.written이 참, rebased.rebased가 거짓이다. V 패키지를 save.previousRevision으로
// 되돌리는 것은 편집기 몫), 다시 spawn 오류(RebasePrefabInstance와 같은 규칙 — 되돌림·잃음), 할당
// 실패. 메모리를 바꾼 저장의 디스크 실패면 그 저장 오류(다시 spawn은 했다), 없으면 다시 spawn 오류,
// 없으면 세션 닫기 오류다.
ROCKS_PREFABEDITOR_API Result<void> MakePrefabVariant(Allocator& allocator,
                                                      const PrefabMakeVariantInput& input,
                                                      PrefabMakeVariantResult& out,
                                                      AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
