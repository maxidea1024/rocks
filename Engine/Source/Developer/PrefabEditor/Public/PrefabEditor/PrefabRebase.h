#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/EditObjects.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include <PrefabEditor/PrefabPlacementSync.h>

// 원형 저장 뒤 열린 편집 World의 추적 인스턴스를 새 원형으로 다시 spawn하는 전파다
// (Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.7·16.18절 PF7a2 — UE 5.8 Level Instance 커밋 뒤
// UpdateLevelInstanceFromWorldAsset이 모든 World의 같은 world asset 인스턴스를 강제로 다시 로드하는
// 자리). 지금 기록(Capture — 고아·검토 항목 포함)은 그대로 두고 원형만 갈아탄다: 새 원형 + 같은
// override = 전파 결과(3.7절). 해석 키(기준 키와 층마다 키)가 같으면 아무것도 하지 않는다. 옛·새
// 원형이 같은 노드 모양이고 인스턴스 상태가 기록에 다 담겼으면 바뀐 단위만 제자리로
// 쓴다(16-Pf7bInPlace 16.24절 PF7b — 객체 handle 그대로, UE 5.8
// FPropertyNode::PropagatePropertyChange와 같은 규칙).
//
// 사용 예(편집기 — prefab 저장 명령 뒤 레벨 배치 인스턴스 하나):
//   PrefabRebaseResult result(allocator);
//   PrefabRebaseOptions options;
//   options.before = true;   // undo 입력
//   if (auto rebased = RebasePrefabInstance(*sync, sessions, instance, options, result); !rebased)
//   {
//       // result.current는 살아 있는 id(되돌렸으면 옛 상태 그대로의 새 id, 잃었으면 무효)
//   }
//
// 스레드: 편집기 게임 스레드(World 소유 스레드) 전용이다. Tick·hook 안에서 부르지 않는다(Settle이
// Busy로 거부한다).
namespace rocks {

// 전파 계수다(시험·진단 — 부를 때 더한다).
struct PrefabRebaseStats {
    // 본문 행 훑기 수다(다시 spawn 대상이 있는 Level마다 한 번 — 16.7절, 제자리 갱신은 훑지
    // 않는다).
    uint32 bodyWalks = 0;
    // 새 원형으로 갱신한 인스턴스 수다(제자리 갱신과 다시 spawn을 함께 센다 — 전파는 새 원형,
    // RespawnPrefabPlacementInstance는 state로, 되돌리기도 센다).
    uint32 rebased = 0;
    // 그 가운데 제자리로 갱신한 수다(16.24절 PF7b — id·handle 그대로).
    uint32 inPlace = 0;
    // 오류로 끝난 인스턴스 수다(되돌림·잃음·해석 실패 포함).
    uint32 failed = 0;
    // 저장하지 않은 prefab 때문에 그대로 둔 인스턴스 수다(PrefabRebaseOptions::isHeld).
    uint32 held = 0;
};

// 전파 선택이다.
struct PrefabRebaseOptions {
    // 인스턴스마다 결과 상태의 진단을 PrefabRebaseResult::issues에 담는다(거짓이면 Warning 로그).
    bool issues = false;
    // 갱신한 인스턴스의 바꾸기 전 상태를 PrefabRebaseResult::before에 담는다(undo 입력 — 제자리
    // 갱신도 되돌리기는 다시 spawn이다).
    bool before = false;
    // 참이면 제자리 갱신 판정 없이 다시 spawn한다(편집기 "인스턴스 다시 불러오기" — UE 5.8
    // UpdateLevelInstanceFromWorldAsset의 강제 다시 로드, 16.24.5절). 거짓이면 같은 노드 모양·
    // 바뀐 값만이면 제자리, 아니면 다시 spawn이다(결정적 — 호출자가 고르지 않는다).
    bool respawnOnly = false;
    // 참이면 다시 spawn한 인스턴스의 옛 객체와 새 객체를 PrefabRebaseResult::replaced와 ended에
    // 담는다. undo 기록과 선택을 새 객체로 잇는 쪽이 쓴다.
    bool replaced = false;
    // prefab의 지금 내용을 아직 퍼뜨리면 안 되는지 답한다(null이면 모두 퍼뜨린다). 편집기는
    // 저장하지 않은 prefab에 참을 준다. 인스턴스의 새 원형을 만드는 prefab(자기, 기준, 중첩)
    // 가운데 하나라도 참이면 그 인스턴스는 그대로 두고 PrefabRebaseResult::held에 그 prefab을
    // 적는다. 오류가 아니다. state로 되돌리는 RespawnPrefabPlacementInstance는 묻지 않는다.
    //
    // 사용 예:
    //   options.isHeld = [](AssetId prefab, void* user) noexcept {
    //       return static_cast<Packages*>(user)->IsDirty(prefab);
    //   };
    //   options.heldUser = &packages;
    bool (*isHeld)(AssetId prefab, void* user) noexcept = nullptr;
    // isHeld에 그대로 넘긴다.
    void* heldUser = nullptr;
    // 있으면 계수를 더한다(null 가능).
    PrefabRebaseStats* stats = nullptr;
};

// 세션 인스턴스 입력 콜백이다(PrefabPlacementInputs의 세션 판 — 세션은 자기가 더한 최상위 Actor를
// 모른다, PF6e). RebasePrefabWorldInstances가 세션 인스턴스마다 guids = session.Guids()로 채운
// input을 넘긴다. 오류를 돌려주면 그 인스턴스의 오류다. 준 addedRoots Span은 fill이 돌아온 직후
// 복사하므로 fill 호출 동안만 살면 된다(인스턴스마다 같은 scratch를 다시 써도 된다). addedRoots는
// 인스턴스마다 겹치지 않아야 한다 — 같은 Actor를 두 인스턴스에 주면 그 둘이 InvalidArgument(Error
// 로그)이고 같은 Level의 나머지는 전파한다.
struct PrefabSessionInputs {
    Result<void> (*fill)(PrefabEditSession& session, PrefabInstanceId instance,
                         PrefabPlacementCaptureInput& input, void* user) noexcept = nullptr;
    // fill에 그대로 넘긴다.
    void* user = nullptr;
};

// 인스턴스 하나의 전파 결과다.
struct PrefabRebaseResult {
    explicit PrefabRebaseResult(Allocator& allocator) noexcept
        : before(allocator), issues(allocator), replaced(allocator), ended(allocator) {
    }

    // 부를 때의 id다.
    PrefabInstanceId old;
    // 지금 살아 있는 id다(키가 같거나 상태 불변 실패거나 제자리 갱신이면 old, 다시 spawn했으면 새
    // id, 되돌렸으면 되돌린 새 id, 잃었으면 무효).
    PrefabInstanceId current;
    // 그 인스턴스의 열쇠(PrefabInstanceRecord::key)와 Level이다. 잃은 뒤에도 남는다. 부를 때 이미
    // 없던 인스턴스면 빈다.
    Guid key;
    ObjectHandle level{};
    // 새 원형으로 갱신했는지다(제자리 또는 다시 spawn — 되돌렸거나 키가 같으면 거짓).
    bool rebased = false;
    // 제자리로 갱신했는지다(16.24절 — 참이면 rebased도 참이고 current == old, 객체 handle이
    // 그대로다).
    bool inPlace = false;
    // 이 인스턴스의 오류다(성공이면 None).
    ErrorCode error = ErrorCode::None;
    // options.before이고 갱신을 시도했으면 바꾸기 전 상태(지금 Capture와 옛 원형)다.
    PrefabInstanceEditState before;
    // options.issues면 결과 상태의 진단이다(제자리: Capture 진단, 다시 spawn 성공: 다음 spawn·다시
    // 잇기 진단, 되돌림: Capture·되돌림 spawn·다시 잇기 진단).
    Array<PrefabOverrideIssue> issues;
    // options.replaced이고 인스턴스를 부쉈으면 옛 객체와 새 객체의 짝이다. 되돌린 인스턴스도
    // 담는다(객체가 새것이다). 제자리로 고쳤으면 빈다. from과 to는 각각 겹치지 않는다.
    Array<ObjectReplacement> replaced;
    // options.replaced이고 인스턴스를 부쉈으면 짝이 없는 옛 객체다(원형에서 빠진 노드, 수집이 보지
    // 않는 실행 중 객체). 잃은 인스턴스는 모든 객체가 여기 든다.
    Array<ObjectHandle> ended;
    // options.isHeld가 막아 그대로 두었으면 막은 prefab이다(아니면 null). 그 prefab을 저장하거나
    // 되돌린 뒤 다시 부르면 이어서 맞춘다.
    AssetId held{};
};

// sync가 둔 배치 서비스 World의 레벨 배치 추적 인스턴스 instance 하나를 전파한다(16.7·16.18절):
// 검사 → Settle → 해석 키 비교(공급 resolve의 기준 키와 추적 항목 resolvedRevision, 지금 원형
// LayeredNested() 층마다 그 prefab 키) → 다르면 sync.FillCaptureInput으로 지금 기록 S를 Capture하고
// (PF7a1 — 고아·검토 항목을 옮긴다) S(baseRevision만 새 키)로 ResolvePrefabPlacement한 다음
// 제자리 갱신 판정(16.24.2절 C1–C4 — options.respawnOnly면 건너뜀)이 맞으면 (옛·새 원형 차이 − S)
// 단위만 새 원형 값으로 쓰고 추적 항목 원형을 바꾼다(id·handle 그대로, 중간 쓰기 실패면 쓴 단위를
// 옛 원형 값으로 되돌리고 Warning 뒤 다시 spawn). 아니면 원형으로 다시 spawn한다(본문 행 다시
// 잇기·실패면 S로 되돌림 — 세션 인스턴스와 같은 공용 부품). 제자리 쓰기는 경로 API라 변경 통지
// (CU5)가 나간다: 관찰자가 그 통지 안에서 이 인스턴스를 파괴·다시 spawn하거나 다른 단위를 바꾸는
// 것은 계약 위반이다(쓰기 뒤 항목이 사라졌으면 Error 로그와 StaleHandle).
// 파생 Entity ID가 같아 SoftEntityId·세이브 참조는 그대로 맞고, 본문의 강한·weak 객체 참조는 다시
// 잇는다. fill이 준 Actor(addedRoots)는 파괴되고 인스턴스 추가 노드가 된다(옛 handle 무효 — 표
// 갱신은 호출자). out은 들어올 때 비운다(old = current = instance). failure는 들어올 때 비운다.
//
// 오류(out.error와 같다 — failure 진단): 편집 World·Editor 구성 아님 Unsupported(Error 로그),
// Settle 오류, 추적 항목 없음 StaleHandle, sessions의 Variant()·Nested() 원소 InvalidArgument(Error
// 로그 — 세션 인스턴스는 RebasePrefabEditInstance), 해석 오류(공급 오류 그대로 — 지운
// prefab NotFound 등, ResolvePrefabPlacement의 오류, 게임 형태 공급의 lease Unsupported —
// 인스턴스는 그대로, Error 로그), fill·Capture·행 훑기 오류(상태 불변). 파괴 뒤는 공용 부품
// 규칙이다: 다음 spawn 실패는 S로 되돌린 뒤 그 오류(Entity 충돌 AlreadyExists 등 — current는 되돌린
// id), 파괴· Settle·되돌림 실패는 잃음(current 무효, Error 로그 — 레벨 인스턴스는 지금 기록을
// PrefabLevelPlacements::KeepPlacement로 보관해 저장이 지우지 않고 다시 시도가 펼친다, 16.22절).
ROCKS_PREFABEDITOR_API Result<void>
RebasePrefabInstance(PrefabPlacementSync& sync, Span<PrefabEditSession* const> sessions,
                     PrefabInstanceId instance, const PrefabRebaseOptions& options,
                     PrefabRebaseResult& out, AssetDiagnostic* failure = nullptr) noexcept;

// 세션 인스턴스(session의 Variant() 또는 Nested() 원소) 하나를 전파한다(16.7·16.20절): 레벨 판과
// 같은 길이고(키 먼저 → capture로 S → ResolvePrefabPlacement(S) — variant 편집 인스턴스의 추적 항목
// asset은 V의 기준 prefab이라 같은 해석이 V 기준 사슬을 다시 본다, 층 재료도 전부 다시 해석한다),
// 다른 점은 variant의 clearUnmatchedEntities와 세션 자리 갱신(Variant()·Nested()[k]가 새 id, 옛
// handle Forget)이다. capture는 세션 fill이다(guids는 세션 표 — 비면 InvalidArgument).
// RespawnPrefabEditInstance(PF6e3b)가 층 재료를 갈아타지 않는 것과 달리 명시적 전파다.
//
// 사용 예:
//   PrefabPlacementCaptureInput capture;
//   capture.guids = session.Guids();
//   auto rebased = RebasePrefabEditInstance(session, placements, session.Variant(), capture, {},
//                                           result);
//
// 오류: 세션 원소가 아니거나 guids가 빔 InvalidArgument(Error 로그), 그 밖은 RebasePrefabInstance와
// 같다(잃으면 세션 자리도 무효).
ROCKS_PREFABEDITOR_API Result<void>
RebasePrefabEditInstance(PrefabEditSession& session, PrefabLevelPlacements& placements,
                         PrefabInstanceId instance, const PrefabPlacementCaptureInput& capture,
                         const PrefabRebaseOptions& options, PrefabRebaseResult& out,
                         AssetDiagnostic* failure = nullptr) noexcept;

// placements World 하나의 모든 추적 인스턴스를 전파한다(16.7·16.20절 — 원형 저장 뒤 ST가 열린 편집
// World마다 부른다, P7-D5): sync가 있으면 Level마다 RetryFailedPrefabPlacements(실패는 Error 로그
// 뒤 계속) → 대상(sync가 있으면 Level 순서 열쇠 순 · 지역 instanceGuid 순 레벨 인스턴스 — 세션 원소
// 제외, 그다음 sessions 인자 순 · Variant → Nested 순 세션 인스턴스)마다 키 비교 → 바뀐 대상을
// Level마다 묶어 본문을 한 번 훑고 하나씩 다시 spawn한다. 한 인스턴스가 실패해도 나머지를 계속한다
// (전파는 멈추지 않는다 — 3.7절). out은 들어올 때 비우고 대상 순서대로 결과 하나씩이다. Level 순서
// 열쇠는 (레벨 에셋 AssetId, 레벨 인스턴스 Guid, Level::Name())이다(handle 순은 실행마다 다를 수
// 있다). 세션 입력은 sessionInputs.fill(없으면 guids만)이다. failure는 첫 실패 진단이다.
//
// 사용 예(ST prefab 저장 명령 뒤):
//   Array<PrefabRebaseResult> results(allocator);
//   auto rebased = RebasePrefabWorldInstances(*placements, sync.Get(), sessions, sessionInputs,
//                                             options, results);
//
// 오류(반환은 첫 실패 오류 — 원소마다 error): 편집 World·Editor 구성 아님 Unsupported, Settle 오류,
// sync의 Placements()가 placements가 아님·null 세션 InvalidArgument(Error 로그 — 이 셋은 아무것도
// 하지 않는다), 할당 실패, 원소 오류(RebasePrefabInstance·RebasePrefabEditInstance와 같다 — 행 훑기
// 실패는 그 Level 대상 모두의 오류).
ROCKS_PREFABEDITOR_API Result<void>
RebasePrefabWorldInstances(PrefabLevelPlacements& placements, PrefabPlacementSync* sync,
                           Span<PrefabEditSession* const> sessions,
                           const PrefabSessionInputs& sessionInputs,
                           const PrefabRebaseOptions& options, Array<PrefabRebaseResult>& out,
                           AssetDiagnostic* failure = nullptr) noexcept;

// 레벨 배치 인스턴스를 state(전파의 before — undo 입력)로 다시 spawn한다(16.20절 — 레벨 판
// RespawnPrefabEditInstance, P7-D6): state가 이 인스턴스의 것인지(같은 instanceGuid, state 원형과
// 기록이 같은 prefab, Editor 구성 원형, 층 목록 = 집합 NestedInstance) 파괴 전에 보고 그 원형·기록
// 그대로 다시 spawn한다(키 비교 없음). state의 prefab은 지금 인스턴스 prefab과 달라도 된다(Make
// variant 되돌리기 — Docs/Design/Prefab/21-Pf7dMakeVariant.ko.md 16.30.1절 D9). out.rebased는
// state로 다시 spawn했는지다.
//
// 사용 예(undo):
//   auto undone = RespawnPrefabPlacementInstance(*sync, sessions, result.current, result.before,
//   {},
//                                                undoResult);
//
// 오류: state가 다른 인스턴스·구성·층 목록의 것 InvalidArgument(Error 로그), 그 밖은
// RebasePrefabInstance와 같다(해석 오류 없음).
ROCKS_PREFABEDITOR_API Result<void>
RespawnPrefabPlacementInstance(PrefabPlacementSync& sync, Span<PrefabEditSession* const> sessions,
                               PrefabInstanceId instance, const PrefabInstanceEditState& state,
                               const PrefabRebaseOptions& options, PrefabRebaseResult& out,
                               AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
