#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectOrigin.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <PrefabEditor/PrefabRebase.h>
#include <World/World.h>

// 인스턴스 풀기(Unpack)다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32절 — Unity
// PrefabUtility.UnpackPrefabInstance Completely, UE ULevelInstanceSubsystem::BreakLevelInstance).
// 추적 prefab 인스턴스를 평범한 레벨 본문 객체로 바꾼다: 같은 객체·handle·Entity가 남고 prefab과의
// 연결(추적 항목·배치 기록·생성 출처·앵커)만 없어진다. 안쪽 중첩 인스턴스도 함께 푼다(한 층 풀기는
// PF7e3).
//
// 스레드: 편집기 게임 스레드(World 소유 스레드) 전용이다. Tick·hook 안에서 부르지 않는다(Settle이
// Busy로 거부한다).
namespace rocks {

// 한 층 풀기가 남기는 중첩 인스턴스 J의 instanceGuid 도메인이다(Docs/Design/Prefab/
// 24-Pf7e3OneLevel.ko.md 16.33.2절 O5): J = DeriveGuid(이 도메인, I instanceGuid, 층 NodeGuid L) —
// redo가 같은 값을 만든다.
inline constexpr StringView PrefabUnpackedNestedDomain = "Rocks.Prefab.UnpackedNested.v1";

// 풀기 모드다(16.33.2절 O1 — UE·Unity 기본은 바깥 한 층).
enum class PrefabUnpackMode : uint8 {
    // 바깥 한 층만 푼다: 본문 층 노드는 레벨 본문이 되고, 직속 중첩 층마다 새 추적 인스턴스 J가
    // 남는다(PF7e3). 직속 중첩이 없으면 Completely와 같다.
    Outermost,
    // 안쪽 중첩까지 모두 레벨 본문으로 푼다(PF7e1).
    Completely
};

// 풀기 선택이다.
struct PrefabUnpackOptions {
    PrefabUnpackMode mode = PrefabUnpackMode::Outermost;
    // 층 집합(중첩 배치 overrides·variant 사슬)을 읽는 편집기 패키지 집합이다. Outermost로 직속
    // 중첩이 있는 인스턴스를 풀 때 있어야 한다(열려 있지 않은 prefab 패키지는 연다).
    EditorPackageSet* set = nullptr;
};

// 풀기에서 출처를 바꾼 객체 하나와 그 옛 출처·바꾼 출처다(본문 객체는 Default, 한 층 풀기가 남긴
// 인스턴스의 추가 노드가 된 원형 노드 객체는 InstanceAdded — 16.33.8절 B7).
struct PrefabUnpackOrigin {
    ObjectHandle object;
    ObjectOrigin origin = ObjectOrigin::Default;
    ObjectOrigin unpacked = ObjectOrigin::Default;
};

// 풀기에서 앵커를 구운 Component 하나다.
struct PrefabUnpackAnchor {
    ObjectHandle component;
    // 옛 relative다.
    Transform relative;
    Transform anchor;
    ComponentAnchorFrame frame;
    // 구운 relative다(되돌릴 때 지금 relative가 이 값이어야 한다).
    Transform baked;
    // 풀 때의 부착 부모다(되돌릴 때 같아야 한다 — 다른 부모 frame에 옛 앵커를 두면 월드가 틀린다).
    ObjectHandle attachParent;
};

// 한 층 풀기가 다시 건 남는 인스턴스 루트 앵커 하나다(16.33.8절 B7).
struct PrefabUnpackReanchor {
    ObjectHandle component;
    // 옛 앵커와 frame이다(되돌릴 때 되쓴다).
    Transform previous;
    ComponentAnchorFrame previousFrame;
    // 건 앵커와 frame이다(T_J와 그 노드 경로 frame — 되돌릴 때 지금 앵커가 이 값이어야 하고,
    // 되돌리기가 중간에 실패하면 이 값으로 다시 건다).
    Transform anchor;
    ComponentAnchorFrame frame;
};

// 한 층 풀기가 남긴 인스턴스 J 하나의 되돌리기 확인 값이다(16.33.10절). 되돌리기는 key로 J의 지금
// id를 찾고(J id는 J 자신의 풀기·되돌리기로 바뀐다), 원형·revision·overrides가 나눌 때와 같아야
// 한다(전파 in-place 갱신·J 수집이 바꾼 상태를 원래 인스턴스로 되붙이지 않는다).
struct PrefabUnpackRemainingCheck {
    // J 추적 열쇠다(PrefabInstanceKey).
    Guid key;
    ContentHash resolvedRevision{};
    // 나눌 때의 J 원형이다(쥐고 있어 포인터 비교가 다른 원형과 섞이지 않는다).
    SharedPtr<const PrefabArchetype> archetype;
    // 나눌 때 J overrides의 HashPrefabOverrideSet이다.
    ContentHash overrides{};
};

// 풀기의 undo 상태다(RestorePrefabUnpack이 소비한다). 떼어 낸 추적 항목(원형·override 기록·노드
// 표·unapplied·원점째)과 원형 사용 자리 lease 사본, 바꾼 출처·구운 Component 표, 본문 Actor
// 부분 트리의 살아 있는 handle을 쥔다. 한 층 풀기면 나누기 상태와 다시 건 앵커 표도 쥔다. 원형 타입
// lease도 이 상태와 함께 산다(undo 기록 수명 — 클래스 다시 올리기 전에 기록을 비운다).
struct PrefabUnpackState {
    explicit PrefabUnpackState(Allocator& allocator) noexcept
        : origins(allocator), anchors(allocator), subtree(allocator), split(allocator),
          reanchored(allocator), remainingChecks(allocator) {
    }

    PrefabDetachedInstance detached;
    Array<PrefabUnpackOrigin> origins;
    Array<PrefabUnpackAnchor> anchors;
    // 본문 Actor 부분 트리(World::CollectSubtree)의 살아 있는 handle이다(Actor 순 — 남는 인스턴스가
    // 없으면 인스턴스 Actor 전부).
    Array<ObjectHandle> subtree;
    // 한 층 풀기가 남는 인스턴스를 만들었으면 나누기 상태다(split.original이 원래 항목을 쥐고
    // detached는 빈다 — 16.33.8절 B9).
    PrefabSplitState split;
    Array<PrefabUnpackReanchor> reanchored;
    // split.parts 순서의 J 확인 값이다.
    Array<PrefabUnpackRemainingCheck> remainingChecks;
};

// 풀기 결과다.
struct PrefabUnpackResult {
    explicit PrefabUnpackResult(Allocator& allocator) noexcept
        : before(allocator), remaining(allocator) {
    }

    // undo 입력이다(인스턴스가 풀렸을 때 찬다 — 굽기 단계 실패여도 찬다).
    PrefabUnpackState before;
    // 영속 목록으로 옮긴 Actor 수다.
    uint32 actors = 0;
    // 출처를 Default로 바꾼 객체 수다.
    uint32 objects = 0;
    // 앵커를 relative에 구운 Component 수다.
    uint32 bakedAnchors = 0;
    // 버린 적용하지 못한 항목(unapplied — 고아·검토) 수다. 0이 아니면 Warning 로그 한 줄을 남긴다.
    uint32 droppedUnapplied = 0;
    // 한 층 풀기가 남긴 중첩 인스턴스 J다(층 순서 — Completely이거나 직속 중첩이 없으면 빈다).
    Array<PrefabInstanceId> remaining;
    // 살아 있는 Actor가 없어 J를 만들지 않은 층 수다(0이 아니면 Warning 로그 한 줄).
    uint32 droppedLayers = 0;
};

// placements World의 레벨 배치 추적 인스턴스 instance를 푼다(16.32.2절 U1–U12). options.mode가
// Completely이거나 원형에 직속 중첩 층이 없으면 아래 순서(U10)이고, Outermost면 한 층 풀기다
// (Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.8절 B8): 검사·Settle → 낡은 원형 거부 → 층마다
// 남는 인스턴스 J 만들기(options.set의 저장물 사슬로 집합을 쌓는다 — 바꾸지 않는다) → 본문 Actor
// 모으기 → PrefabWorld::SplitInstance(본문 Actor는 영속 목록, J Actor는 J 항목으로 — 원자) → 출처
// (본문 Default, J 추가 노드가 된 원형 노드 InstanceAdded) → J 루트 앵커 다시 걸기(J transform·그
// 노드 경로 frame) → 본문 앵커 굽기. J는 out.remaining(층 순서)이고 살아 있는 Actor가 없는 층은
// J 없이 풀린다(out.droppedLayers — Warning 로그). 모든 층이 그렇거나 직속 층이 없으면 Completely와
// 같다. Completely 순서(U10):
//   1. 검사(편집 World·Editor 구성, sessions에 null이 없고 instance가 그 Variant()·Nested() 원소가
//      아님 — 세션 중첩 풀기는 UnpackPrefabSessionNested), Settle, 추적 항목
//   2. 살아 있는 인스턴스 Actor마다 부분 트리(World::CollectSubtree)를 훑어 생존 handle, 생존
//      PrefabNode·InstanceAdded 객체, 앵커 있는 Component와 구운 값(World::
//      ComputeComponentAnchorBake — shear면 실패)을 모은다
//   3. PrefabWorld::DetachInstance(영속 목록으로 옮기고 장부 칸·계수·추적 항목을 뗀다)
//   4. 모은 객체의 출처를 Default로 바꾼다(ObjectRegistry::SetOrigin)
//   5. 앵커를 굽는다(World::BakeComponentAnchor — 마지막, 변경 통지가 나간다)
// 객체·handle·이름·Actor entityGuid·World Entity ID는 그대로다. 다음 저장에서 배치 원소가 빠지고
// 객체는 본문에 들어간다(본문 → 인스턴스 노드 행은 평범한 참조가 된다). 명시 override 표지·sync
// fill의 addedRoots 귀속·id 열쇠 표는 편집기가 쥔 것이라 여기서 건드리지 않는다(편집기가 지우고
// undo 기록에 둔다 — U7). out은 들어올 때 비운다. failure는 들어올 때 비운다.
//
// 사용 예(편집기 — "Unpack Prefab"):
//   PrefabUnpackResult unpacked(allocator);
//   if (auto done = UnpackPrefabInstance(*placements, sessions, id, unpacked); !done) {
//       return done;
//   }
//   undo.Record(Move(unpacked.before));   // undo: RestorePrefabUnpack(*sync, sessions, state, out)
//
// 오류: 편집 World·Editor 구성 아님 Unsupported(Error 로그), null 세션·세션 원소
// InvalidArgument(Error 로그), Settle 오류, 무효 id Unsupported(Error 로그), 낡은 id StaleHandle,
// 부분 트리·출처·앵커 조회 오류, shear Unsupported(PrefabTransformShear, Error 로그), 추적 노드가
// Actor 부분 트리 밖에 살아 있음 InvalidArgument(Error 로그), DetachInstance의 오류, 할당 실패 —
// 여기까지는 아무것도 바뀌지 않는다. Outermost는 더해: 직속 층이 있는데 options.set null
// InvalidArgument(Error 로그), 낡은 원형 InvalidArgument(Error 로그 — rebase first), J 만들기 오류
// (층 사슬 없음·prefab 다름 InvalidArgument, 사슬 타입 버전 다름 InvalidArgument·
// PrefabOverrideNeedsReview, J transform shear Unsupported·PrefabTransformShear, Entity 경로 한도
// InvalidArgument·PrefabDepthExceeded, J 열쇠 겹침 InvalidArgument, J 밖 강한 참조
// InvalidArgument·PrefabExternalReference — 모두 Error 로그), SplitInstance의 오류 — 여기까지도
// 아무것도 바뀌지 않는다. J 앵커 다시 걸기 실패는 굽기 실패와 같이 다룬다. 굽기 단계 실패(변경 통지
// 관찰자의 계약 위반 — 쓰였는데 통지만 실패한 것은 성공으로 센다)는 Error 로그 뒤 나머지를 굽고 첫
// 오류를 돌려준다. 이때도 인스턴스는 풀렸고 out.before가 찬다 — 부른 쪽은 오류여도
// out.before.detached.record나 out.before.split.original.record가 있으면 undo를 기록해야 한다
// (앵커가 남은 Component가 있으면 되돌리기는 상태 어긋남으로 거부된다).
ROCKS_PREFABEDITOR_API Result<void>
UnpackPrefabInstance(PrefabLevelPlacements& placements, Span<PrefabEditSession* const> sessions,
                     PrefabInstanceId instance, PrefabUnpackResult& out,
                     AssetDiagnostic* failure = nullptr,
                     const PrefabUnpackOptions& options = {}) noexcept;

// 되돌리기 결과다.
struct PrefabUnpackRestoreResult {
    explicit PrefabUnpackRestoreResult(Allocator& allocator) noexcept : rebase(allocator) {
    }

    // 다시 넣은 추적 id다(성공했을 때).
    PrefabInstanceId restored;
    // 이어 부른 같은 인스턴스 전파(RebasePrefabInstance)의 결과다(rebase.current가 지금 살아 있는
    // id — 키가 같으면 restored).
    PrefabRebaseResult rebase;
};

// state(풀기의 before)로 되돌린다(16.32.2절 U9 — undo). 같은 handle의 Actor를 실행 중 생성 목록에
// 되돌리고(PrefabWorld::AttachInstance — 새 id), 바꾼 객체의 출처를 되돌리고, 구운 Component의 옛
// relative와 앵커·frame을 되쓴다(World::RestoreComponentAnchor — 마지막). 그 뒤 같은 인스턴스
// 전파(RebasePrefabInstance)를 이어 부른다 — 풀어 둔 동안 원형이 저장됐으면 그 전파가 건너뛴
// 인스턴스를 새 원형으로 맞춘다(키가 같으면 바꾸지 않는다). 성공하면 state는 빈다(redo는
// UnpackPrefabInstance를 다시 부른다). 되돌릴 때의 상태가 풀었을 때와 같아야 한다(undo 순서가 뒤
// 편집을 먼저 되돌린다): 출처를 바꾼 객체가 모두 살아 있고 바꾼 출처 그대로이며, 구운 Component에
// 앵커가 없고 relative가 구운 값·부착 부모가 풀 때와 같으며, 본문 Actor가 Level 영속 목록의 끝에
// 같은 순서로 있고, 각 부분 트리의 살아 있는 handle이 풀 때와 같다. out은 들어올 때 비운다.
// failure는 들어올 때 비운다.
//
// 한 층 풀기 상태(state.split.original이 있음 — Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md
// 16.33.10절)면 더해: 남은 인스턴스 J마다 열쇠로 지금 id를 찾고(J id가 바뀌어도 된다 — 확인이 다
// 끝난 뒤 state.split.parts를 그 id로 고친다) 원형·resolvedRevision·overrides 해시가 나눌 때와
// 같아야 하고, 다시 건 J 루트 앵커·frame이 그대로여야 하며, PrefabWorld::CheckUnsplitInstance가
// 통과해야 한다(J Actor가 나눌 때와 같음 — 아무것도 바꾸기 전에 본다). J 확인은 본문 확인보다
// 먼저다. 적용은 J 루트 앵커를 옛 값으로 되쓰기 → PrefabWorld::UnsplitInstance(새 id) → 출처 → 본문
// 앵커 되쓰기 순서다. J 원형이 바뀌었으면(전파 제자리 갱신 — 원형 저장 뒤) 거부한다: 편집기는 그
// undo 기록을 버리고 사용자에게 알린다(16.33.10절).
//
// 사용 예(undo):
//   PrefabUnpackRestoreResult restored(allocator);
//   if (RestorePrefabUnpack(*sync, sessions, state, restored)) { id = restored.rebase.current; }
//
// 오류: 빈 state InvalidArgument, 편집 World·Editor 구성 아님 Unsupported(Error 로그), Settle 오류,
// 상태 어긋남 InvalidArgument(Error 로그), AttachInstance·UnsplitInstance의 오류(같은 열쇠
// AlreadyExists·파괴 대기 Level Destroyed·J Actor가 나눌 때와 다름 InvalidArgument 등), 할당 실패
// — 실패하면 아무것도 바뀌지 않고 state는 그대로다(J 루트 앵커 되쓰기나 UnsplitInstance의
// 할당·World 바꾸기가 실패하면 되쓴 앵커를 건 값으로 되돌린 뒤다 — 그 되돌림마저 실패하면 Error
// 로그). 떼기 상태의 본문
// 앵커 되쓰기 오류(변경 통지 관찰자의 계약 위반)는 항목을 다시 떼고 출처를 Default로 돌리고 되쓴
// 앵커를 다시 구운 뒤 그 오류를 돌려준다(state는 다시 뗀 항목을 담는다). 다시 떼기마저 실패하면
// Error 로그 뒤 인스턴스는 추적된 채(출처는 되돌렸고 앵커는 실패한 칸 앞까지 되썼다) out.restored가
// 그 id이고 state는 빈다. 한 층 풀기 상태의 본문 앵커 되쓰기 오류는 다시 나누지 않는다: Error 로그
// 뒤 나머지 칸을 되쓰고 추적된 채 out.restored가 그 id이며 state는 비고 첫 오류를 돌려준다. 전파
// 오류는 out.rebase.error다(되돌리기는 끝났다 — Warning 로그, 전파의 되돌림·잃음 규칙은
// RebasePrefabInstance와 같다). 전파가 노드를 다시 spawn하면 풀기 전 undo 기록이 가리키던 handle은
// 낡는다(일반 전파와 같다).
ROCKS_PREFABEDITOR_API Result<void>
RestorePrefabUnpack(PrefabPlacementSync& sync, Span<PrefabEditSession* const> sessions,
                    PrefabUnpackState& state, PrefabUnpackRestoreResult& out,
                    AssetDiagnostic* failure = nullptr) noexcept;

// 세션 풀기가 대응표에 넣은 칸 하나다(옛 값이 있었으면 되돌릴 때 되쓴다 — 되돌리기는 칸이 아직
// fresh인지 먼저 본다).
struct PrefabSessionUnpackNode {
    ObjectHandle node;
    // 풀기가 넣은 새 NodeGuid다.
    Guid fresh;
    Guid previous;
    bool hadPrevious = false;
};

// 세션 풀기가 대상을 바꾼 기존 별칭 하나다(Docs/Design/Prefab/25-Pf7e3c2Session.ko.md 16.33.16절
// S14 — 대상 경로 머리가 푼 인스턴스였던 별칭). 되돌리기는 지금 대상이 (to, toPath)인지 보고
// (previous, previousPath)를 되쓴다.
struct PrefabSessionUnpackRetarget {
    explicit PrefabSessionUnpackRetarget(Allocator& allocator) noexcept
        : toPath(allocator), previousPath(allocator) {
    }

    // Aliases() 번호다.
    uint32 alias = 0;
    // 바꾼 대상이다.
    Guid to;
    Array<Guid> toPath;
    // 옛 대상이다.
    Guid previous;
    Array<Guid> previousPath;
};

// 세션 중첩 풀기의 undo 상태다(RestorePrefabSessionUnpack이 소비한다 — 16.32.6절 U15). 레벨 풀기
// 상태(core)에 세션 자리 번호, Actors() 끝에 붙인 Actor, 대응표에 넣은 칸, 별칭·접두 별칭을 더하기
// 전·뒤 수를 더한다. 한 층 풀기면(core.split.original이 있음 — Docs/Design/Prefab/
// 25-Pf7e3c2Session.ko.md 16.33.14절 S8) Nested()의 nestedIndex 자리부터 core.split.parts 수만큼이
// 남긴 인스턴스 J다.
struct PrefabSessionUnpackState {
    explicit PrefabSessionUnpackState(Allocator& allocator) noexcept
        : core(allocator), actors(allocator), nodes(allocator), retargeted(allocator) {
    }

    PrefabUnpackState core;
    // Nested()에서 뺀 자리 번호다(한 층 풀기면 J들이 이 자리부터 층 순서로 들어갔다).
    uint32 nestedIndex = 0;
    // Actors() 끝에 붙인 Actor다(순서대로 — 한 층 풀기면 본문 Actor만).
    Array<ObjectHandle> actors;
    Array<PrefabSessionUnpackNode> nodes;
    // Aliases() 수다(더하기 전·뒤).
    uint32 aliasesBefore = 0;
    uint32 aliasesAfter = 0;
    // PathAliases() 수다(더하기 전·뒤).
    uint32 pathAliasesBefore = 0;
    uint32 pathAliasesAfter = 0;
    // 대상을 바꾼 기존 별칭이다(Aliases() 번호 순).
    Array<PrefabSessionUnpackRetarget> retargeted;
};

// 세션 중첩 풀기 결과다.
struct PrefabSessionUnpackResult {
    explicit PrefabSessionUnpackResult(Allocator& allocator) noexcept
        : before(allocator), remaining(allocator) {
    }

    // undo 입력이다(인스턴스가 풀렸을 때 찬다 — 굽기 단계 실패여도 찬다).
    PrefabSessionUnpackState before;
    // Actors()에 붙인 Actor 수, 출처를 Default로 바꾼 객체 수, 구운 앵커 수다.
    uint32 actors = 0;
    uint32 objects = 0;
    uint32 bakedAnchors = 0;
    // 버린 적용하지 못한 항목 수다(0이 아니면 Warning 로그 한 줄).
    uint32 droppedUnapplied = 0;
    // 세션 Aliases()에 더한 별칭 수다.
    uint32 aliases = 0;
    // 세션 PathAliases()에 더한 접두 별칭 수다.
    uint32 pathAliases = 0;
    // 한 층 풀기가 남긴 중첩 인스턴스 J다(층 순서 — Nested()의 풀린 자리에 같은 순서로 들어갔다.
    // Completely이거나 직속 중첩이 없으면 빈다).
    Array<PrefabInstanceId> remaining;
    // 살아 있는 Actor가 없어 J를 만들지 않은 층 수다(0이 아니면 Warning 로그 한 줄).
    uint32 droppedLayers = 0;
};

// 세션 중첩 풀기 되돌리기 결과다.
struct PrefabSessionUnpackRestoreResult {
    explicit PrefabSessionUnpackRestoreResult(Allocator& allocator) noexcept : rebase(allocator) {
    }

    // 다시 넣은 추적 id다(세션 Nested()의 같은 자리).
    PrefabInstanceId restored;
    // 이어 부른 세션 인스턴스 전파(RebasePrefabEditInstance)의 결과다.
    PrefabRebaseResult rebase;
};

// prefab 편집 세션 session의 중첩 인스턴스 nested(Nested() 원소)를 푼다(Docs/Design/Prefab/
// 23-Pf7eUnpack.ko.md 16.32.6절 U13·U15): 레벨 풀기와 같은 핵심(모으기 → 떼기 → 출처 → 굽기)으로
// 같은 handle·Entity의 객체를 세션 본문으로 만든다. 모으기 단계에서 바꾸기 전에 풀린 노드의 새 본문
// NodeGuid(Actor는 entityGuid, 선언 subobject가 아닌 나머지는 AddressEntity([N] ++ p, X) — 대응표,
// 선언 subobject는 PrefabSubobjectNodeGuid(소유 노드의 새 NodeGuid, id))와 주소 별칭(옛 주소 →
// 새 NodeGuid, N 원형의 펼친 별칭은 [N]을 붙여 합성 — 경로 한도를 넘으면 버린다)을 계산하고 충돌을
// 본다. 떼기 뒤 세션을 고친다: Nested()에서 빼고, 살아 있는 Actor를 Actors() 끝에 붙이고, 대응표에
// 새 NodeGuid를 넣고, Aliases() 끝에 별칭을 덧붙인다. 다음 저장(SaveInput)이 풀린 Actor를 본문
// root로, 별칭을 aliases로 쓴다. out은 들어올 때 비운다. failure는 들어올 때 비운다.
//
// options는 레벨 풀기와 같다(Docs/Design/Prefab/25-Pf7e3c2Session.ko.md 16.33.14절). 기본
// Outermost이고 N 원형에 직속 중첩 층이 있으면 한 층 풀기다: 층 L마다 남는 중첩 인스턴스 J(레벨
// 부품 — 틀 [N] ++ F_L, 층 사슬을 쌓은 집합)를 만들고, 본문 Actor만 Actors()에 붙이고, Nested()의
// N 자리를 J들(층 순서 — out.remaining)로 바꾸고, 접두 별칭 [N, L] → J와 N 원형에서 [L]로 풀리는 옛
// 경로 s마다 [N] ++ s → J를 PathAliases() 끝에 덧붙인다. 노드 별칭은 모든 모드에서 N 원형의 접두
// 별칭으로 넓힌 옛 경로까지 더한다(정방향 FindNode가 같은 노드로 풀 때만). 직속 층이 있는 N을 다
// 풀려면 Completely를 적는다. N 원형 경로가 []인데 J로 가는 노드(J Actor 아래 N 집합 추가 노드·
// 원형 노드와 그 선언 subobject)는 대상 경로 별칭 ([N], G) → ([J], G)로 잇는다(16.33.16절 S13).
// 대상 경로 머리가 N인 기존 세션 별칭은 새 대상(본문 NodeGuid·J 아래 주소)으로 바꾸고 undo 상태
// retargeted에 옛 대상을 둔다(S14).
//
// 사용 예(편집기 — 프리팹 편집 중 "Unpack Prefab"):
//   PrefabSessionUnpackResult unpacked(allocator);
//   PrefabUnpackOptions options;
//   options.set = &packages;
//   auto done = UnpackPrefabSessionNested(*placements, session, id, unpacked, nullptr, options);
//   if (!done) {
//       return done;
//   }
//   undo.Record(Move(unpacked.before));   // undo: RestorePrefabSessionUnpack
//
// 오류: nested가 session의 Nested() 원소가 아님(variant 세션은 늘) InvalidArgument(Error 로그),
// 편집 World·Editor 구성 아님 Unsupported(Error 로그), Settle 오류, 낡은 id StaleHandle, 원형 없는
// 추적 항목 InvalidArgument(Error 로그), 모으기 오류 (UnpackPrefabInstance 2단계와 같다), 새
// NodeGuid가 세션 본문 NodeGuid(Actor·대응표·그 선언 subobject)·서로와 겹침, 풀린 Actor
// entityGuid가 파생값과 다름, 별칭 from 주소 Entity 열쇠가 세션에 다른 대상으로 있음, 접두 별칭
// from이 세션에 다른 to로 있음 InvalidArgument(Error 로그), 세션 Actor·객체 읽기 오류, 할당 실패,
// DetachInstance의 오류 — 여기까지는 아무것도 바뀌지 않는다. Outermost는 더해
// UnpackPrefabInstance의 한 층 풀기 오류(set null·낡은 원형·J 만들기·SplitInstance)가 있다 — 이것도
// 바꾸기 전이다. 굽기 단계 실패는 UnpackPrefabInstance와 같다(풀렸고 out.before가 찬다).
ROCKS_PREFABEDITOR_API Result<void>
UnpackPrefabSessionNested(PrefabLevelPlacements& placements, PrefabEditSession& session,
                          PrefabInstanceId nested, PrefabSessionUnpackResult& out,
                          AssetDiagnostic* failure = nullptr,
                          const PrefabUnpackOptions& options = {}) noexcept;

// state(세션 풀기의 before)로 되돌린다(16.32.6절 되돌리기 — undo): 상태 확인(레벨 되돌리기 확인에
// 더해 Actors() 끝이 붙인 Actor들이고 Aliases() 수가 더한 뒤 수와 같다) → AttachInstance → 출처 →
// 앵커로 새 id를 얻은 뒤 세션을 고친다(Nested()의 같은 자리에 새 id, 붙인 Actor 빼기, 대응표
// 되돌리기, 별칭을 더하기 전 수로 줄이기). 그 뒤 세션 인스턴스 전파(RebasePrefabEditInstance —
// capture guids = session.Guids())를 잇는다 — 풀어 둔 동안 중첩 원형이 저장됐으면 맞춘다(키가
// 같으면 바꾸지 않는다). 성공하면 state는 빈다. out은 들어올 때 비운다. failure는 들어올 때 비운다.
// 한 층 풀기 상태면(16.33.14절 S9) 더해: PathAliases() 수가 더한 뒤 수이고, J마다 열쇠로 찾은 지금
// id가 Nested()의 nestedIndex 자리부터 층 순서로 있어야 하며(레벨 한 층 풀기 되돌리기의 J 확인과
// 같다), 적용은 UnsplitInstance 길이다. 세션은 J 자리를 N 하나로 되돌리고 접두 별칭도 더하기 전
// 수로 줄인다.
//
// 사용 예(undo):
//   PrefabSessionUnpackRestoreResult restored(allocator);
//   if (RestorePrefabSessionUnpack(*placements, session, state, restored)) {
//       id = restored.rebase.current;
//   }
//
// 오류: 빈 state InvalidArgument, 편집 World·Editor 구성 아님 Unsupported(Error 로그), Settle 오류,
// 상태 어긋남(Nested() 수·J 자리·Actors() 끝·Aliases()·PathAliases() 수·대응표 칸 값, J 원형·
// overrides·루트 앵커) InvalidArgument(Error 로그), AttachInstance·UnsplitInstance의 오류, 할당
// 실패 — 실패하면 아무것도
// 바뀌지 않는다. 앵커 되쓰기 오류는 RestorePrefabUnpack과 같다(다시 떼면 세션도 그대로, 다시 떼지
// 못하면 추적된 채 세션을 고치고 state는 빈다). 전파 오류는 out.rebase.error다(Warning 로그 —
// 되돌리기는 끝났다).
ROCKS_PREFABEDITOR_API Result<void>
RestorePrefabSessionUnpack(PrefabLevelPlacements& placements, PrefabEditSession& session,
                           PrefabSessionUnpackState& state, PrefabSessionUnpackRestoreResult& out,
                           AssetDiagnostic* failure = nullptr) noexcept;

} // namespace rocks
