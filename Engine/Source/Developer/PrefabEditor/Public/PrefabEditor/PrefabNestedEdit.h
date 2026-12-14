#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabPlacementSync.h>

// 편집 세션 인스턴스의 추가 중첩 더하기·빼기다(Docs/Design/Prefab/14-Pf6e3AddedNested.ko.md
// 15.29.18·15.29.20절 PF6e3b — UE 5.8 Level Instance 편집의 하위 Level Instance 더하기 자리). 추적
// 항목(원형·노드 표)은 spawn 때 고정이므로 세션 인스턴스(variant 편집 인스턴스 또는 중첩
// 인스턴스)를 다음 원형으로 **다시 spawn**한다: 다음 기록과 다음 층 원형을 만들고 → 세션 본문이
// 인스턴스를 가리키는 자리를 모으고 → 지금 인스턴스를 기록하고 → 파괴·Settle → 다음 원형으로
// spawn(실패하면 지금 기록으로 되돌림) → 모은 자리를 살아 있는 인스턴스로 다시 잇고 → 세션 id를
// 바꾼다.
//
// 사용 예(편집기 — variant 세션에 문 prefab 층을 더하고 undo):
//   PrefabInstanceEditState before(allocator);
//   PrefabInstanceEditInput input;
//   input.set = &set;
//   input.placements = &placements;
//   input.instance = session.Variant();
//   input.capture.guids = session.Guids();
//   input.before = &before;
//   auto added = AddPrefabAddedNested(session, input, Guid{}, doorPrefab, at);
//   ...
//   input.instance = session.Variant();   // 바뀐 id
//   auto undone = RespawnPrefabEditInstance(session, input, before);
//
// 스레드: 편집기 게임 스레드(World 소유 스레드) 전용이다. Tick·hook 안에서 부르지 않는다(Settle이
// Busy로 거부한다).
namespace rocks {

// 다시 spawn 한 번의 바꾸기 전 상태다(undo·redo 입력 — 15.29.20절). 같은 상태를 넘기면 그때 원형과
// 기록 그대로 돌아온다(빼기 undo는 뺀 층의 값·삭제·본문 행까지).
struct PrefabInstanceEditState {
    explicit PrefabInstanceEditState(Allocator& allocator) noexcept : placement(allocator) {
    }

    // 그때 Capture한 배치 기록이다(세션 fill 그대로).
    PrefabPlacement placement;
    // 그때 인스턴스 원형이다(추적 항목 archetype — 층 원형이면 그 재료째). 이 상태가 사는 동안 그
    // 원형들의 타입 lease도 산다(undo 기록 수명 — 클래스 다시 올리기 전에 기록을 비운다).
    SharedPtr<const PrefabArchetype> archetype;
};

// 세션 인스턴스 다시 spawn 입력이다. 포인터는 호출이 돌아올 때까지 산다.
struct PrefabInstanceEditInput {
    // 편집기 패키지 집합이다(더하기의 순환 판정 — 머리 걷기 공급. 빼기·되돌리기는 null이어도 된다).
    EditorPackageSet* set = nullptr;
    // 편집 World의 배치 서비스다(Editor 구성 — 새 층 원형 공급).
    PrefabLevelPlacements* placements = nullptr;
    // 세션 Variant() 또는 Nested()의 원소다.
    PrefabInstanceId instance;
    // 세션 fill이다(세션이 더한 최상위 Actor·명시 override·guids — guids는 저장과 같은 세션 표여야
    // 한다. 비면 InvalidArgument). numbers는 무시한다(다시 spawn이 쓴다).
    PrefabPlacementCaptureInput capture;
    // 결과 상태의 진단을 끝에서 한 번 붙인다(null이면 종류·코드마다 Warning 로그). 상태 불변
    // 실패·잃음은 붙이지 않는다. 다음 원형 spawn 성공이면 (더하기 Capture | 빼기 수집·빠진 노드)
    // 진단
    // + spawn 진단 + 다시 잇기 진단, 되돌렸으면 Capture 진단 + 되돌림 spawn 진단 + 다시 잇기
    // 진단이다. 다시 spawn이 직접 내는 진단(다시 잇기·빠진 노드)은 entry
    // PrefabOverrideBodyEntry·path PrefabIssueNoPath이고 대상은 node다.
    Array<PrefabOverrideIssue>* issues = nullptr;
    // 있으면 바꾸기 전 상태의 사본을 받는다(undo 입력 — 실패하면 정해지지 않는다).
    PrefabInstanceEditState* before = nullptr;
    // 있으면 실패에도 지금 살아 있는 id를 받는다(새 id·되돌린 id·잃었으면 무효 — 상태 불변 실패면
    // instance 그대로).
    PrefabInstanceId* current = nullptr;
};

// state(undo 기록)로 세션 인스턴스를 다시 spawn한다(15.29.20절 — 원형은 state.archetype 그대로,
// undo·redo 공용). 돌려준 값은 새 인스턴스 id이고 세션의 그 자리(Variant()·Nested()[k])도 그 id로
// 바뀐다. 옛 handle(인스턴스 Actor·노드, capture.addedRoots, 옛 상태의 handle)은 모두 무효다 —
// 호출자가 새 항목에서 다시 얻는다. 세션이 더했던 최상위 Actor는 이제 인스턴스 추가 노드라 다음
// fill은 addedRoots에 넣지 않는다(세션 대응표에서 Forget한다).
//
// 절차: 입력 검사 → World::Settle → 지금 상태 Capture → 세션 본문(인스턴스 Level의 Actor 가운데
// 추적 인스턴스 Actor도 capture.addedRoots도 아닌 것과 그 Inner — 연 뒤 놓은 Actor 포함)이 인스턴스
// 노드를 가리키는 자리 모으기(그래프 저장 훑기 — attachParent·Map·Set 등 단계 자리, 수집이 빼서
// 주소가 없는 인스턴스 객체는 Warning 뒤 다시 잇지 않음) → 인스턴스
// Actor와 addedRoots 파괴·Settle → state로 spawn(variant는 펼치기처럼 지운 노드를 가리키던
// SoftEntityId를 비우고 진단) → 모은 자리를 살아 있는 인스턴스의 같은 주소 노드로 다시 쓰기(없으면
// null과 PrefabReferenceToRemovedNode 진단, 쓰기 실패는 Error 로그와 PrefabOverridePathInvalid
// 진단). 세션이 더한 Actor를 가리키던 본문 SoftEntityId는 다시 쓰지 않고 Warning을 남긴다(그
// Actor의 Entity가 인스턴스 파생 값으로 바뀐다).
//
// 오류(failure 진단 — 상태 불변 실패는 World·세션 그대로):
// - 상태 불변: placements null·instance가 세션 Variant()도 Nested() 원소도 아님·guids 빔
//   InvalidArgument, 편집 World·Editor 구성 아님 Unsupported(Error 로그), Settle 오류(Tick·hook 안
//   Busy 등), 추적 항목 없음 StaleHandle, state.archetype null·다른 에셋·Editor 구성 아님·층
//   목록과 state.placement의 NestedInstance 불일치 InvalidArgument(Error 로그), 행 훑기 오류(그래프
//   저장 한도 등), CapturePrefabPlacement의 오류.
// - 파괴 뒤: spawn 오류(같은 열쇠·Entity AlreadyExists 등)는 바꾸기 전 상태로 되돌린 뒤 그 오류다
//   (current = 되돌린 id). 파괴 뒤 Settle이나 되돌리기도 실패하면 인스턴스를 잃는다 — Error 로그
//   (`... was lost while respawning`), 세션의 그 id는 무효, current 무효, 그 오류.
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
RespawnPrefabEditInstance(PrefabEditSession& session, const PrefabInstanceEditInput& input,
                          const PrefabInstanceEditState& state,
                          AssetDiagnostic* failure = nullptr) noexcept;

// 세션 인스턴스에 추가 중첩 G(node — 0이면 무작위 발급)를 더한다(15.29.18·15.29.20절). prefab은
// 중첩할 prefab, transform은 바깥 인스턴스 root 공간의 G 원점이다. 다음 기록 = 지금 Capture + 끝에
// NestedInstance(G, prefab, transform) 추가 노드, 다음 원형 = 지금 층 재료(LayeredBase()·층마다
// 원형 — 평범한 원형이면 그 원형) 위에 새 G 원형(placements.Archetypes()로 공급)을 더한 층 원형이다
// — 기준과 남은 층의 revision은 갈아타지 않는다. 그 뒤는 RespawnPrefabEditInstance와 같은 길이다.
// 다음 저장의 수집이 NestedInstance를 추가 노드 앞으로 옮긴다(첫 저장만 순서가 바뀐다). 순환 걷기의
// 뿌리는 G 하나라 중첩 세션의 바깥 층 높이를 세지 않는다 — 깊이 초과는 저장이 잡는다.
//
// 오류: RespawnPrefabEditInstance의 오류와 상태 불변 오류 — prefab 0·set null InvalidArgument, G가
// 인스턴스 안에서 겹침(원형 노드 NodeGuid·경로 머리(기준 중첩 instanceGuid 포함)·기존
// NestedInstance· 추가 노드 NodeGuid) AlreadyExists, prefab이 세션 prefab이거나 그 사슬이 세션
// prefab을 품음 InvalidArgument(PrefabCycle 진단 — 머리 걷기 CheckPrefabResolveChain), 그 밖의 머리
// 걷기 오류, G 원형 공급 오류(resolve 오류 그대로, null·다른 에셋 원형 InvalidArgument, 상주 lease
// Unsupported), MakePrefabLayeredArchetype의 오류(깊이·노드 수·주소 겹침), Guid 발급 실패.
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
AddPrefabAddedNested(PrefabEditSession& session, const PrefabInstanceEditInput& input, Guid node,
                     AssetId prefab, const Transform& transform,
                     AssetDiagnostic* failure = nullptr) noexcept;

// 세션 인스턴스에서 추가 중첩 G를 뺀다(15.29.20절). 다음 원형 = 지금 층 재료에서 G를 뺀 층
// 원형(남은 층이 없으면 기준 원형), 다음 기록 = 다음 원형 노드마다 지금 인스턴스의 같은 주소
// handle로 수집한 집합이다 — 수집 전에 아무것도 파괴하지 않고 G 층 노드(와 그 아래 객체)를 수집
// removed로 넘겨, 그것을 가리키는 값은 null과 PrefabReferenceToRemovedNode 진단이 된다. G 층 노드를
// 부모 사슬에 둔 추가 노드, 세션이 G 층 원형 노드에 바로 더한 객체(뺀 하위 나무의 뿌리), G 층
// 노드에 부착한 세션 Actor는 함께 빠지고 하나마다 PrefabAddedNodeParentMissing(Added) 진단이다.
// 명시 override 열쇠 [G, …]는 다음 원형에 노드가 없어 묻지 않는다(표 정리는 호출자). G 노드를
// 가리키던 SoftEntityId는 값 그대로다(variant는 다시 spawn이 비우고 진단, 중첩은 매달린 값). 그
// 뒤는 RespawnPrefabEditInstance와 같은 길이다.
//
// 오류: RespawnPrefabEditInstance의 오류와 상태 불변 오류 — G가 지금 원형 LayeredNested()에 없음
// NotFound, 다음 원형 노드가 지금 원형에 없음(층 재료 계약 위반)·추적 항목 추가 노드 handle 수가
// 집합 added 수와 다름 InvalidArgument(Error 로그),
// MakePrefabLayeredArchetype·CollectPrefabOverrides의 오류.
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
RemovePrefabAddedNested(PrefabEditSession& session, const PrefabInstanceEditInput& input, Guid node,
                        AssetDiagnostic* failure = nullptr) noexcept;

// 레벨 배치 인스턴스 추가 중첩 편집 입력이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B9 1).
// 포인터·Span은 호출이 돌아올 때까지 산다.
struct PrefabLevelInstanceEditInput {
    // 편집 World 배치 서비스의 편집기 sync다(대상은 sync->Placements()의 추적 인스턴스, Capture
    // 입력은 sync->FillCaptureInput — 전파와 같다).
    PrefabPlacementSync* sync = nullptr;
    // 그 World에 열린 편집 세션이다(대상이 세션 원소면 거부 — 세션 함수를 쓴다).
    Span<PrefabEditSession* const> sessions{};
    // 레벨 배치 인스턴스다.
    PrefabInstanceId instance;
    // PrefabInstanceEditInput의 같은 칸과 같다(결과 진단, undo 입력, 살아 있는 id).
    Array<PrefabOverrideIssue>* issues = nullptr;
    PrefabInstanceEditState* before = nullptr;
    PrefabInstanceId* current = nullptr;
};

// 레벨 배치 인스턴스에 추가 중첩 G를 더한다(16.37.3절 B9 1 — AddPrefabAddedNested의 레벨 판, 같은
// 몸통). 세션 함수와 다른 점: 세션 갱신 콜백이 없고(새 id를 돌려줄 뿐), 순환 검사가 없다(레벨
// 인스턴스 안 G는 prefab 저장물에 들지 않는다 — G가 인스턴스 prefab 자신이어도 된다). 레벨 dirty
// 표시는 호출자 몫이다. 다음 저장의 sync가 NestedInstance 추가 노드를 그대로 쓴다.
//
// undo·redo: before를 RespawnPrefabPlacementInstance(PrefabRebase.h — 층 원형 state를 받는다)에
// 넘긴다.
//
// 사용 예(Strata — 레벨 인스턴스에 문 prefab을 더하고 undo):
//   PrefabInstanceEditState before(allocator);
//   PrefabLevelInstanceEditInput input;
//   input.sync = sync; input.sessions = sessions; input.instance = id; input.before = &before;
//   auto added = AddLevelInstanceAddedNested(input, Guid{}, doorPrefab, at);
//   ...
//   PrefabRebaseResult undo(allocator);
//   (void)RespawnPrefabPlacementInstance(*sync, sessions, added.Value(), before, {}, undo);
//
// 오류: sync null·null 세션·세션 원소·prefab 0 InvalidArgument(Error 로그), 편집 World·Editor
// 구성 아님 Unsupported(Error 로그), Settle 오류, 추적 항목 없음 StaleHandle, sync fill 오류(Error
// 로그), 그 밖은 AddPrefabAddedNested와 같다(순환 오류 없음).
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
AddLevelInstanceAddedNested(const PrefabLevelInstanceEditInput& input, Guid node, AssetId prefab,
                            const Transform& transform,
                            AssetDiagnostic* failure = nullptr) noexcept;

// 레벨 배치 인스턴스에서 추가 중첩 G를 뺀다(16.37.3절 B9 1 — RemovePrefabAddedNested의 레벨 판,
// 같은 몸통). undo·오류는 AddLevelInstanceAddedNested와 같은 입력 규칙에 RemovePrefabAddedNested의
// 오류다.
ROCKS_PREFABEDITOR_API Result<PrefabInstanceId>
RemoveLevelInstanceAddedNested(const PrefabLevelInstanceEditInput& input, Guid node,
                               AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
