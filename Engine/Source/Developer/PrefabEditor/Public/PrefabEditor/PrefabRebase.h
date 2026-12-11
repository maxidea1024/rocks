#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include <PrefabEditor/PrefabPlacementSync.h>

// 원형 저장 뒤 열린 편집 World의 추적 인스턴스를 새 원형으로 다시 spawn하는 전파다
// (Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.7·16.18절 PF7a2 — UE 5.8 Level Instance 커밋 뒤
// UpdateLevelInstanceFromWorldAsset이 모든 World의 같은 world asset 인스턴스를 강제로 다시 로드하는
// 자리). 지금 기록(Capture — 고아·검토 항목 포함)은 그대로 두고 원형만 갈아탄다: 새 원형 + 같은
// override = 전파 결과(3.7절). 해석 키(기준 키와 층마다 키)가 같으면 아무것도 하지 않는다.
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

// 전파 선택이다.
struct PrefabRebaseOptions {
    // 인스턴스마다 결과 상태의 진단을 PrefabRebaseResult::issues에 담는다(거짓이면 Warning 로그).
    bool issues = false;
    // 다시 spawn한 인스턴스의 바꾸기 전 상태를 PrefabRebaseResult::before에 담는다(undo 입력).
    bool before = false;
};

// 인스턴스 하나의 전파 결과다.
struct PrefabRebaseResult {
    explicit PrefabRebaseResult(Allocator& allocator) noexcept
        : before(allocator), issues(allocator) {
    }

    // 부를 때의 id다.
    PrefabInstanceId old;
    // 지금 살아 있는 id다(키가 같거나 상태 불변 실패면 old, 다시 spawn했으면 새 id, 되돌렸으면
    // 되돌린 새 id, 잃었으면 무효).
    PrefabInstanceId current;
    // 새 원형으로 다시 spawn했는지다(되돌렸거나 키가 같으면 거짓).
    bool rebased = false;
    // 이 인스턴스의 오류다(성공이면 None).
    ErrorCode error = ErrorCode::None;
    // options.before이고 다시 spawn을 시도했으면 바꾸기 전 상태(지금 Capture와 옛 원형)다.
    PrefabInstanceEditState before;
    // options.issues면 결과 상태의 진단이다(다시 spawn 성공: 다음 spawn·다시 잇기 진단, 되돌림:
    // Capture·되돌림 spawn·다시 잇기 진단).
    Array<PrefabOverrideIssue> issues;
};

// sync가 둔 배치 서비스 World의 레벨 배치 추적 인스턴스 instance 하나를 전파한다(16.7·16.18절):
// 검사 → Settle → 해석 키 비교(공급 resolve의 기준 키와 추적 항목 resolvedRevision, 지금 원형
// LayeredNested() 층마다 그 prefab 키) → 다르면 sync.FillCaptureInput으로 지금 기록 S를 Capture하고
// (PF7a1 — 고아·검토 항목을 옮긴다) S(baseRevision만 새 키)로 ResolvePrefabPlacement한 다음
// 원형으로 다시 spawn한다(본문 행 다시 잇기·실패면 S로 되돌림 — 세션 인스턴스와 같은 공용 부품).
// 파생 Entity ID가 같아 SoftEntityId·세이브 참조는 그대로 맞고, 본문의 강한·weak 객체 참조는 다시
// 잇는다. fill이 준 Actor(addedRoots)는 파괴되고 인스턴스 추가 노드가 된다(옛 handle 무효 — 표
// 갱신은 호출자). out은 들어올 때 비운다(old = current = instance). failure는 들어올 때 비운다.
//
// 오류(out.error와 같다 — failure 진단): 편집 World·Editor 구성 아님 Unsupported(Error 로그),
// Settle 오류, 추적 항목 없음 StaleHandle, sessions의 Variant()·Nested() 원소 InvalidArgument(Error
// 로그 — 세션 인스턴스는 RebasePrefabEditInstance, PF7a2b), 해석 오류(공급 오류 그대로 — 지운
// prefab NotFound 등, ResolvePrefabPlacement의 오류, 게임 형태 공급의 lease Unsupported —
// 인스턴스는 그대로, Error 로그), fill·Capture·행 훑기 오류(상태 불변). 파괴 뒤는 공용 부품
// 규칙이다: 다음 spawn 실패는 S로 되돌린 뒤 그 오류(Entity 충돌 AlreadyExists 등 — current는 되돌린
// id), 파괴· Settle·되돌림 실패는 잃음(current 무효, Error 로그).
ROCKS_PREFABEDITOR_API Result<void>
RebasePrefabInstance(PrefabPlacementSync& sync, Span<PrefabEditSession* const> sessions,
                     PrefabInstanceId instance, const PrefabRebaseOptions& options,
                     PrefabRebaseResult& out, AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
