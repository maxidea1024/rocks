#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabOverrideIssue.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/PrefabNestedEdit.h>
#include <PrefabEditor/PrefabPlacementSync.h>

// 추적 인스턴스 다시 spawn 공용 부품이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.7·16.18절 —
// PF6e3b 세션 다시 spawn(14-Pf6e3AddedNested.ko.md 15.29.20–15.29.22절)을 옮김). 세션 인스턴스(층
// 더하기·빼기·되돌리기)와 편집기 전파(레벨 배치·세션 인스턴스)가 같이 쓴다: 준비(검사·Settle·
// Capture) → 본문 행 훑기(Level마다 한 번, 인스턴스 여럿) → 인스턴스마다 다시 spawn(파괴·spawn·
// 되돌림·행 다시 잇기·갱신 콜백).
//
// 스레드: 편집기 게임 스레드(World 소유 스레드) 전용이다.
namespace rocks {

// 진단 없는 실패도 failure의 error·asset을 채운다(앞 단계가 채운 진단은 그대로 둔다). 할당 실패는
// 진단 코드를 두지 않는다.
Result<PrefabInstanceId> PrefabEditFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
                                        AssetDiagnosticCode code = {}) noexcept;

// 진단 하나를 issues 끝에 더한다(칸을 늘리지 못하면 Warning 로그 — 편집 결과는 그대로다).
void PushPrefabEditIssue(Array<PrefabOverrideIssue>& issues, AssetDiagnosticCode code,
                         PrefabOverrideEntryKind kind, uint32 entry, const Guid& node,
                         uint32 path = 0) noexcept;

// 배치 기록 사본이다(instanceGuid·baseRevision·transform·prefab·overrides). 오류: 할당 실패.
Result<void> CopyPrefabEditPlacement(const PrefabPlacement& source, PrefabPlacement& out) noexcept;

// 다시 spawn 한 번의 준비 결과다(PreparePrefabRespawn — 모두 상태 불변).
struct PrefabRespawnPrepared {
    explicit PrefabRespawnPrepared(Allocator& allocator) noexcept
        : current(allocator), numbers(allocator), captureIssues(allocator) {
    }

    PrefabLevelPlacements* placements = nullptr;
    PrefabWorld* prefabs = nullptr;
    World* world = nullptr;
    // 추적 항목이다(파괴하면 무효 — RespawnPrefabInstance가 null로 둔다).
    const PrefabInstanceRecord* record = nullptr;
    PrefabInstanceId id;
    // variant 편집 인스턴스인지다(spawn clearUnmatchedEntities).
    bool variant = false;
    // 레벨이 준 인스턴스인지다(World::IsActorFromLevel). 다시 펼쳐도 그대로 잇는다.
    bool fromLevel = false;
    // 바꾸기 전 상태 S(지금 Capture와 지금 원형)다.
    PrefabInstanceEditState current;
    // S의 주소 번호 대응이다(인스턴스 객체 handle → S 주소 번호).
    HashMap<ObjectHandle, uint32> numbers;
    // S Capture 진단이다(호출자 칸에는 끝에서만 붙인다 — 15.29.22절 R1).
    Array<PrefabOverrideIssue> captureIssues;
    // S Capture의 앵커 frame 불일치 root 수다(제자리 갱신 C4 — 16.24.2절).
    uint32 frameMismatches = 0;
};

// 준비다: 편집 World·Editor 구성 검사 → Settle → 추적 항목 → S Capture(numbers·진단 — capture의
// numbers는 무시한다). asset은 로그·진단 주체다. 세션 소속 검사는 부르는 쪽 몫이다. 오류(failure
// 진단): 편집 World·Editor 구성 아님 Unsupported(Error 로그), Settle 오류, 추적 항목 없음
// StaleHandle, CapturePrefabPlacement의 오류.
Result<void> PreparePrefabRespawn(PrefabLevelPlacements& placements, PrefabInstanceId instance,
                                  const PrefabPlacementCaptureInput& capture, bool variant,
                                  AssetId asset, PrefabRespawnPrepared& out,
                                  AssetDiagnostic* failure) noexcept;

// 본문이 다시 spawn할 인스턴스 객체를 가리키는 자리 하나다(15.29.20절 3).
struct PrefabRespawnRow {
    ObjectHandle referrer;
    // 경로 단계는 PrefabRespawnRows::steps에 있다.
    uint32 pathOffset = 0;
    uint32 pathCount = 0;
    // 대상 인스턴스의 자리 번호다(WalkPrefabRespawnRows instances 순번).
    uint32 slot = 0;
    // 그 인스턴스 S의 주소 번호다(1부터 — addresses[번호 - 1]).
    uint32 target = 0;
    bool weak = false;
};

// 본문 훑기 결과다(행, 행 경로 단계, 본문 SoftEntityId 값의 Entity).
struct PrefabRespawnRows {
    explicit PrefabRespawnRows(Allocator& allocator) noexcept
        : rows(allocator), steps(allocator), entities(allocator) {
    }

    Span<const PathStep> PathOf(const PrefabRespawnRow& row) const noexcept {
        return Span<const PathStep>(steps.Data() + row.pathOffset, row.pathCount);
    }

    bool HoldsEntity(const Guid& entity) const noexcept;

    Array<PrefabRespawnRow> rows;
    Array<PathStep> steps;
    Array<Guid> entities;
};

// level 본문(그 Level의 살아 있는 Actor 가운데 추적 인스턴스 Actor도 excluded도 아닌 것과 그 Inner
// — 15.29.22절 M1)을 그래프 저장으로 한 번 훑어(byte는 버림) instances(같은 Level의 준비 결과)의
// 객체를 가리키는 자리를 out에 모은다. 다시 쓸 수 없는 자리(World 부착 구조·Map·Set 단계)와 수집이
// 뺀 인스턴스 객체(번호가 없지만 Outer 사슬에 인스턴스 Actor)는 Warning만 낸다. excluded는 함께
// 파괴될 Actor(addedRoots 합)다. asset은 로그·진단 주체다. 오류(failure): level 밖 인스턴스·두
// 인스턴스가 번호 handle을 나눔 InvalidArgument(Error 로그), 목록·할당 실패, 그래프 저장 오류(Error
// 로그 — 첫 진단).
Result<void> WalkPrefabRespawnRows(World& world, PrefabWorld& prefabs, ObjectHandle level,
                                   Span<PrefabRespawnPrepared* const> instances,
                                   Span<const ObjectHandle> excluded, AssetId asset,
                                   PrefabRespawnRows& out, AssetDiagnostic* failure) noexcept;

// 다시 spawn 입력이다. 포인터는 호출이 돌아올 때까지 산다.
struct PrefabRespawnInput {
    // 로그·진단 주체다(세션 asset 또는 인스턴스 asset).
    AssetId asset{};
    // 함께 파괴할 최상위 Actor다(세션이 더한 Actor — 다음 기록의 추가 노드가 된다).
    Span<const ObjectHandle> addedRoots{};
    // addedRoots NodeGuid 콜백이다(R4 Warning — nodeGuid null이면 건너뜀).
    PrefabNodeGuids guids;
    // 결과 상태의 진단을 끝에서 한 번 붙인다(null이면 Warning 로그 — PrefabInstanceEditInput과
    // 같다).
    Array<PrefabOverrideIssue>* issues = nullptr;
    // 있으면 바꾸기 전 상태 사본(undo 입력)을 받는다.
    PrefabInstanceEditState* before = nullptr;
    // 있으면 실패에도 살아 있는 id(새·되돌린·잃었으면 무효)를 받는다.
    PrefabInstanceId* current = nullptr;
    // 있으면 부순 객체와 새 객체의 짝, 짝이 없는 부순 객체를 받는다(PrefabRebaseResult::replaced·
    // ended — 둘을 함께 준다). 부수지 않고 돌아오면 비어 있다.
    Array<ObjectReplacement>* replaced = nullptr;
    Array<ObjectHandle>* ended = nullptr;
    // 세션 갱신 콜백이다(레벨 인스턴스는 null): old 자리를 next로(무효 = 잃음), 옛 handle 잊기.
    void (*replace)(PrefabInstanceId old, PrefabInstanceId next, void* user) noexcept = nullptr;
    void (*forget)(ObjectHandle handle, void* user) noexcept = nullptr;
    void* user = nullptr;
};

// id가 session의 Variant()·Nested() 원소인지다(variant는 Variant()인지 — PrefabNestedEdit.cpp, 세션
// friend 몫).
bool PrefabSessionContains(const PrefabEditSession& session, PrefabInstanceId id,
                           bool& variant) noexcept;

// input의 세션 갱신 콜백(replace·forget·user)을 session으로 채운다(PrefabNestedEdit.cpp).
void PrefabSessionRespawnHooks(PrefabEditSession& session, PrefabRespawnInput& input) noexcept;

// 준비한 인스턴스 하나를 next 원형·placement 기록(레벨 좌표)으로 다시 spawn한다(15.29.20절 4–8):
// 추적 항목을 id로 다시 찾고(앞 인스턴스의 다시 spawn이 장부를 옮길 수 있다 — 16.20절, 없으면
// StaleHandle) → before 사본 → 인스턴스 Actor·addedRoots 파괴 → Settle → spawn(실패면 S로 되돌림) →
// rows 가운데 slot 행을 살아 있는 인스턴스로 다시 잇기 → 임시 숨김 다시 걸기와 객체 짝 채우기 → R4
// Warning → 갱신 콜백 → 진단 붙이기. nextIssues는 다음 원형 spawn이 성공했을 때만, 되돌리면 S
// Capture 진단을 붙인다. 오류(failure): before 사본·할당 실패(상태 불변), 파괴·Settle 실패(잃음 —
// Error 로그), 다음 spawn 오류(되돌린 뒤 그 오류 — 되돌림도 실패하면 잃음).
Result<PrefabInstanceId>
RespawnPrefabInstance(PrefabRespawnPrepared& prepared, const PrefabRespawnRows& rows, uint32 slot,
                      const PrefabRespawnInput& input, const SharedPtr<const PrefabArchetype>& next,
                      const PrefabPlacement& placement, Span<const PrefabOverrideIssue> nextIssues,
                      AssetDiagnostic* failure) noexcept;

} // namespace rocks
