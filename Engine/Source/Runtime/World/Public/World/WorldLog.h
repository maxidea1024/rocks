#pragma once

#include <Core/Diagnostics/LogCategory.h>

namespace rocks {

// World 모듈의 로그 카테고리다(Docs/Design/LoggingSystem.ko.md 13절). World 수명과 GC 통계를
// 기록한다.
//
// 사용 예:
//   Log::Debug(LogWorld, "World {World} GC cycle reclaimed {Reclaimed} objects", name, count);
inline constexpr LogCategory LogWorld{"World"};

// Tick 등록·의존(선행 순서) 진단이다. "World" 아래 이름이라 SetLevel("World")로 함께 조절된다.
inline constexpr LogCategory LogWorldTick{"World.Tick"};

// 진단 코드다(Docs/Design/EngineRuntime 22.1절). 로그의 {Code} 속성으로 실어 도구가 문구가 아니라
// 코드로 찾게 한다.
// - SubsystemSkippedMissingDependency: 필수 의존이 생성되지 않아 Subsystem을 생략했다(Warning).
// - AutoTickPrerequisiteCycleSkipped: 자동 Tick 간선(부착·프레임워크)이 순환이라 걸지 않았다
//   (Warning).
// - BeginPlayDispatchContractViolated: BeginPlay dispatcher가 DispatchBeginPlay를 부르지 않았거나,
//   두 번 또는 StartPlay 밖에서 불렀다(Error·Warning).
inline constexpr char DiagSubsystemSkippedMissingDependency[] = "SubsystemSkippedMissingDependency";
// - SystemStateRecreateFailed: Component 시스템 상태 다시 만들기(MarkSystemStateDirty)가 실패해 그
// 종류가
//   없는 채로 남았다(Warning — 23.2절).
inline constexpr char DiagSystemStateRecreateFailed[] = "SystemStateRecreateFailed";
// - StaticComponentMoved: Static·Stationary SceneComponent를 게임 World에서 옮기려 해
// 거부했다(Warning —
//   23.3절, UE CheckStaticMobilityAndWarn).
inline constexpr char DiagStaticComponentMoved[] = "StaticComponentMoved";
// - SpawnBlocked: 자리가 막혀 Actor를 만들지 않았다(Warning — Docs/Design/PhysicsModule 5.7절).
inline constexpr char DiagSpawnBlocked[] = "SpawnBlocked";
// - StaticComponentDataChanged: 게임 World에서 초기화 뒤 Static(값에 따라 Stationary도)
//   SceneComponent의 데이터(광원 세기 등)를 바꾸려 해 거부했다(Warning — 24.2.3절, UE
//   AreDynamicDataChangesAllowed).
inline constexpr char DiagStaticComponentDataChanged[] = "StaticComponentDataChanged";
// - ComponentDataLockedInGame: 게임 World에서 초기화 뒤에는 바꿀 수 없는 데이터(광원
//   affectsWorld)를 바꾸려 해 거부했다(Warning — 24.2.3절).
inline constexpr char DiagComponentDataLockedInGame[] = "ComponentDataLockedInGame";

// 스크립트의 RequestDestroy가 거부됐다(World 장부 밖 객체 등 — 반환 값이 없어 Warning으로 알린다).
inline constexpr char DiagRequestDestroyFailed[] = "RequestDestroyFailed";
// - CollisionProfileEntryDropped: 충돌 profile 설정의 의미 오류 항목을 빼고 표를 만들었다(Warning —
//   CollisionData 4절, UE도 로그 뒤 지운다).
inline constexpr char DiagCollisionProfileEntryDropped[] = "CollisionProfileEntryDropped";
// - CollisionProfileMissing: PrimitiveComponent의 충돌 profile 이름이 표에 없어 사용자 지정 값으로
//   해석했다(Warning — 등록 때 한 번, CollisionData 5절).
inline constexpr char DiagCollisionProfileMissing[] = "CollisionProfileMissing";
// - SimulateOnStaticBody: Mobility가 Movable이 아닌 PrimitiveComponent에 simulatePhysics가
//   켜져 있어 Static body로 만들었다(Warning — Docs/Design/PhysicsModule 2.5절, UE
//   BodyInstance.cpp:2697-2700).
inline constexpr char DiagSimulateOnStaticBody[] = "SimulateOnStaticBody";
// - PhysicsOperationWithoutSimulation: 시뮬레이션이 꺼진 PrimitiveComponent에 힘·충격량·토크를
//   줬다. PhysicsOperationWithoutPhysicsCollision: 물리 충돌이 없는(NoCollision·QueryOnly)
//   PrimitiveComponent에 줬다(둘 다 Warning — Release 빌드 밖, Docs/Design/PhysicsModule 7.1.17절,
//   UE WarnInvalidPhysicsOperations).
inline constexpr char DiagPhysicsOperationWithoutSimulation[] = "PhysicsOperationWithoutSimulation";
inline constexpr char DiagPhysicsOperationWithoutPhysicsCollision[] =
    "PhysicsOperationWithoutPhysicsCollision";
// - InvalidBodyValue: body 값 setter(질량·질량 중심·감쇠·각속도 상한·자유도 방식)에 비유한 값·음수·
//   모르는 값이 와서 값을 바꾸지 않았다(Warning — Docs/Design/PhysicsModule 7.1.18절).
inline constexpr char DiagInvalidBodyValue[] = "InvalidBodyValue";
// - BodyShapeUpdateFailed: 형상 값·scale이 바뀌었지만 body 형상을 다시 만들지 못해 이전 형상을
//   두었다(Warning — Docs/Design/PhysicsModule 7.1.5절).
inline constexpr char DiagBodyShapeUpdateFailed[] = "BodyShapeUpdateFailed";
// - WeldFailed: 물리 body를 루트 body에 합치지(weld) 못했거나 weld를 푼 뒤 자기 body를 다시 만들지
//   못했다(Warning — Docs/Design/PhysicsModule 7.1.23절). 합치기 실패면 자기 body로 남는다.
inline constexpr char DiagWeldFailed[] = "WeldFailed";
// - PerPolyWeldUnsupported: per-poly 충돌 SkeletalMeshComponent는 부모 쪽 루트 body에 weld하지 않고
//   자기 body로 남는다. UE는 weld한다(Warning — Docs/Design/PhysicsModule 9.9.1절 PH9e2b2).
inline constexpr char DiagPerPolyWeldUnsupported[] = "PerPolyWeldUnsupported";
// - PerPolyCollisionUnavailable: per-poly 충돌을 켠 SkeletalMeshComponent의 메시에 per-poly 원천이
//   없어(메시 칸 끔·LOD 0을 못 읽음) body 없이 물리 상태를 둔다. physics asset으로 바꾸지 않는다
//   (Warning, 컴포넌트마다 한 번 — Docs/Design/PhysicsModule 9.9.1절 PH9e2b2).
inline constexpr char DiagPerPolyCollisionUnavailable[] = "PerPolyCollisionUnavailable";
// - PerPolySkinningFailed: per-poly 충돌 형상을 지금 pose로 갱신하지 못했다(inverse bind·pose 길이
//   다름, 영향 뼈 범위 밖, 할당·장면 형상 실패). 이전 형상을 둔다(Warning, 연속 실패마다 한 번 —
//   Docs/Design/PhysicsModule 9.9.1절 PH9e2c).
inline constexpr char DiagPerPolySkinningFailed[] = "PerPolySkinningFailed";
// - PhysMaterialUnresolved: body 물리 재질 override를 쓰지 못했다 — World에 해석 접점이 없음, 요청
//   실패, 로드·해석 실패(다른 클래스·범위 밖 값). 실효 재질은 다음 우선순위다(Warning —
//   Docs/Design/ PhysicsModule 7.1.31절 PH7a2).
inline constexpr char DiagPhysMaterialUnresolved[] = "PhysMaterialUnresolved";
// - QueryProfileMissing: Profile 필터 장면 질의의 profile이 World 표에 없어 WorldStatic 채널과
//   모두 Block 응답으로 질의했다(Warning — Docs/Design/PhysicsModule 4.2절, UE
//   World.cpp:2052-2063).
inline constexpr char DiagQueryProfileMissing[] = "QueryProfileMissing";
// - SubobjectAttachDropped: Static 선언 subobject가 Static 아닌 부모에 붙도록 선언되어 부착을
//   끊었다(Warning — Docs/Design/Prefab 10.7절, ERD59, UE AttachToComponent의 Mobility 규칙).
inline constexpr char DiagSubobjectAttachDropped[] = "SubobjectAttachDropped";
// - ComponentFieldClearFailed: 파괴하는 Component를 가리키는 Actor root·선언 subobject 필드를
//   비우지 못했다(Warning — Docs/Design/Prefab 10.7절). 필드가 파괴 대기 객체를 붙잡는다.
inline constexpr char DiagComponentFieldClearFailed[] = "ComponentFieldClearFailed";
// - DestroyNameReleaseFailed: 되살릴 수 있게 파괴한 부분 트리의 이름을 Discard로 놓지
//   못했다(Warning — Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.7절). 이름은 회수 때
//   풀린다.
inline constexpr char DiagDestroyNameReleaseFailed[] = "DestroyNameReleaseFailed";
// - DestroyCleanupDeferred: Tick 안 파괴 정리가 프레임 예산(World::MaxFrameDestroyRounds)을 다 써서
//   남은 항목을 다음 프레임으로 넘겼다(넘김이 시작된 프레임에 Warning — 정리 hook이 파괴를 길게
//   잇는 사슬), 또는 넘김이 끝났다(넘긴 프레임 수 요약 — Info, Docs/Design/EngineRuntime 7.4절
//   ERD102).
inline constexpr char DiagDestroyCleanupDeferred[] = "DestroyCleanupDeferred";
// - DeferredChangesCarried: 스크립트 진입 안 지연 변경의 적용이 round 상한을 다 써 남은 요청을
//   뒤로 넘겼다(넘김 시작에 Warning — 적용이 전환·파괴를 길게 다시 낳는 사슬), 또는 넘김이
//   끝났다(넘긴 횟수 요약 — Info, Docs/Design/EngineRuntime 7.4절 ERD104).
inline constexpr char DiagDeferredChangesCarried[] = "DeferredChangesCarried";
// - DeferredChangeFailed: 지연 변경을 적용 때 대상이 사라진 것 밖의 이유로 적용하지 못했다
//   (Warning — 대상·종류·오류).
inline constexpr char DiagDeferredChangeFailed[] = "DeferredChangeFailed";
// - DeferredChangesDropped: 종료 정리(Shutdown·EndPlay)가 끝날 때 남은 지연 변경을 버렸다(Info
//   — 버린 수, 대상은 어차피 정리됐다).
inline constexpr char DiagDeferredChangesDropped[] = "DeferredChangesDropped";
// 스크립트가 돌아온 뒤에 부를 요청이 한도를 넘어 남았다(World::MaxAfterScriptCalls).
inline constexpr char DiagAfterScriptCallsCarried[] = "AfterScriptCallsCarried";
// - ExternalLifecycleFailed: 외부 instance 수명 통로(스크립트 hook 등)가 기반 오류를 돌려줬다
//   (Warning — 객체·hook·오류, ScriptRuntime 11장 14절 EI3b1a).
//   WorldStats::externalLifecycleFailures.
inline constexpr char DiagExternalLifecycleFailed[] = "ExternalLifecycleFailed";
// - ExternalTickDefaultsInvalid: 외부 클래스 Tick 기본값(Sparks `@tick`)을 쓴 결과가 유효한 Tick
//   설정이 아니라 쓰지 않았다(Warning — 객체·타입, ScriptRuntime 11장 14절 EI3b1d).
inline constexpr char DiagExternalTickDefaultsInvalid[] = "ExternalTickDefaultsInvalid";
// - ExternalLifecyclePendingMisuse: Start 밖의 hook이 Pending을, Awake·생성 중 Enable 밖의 hook이
//   Faulted를 돌려줬다(Error — 통로 계약 위반, Done으로 다룬다).
inline constexpr char DiagExternalLifecycleContract[] = "ExternalLifecycleContract";
// - RestorePositionOutOfRange: 구조 복원의 기록 위치가 Level 배열·Component 목록 밖이라 끝에
//   넣었다(Warning — Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.7절).
inline constexpr char DiagRestorePositionOutOfRange[] = "RestorePositionOutOfRange";
// - RestoreParentDropped: 되살린 Component의 저장된 부착 부모가 이 World 장부의 살아 있는
//   SceneComponent가 아니거나 Mobility 규칙에 어긋나 부착을 비웠다(Warning — 17.7절).
inline constexpr char DiagRestoreParentDropped[] = "RestoreParentDropped";
// - LevelPlacementHookMissing: Level 배치 기록에 묶인 hook이 없는 원소 타입(또는 빈 원소)이 있어
//   펼치지 않았다(Warning — 실패로 센다, Docs/Design/Prefab 14.7절).
inline constexpr char DiagLevelPlacementHookMissing[] = "LevelPlacementHookMissing";
// - LevelPlacementEmptyDropped: 배치 기록 동기화가 빈 원소를 버렸다(Warning — 14.7절).
inline constexpr char DiagLevelPlacementEmptyDropped[] = "LevelPlacementEmptyDropped";
// - ExpandedActorHoldRejected: 펼친 prefab 인스턴스의 Actor(spawnedActors·장부 칸)를 되살릴 삭제로
//   지우려 했다(Error — 인스턴스 단위로 지운다, 14.7절).
inline constexpr char DiagExpandedActorHoldRejected[] = "ExpandedActorHoldRejected";
// - ScopedMovementContract: 묶은 이동 갱신 범위(ScopedMovementUpdate)의 계약 위반이다 — 미루는 범위
//   안의 Immediate(Deferred로 바꾼다), 범위 순서 어긋남, 안쪽 범위가 살아 있을 때 바깥 범위
//   RevertMove, SceneComponent가 아닌 객체, 범위 기록 할당 실패, 컴포넌트를 다시 빌리지 못함(Error
//   — Docs/Design/PhysicsModule 11.3.2절).
inline constexpr char DiagScopedMovementContract[] = "ScopedMovementContract";
// - ScopedBlockingHitDropped: 묶은 이동 갱신 범위의 미룬 막는 hit를 목록에 넣지 못해 잃었다
//   (Warning — 11.3.3절).
inline constexpr char DiagScopedBlockingHitDropped[] = "ScopedBlockingHitDropped";
// - ScopedOverlapDropped: 묶은 이동 갱신 범위의 미룬 겹침 후보를 목록에 넣지 못했다. 범위 끝의
//   전체 갱신이 끝 자리 겹침은 찾지만 지나치기만 한 겹침의 시작·끝은 잃는다(Warning — 11.3.3절).
inline constexpr char DiagScopedOverlapDropped[] = "ScopedOverlapDropped";
// - ScopedRevertReparented: RevertMove가 범위 중 다른 부모로 다시 붙은 컴포넌트의 상대 transform을
//   되돌렸다(새 부모 기준이라 시작 월드 자리가 아니다 — Warning, 11.3.6절, UE도 같은 한계).
inline constexpr char DiagScopedRevertReparented[] = "ScopedRevertReparented";
// - AttachChainBroken: 부착 부모 사슬의 조상을 World에서 빌리지 못했다(장부 어긋남 — Error,
//   SceneComponent::IsAttachedTo, Docs/Design/PhysicsModule 11.4.1절).
inline constexpr char DiagAttachChainBroken[] = "AttachChainBroken";
// - ComponentOverlapUnsupported: ComponentOverlapComponent의 놓는 쪽이 여러 body(skeletal)라 잴 수
//   없다(Warning — UE와 같다, 11.4.2절).
inline constexpr char DiagComponentOverlapUnsupported[] = "ComponentOverlapUnsupported";
// - ComponentQueryTargetMissing: 컴포넌트 대상 질의(LineTraceComponent·ComponentOverlapComponent
//   등)의 (body, 부분)이 물리 장면에 없다(엔진 장부 어긋남 — Error, PhysicsModule 11.2.1절).
inline constexpr char DiagComponentQueryTargetMissing[] = "ComponentQueryTargetMissing";
inline constexpr char DiagAutoTickPrerequisiteCycleSkipped[] = "AutoTickPrerequisiteCycleSkipped";
inline constexpr char DiagBeginPlayDispatchContractViolated[] = "BeginPlayDispatchContractViolated";
// - ReplicationChangeOnClient: 서버에서 받은 Actor의 복제 설정이나 함께 복제할 객체를
//   클라이언트에서 바꾸려 했다(Warning — Docs/Design/GameNetworking 6.23절).
inline constexpr char DiagReplicationChangeOnClient[] = "ReplicationChangeOnClient";
// 레벨 스크립트 규칙(Docs/Design/LevelScript 4.9·11.4절):
// - LevelScriptSpawnRejected: SpawnActor·AdoptActors·RestoreActor에 LevelScript 파생(Error — 편집
//   World SetLevelScript만 만든다).
inline constexpr char DiagLevelScriptSpawnRejected[] = "LevelScriptSpawnRejected";
// - LevelScriptDestroyRejected: 레벨 스크립트 파괴 요청(Warning, instance마다 한 번), World API 밖
//   파괴 복구(Error).
inline constexpr char DiagLevelScriptDestroyRejected[] = "LevelScriptDestroyRejected";
// - LevelScriptCollider: 레벨 스크립트의 PrimitiveComponent(Error).
inline constexpr char DiagLevelScriptCollider[] = "LevelScriptCollider";
// - DuplicateLevelScript·LevelScriptNotInLevel: 편입하는 Level의 레벨 스크립트가 둘 이상이거나
//   levelScript가 그 하나가 아니다(Error — LD5).
inline constexpr char DiagDuplicateLevelScript[] = "DuplicateLevelScript";
inline constexpr char DiagLevelScriptNotInLevel[] = "LevelScriptNotInLevel";

} // namespace rocks
