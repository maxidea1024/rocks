# 엔진 런타임 — 15. Tick 의존성 완성(S7)

[목차](README.ko.md)

## 15. Tick 의존성 완성(S7)

8절 TickScheduler 위에 UE `FTickFunction` 의존 계약을 채운다. 설계일 2026-11-23. UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`.

### 15.1 지금 있는 것과 빈 곳

| 있음 | 없음 |
|---|---|
| 같은 단계 안 DAG, 등록 때 순환 거부(`CycleDetected`) | Component·Fixed·Late hook 사이 의존 API, 의존 제거 |
| Actor 주 Tick(OnTick) 사이 의존(`AddActorTickPrerequisite`, 둘 다 Playing일 때만) | 시작 전(Spawn 직후) 선언, 시작 뒤 단계·priority·interval 변경 |
| Component Tick이 소유 Actor Tick 뒤(자동) | 단계를 넘는 의존, 부착 관계 의존, 엔진 단계 자리(Physics 고정 스텝마다·Physics 끝·LateUpdate 시작) |

### 15.2 UE 5.8 계약

- `AddPrerequisite`는 양쪽이 tick 가능할 때만 간선을 더한다(`E/Private/TickTaskManager.cpp:2481–2495`, Actor·Component 래퍼 `E/Private/Actor.cpp:841–855`, `E/Private/Components/ActorComponent.cpp:2617, 2625`). 등록 전에도 선언할 수 있고 등록 때 그대로 쓴다.
- 실행 큐잉은 선행을 깊이 우선으로 먼저 넣는다. 등록 안 된·꺼진·cooldown 중인 선행은 무시한다. 이번 프레임에 방문했지만 아직 큐에 없으면 순환으로 보고 Warning을 남긴 뒤 그 간선만 무시한다(`TickTaskManager.cpp:2622–2707`, 2655–2663).
- 선행이 더 늦은 tick group이면 의존하는 쪽을 그 그룹으로 늦춘다(demotion). 늦춘 결과가 `TG_StartPhysics`·`TG_EndPhysics`면 다음 그룹으로 더 민다(`TickTaskManager.cpp:2674–2684, 136–145`).
- Actor → Component 기본 의존은 **없다**(`ActorComponent.cpp:1739–1753, 1800–1818`). 대신 SceneComponent를 부착하면 자식 Tick에 부모 Tick 선행을 더하고 떼면 뺀다(`E/Private/Components/SceneComponent.cpp:2490–2491, 2702`).
- 실행 중 새로 등록된 Tick은 현재 그룹이 끝난 뒤 다음 그룹 문맥으로 실행한다(`TickTaskManager.cpp:1684–1690, 2133–2164`).
- `SetTickGroup`·`SetTickInterval`·우선순위는 실행 중에도 바꿀 수 있다.

### 15.3 Rocks 계약

**의존 API.** 의존의 한쪽은 `TickPoint{object handle, hook}`이다(스케줄러 내부의 `TickTarget`과 구분). hook은 `TickHook::Update`(OnTick)·`Fixed`(OnFixedTick)·`Late`(OnLateTick)다. 간선마다 출처(`TickEdgeSource` — `User`·`Attachment`·`Framework`·`Target`·`Timing`)를 비트로 두고, 모든 출처가 떼면 간선이 없어진다. `Target`은 움직이는 대상을 읽는 기능이 거는 자동 간선이다(대상을 옮기는 것을 먼저 — MotionWarping 2.2절). `Framework`와 나눠, 대상을 바꿀 때 프레임워크가 건 같은 간선을 떼지 않는다. `Timing`은 다른 컴포넌트의 시간을 따르는 기능이 거는 자동 간선이다(AnimationComposition 6.12.3절). 기억해 둔 간선은 `Attachment`, `Framework`, `Timing`, `Target`의 차례로 다시 건다.

```cpp
// World 공개 API(S7b, World.h). 대상은 Actor·Component 어느 쪽이든 된다.
Result<void> AddTickPrerequisite(TickPoint dependent, TickPoint prerequisite,
                                 TickEdgeSource source = TickEdgeSource::User) noexcept;
Result<void> RemoveTickPrerequisite(TickPoint dependent, TickPoint prerequisite,
                                    TickEdgeSource source = TickEdgeSource::User) noexcept;
Result<void> SetTickPhase(ObjectHandle object, TickPhase phase) noexcept;   // OnTick 단계
Result<void> SetTickPriority(ObjectHandle object, int32 priority) noexcept;
Result<void> SetTickInterval(ObjectHandle object, double seconds) noexcept;
Result<TickPhase> GetTickEffectivePhase(TickPoint point) const noexcept;
```

옛 `AddActorTickPrerequisite`(Actor OnTick끼리, 둘 다 시작한 뒤에만)는 이 API로 바뀌었다.

- **시작 전 선언(ERD5).** Constructed·Initialized 객체에도 선언할 수 있다. World가 모든 선언을 **선언 그래프**(TickTarget 사이 간선, 등록 여부와 무관) 하나에 두고 호출 시점에 그 그래프에서 순환을 검사한다(ERD2와 같은 시점). 양쪽이 등록되는 시점(OnStart 직후 등록)에 TickScheduler 간선으로 옮긴다. 한쪽이 끝내 등록되지 않으면 간선은 효력이 없다(UE의 "등록 안 된 선행 무시"와 같다). 해당 hook을 TickSettings에서 켜지 않은 대상은 `InvalidArgument`다(UE `bCanEverTick` 검사). 판정은 선언 시점의 설정이므로 hook은 생성자에서 정한다. 객체가 파괴되면 그 선언을 지우고, 다른 선언에 남은 참조는 다음 선언·등록 때 지운다.
- **꺼진 선행(ERD4).** 꺼졌거나(`SetTickEnabled(false)`) interval 대기 중인 선행은 실행만 건너뛰고 순서 간선은 남는다. 같은 단계 안은 순차 실행이라 UE의 "무시"와 관찰 결과가 같다. 단계를 넘는 경우는 다르다: UE는 꺼지거나 cooldown 중인 선행을 늦춤 계산에서도 뺀다(`TickTaskManager.cpp:2668–2674`). Rocks는 실효 단계를 프레임 시작에 정적으로 정하므로 선행이 꺼져 있어도 의존하는 쪽은 늦춰진 단계에 남는다(문서화된 차이 — 단계가 프레임마다 흔들리지 않는다).
- **단계를 넘는 의존(ERD3).** TickScheduler는 단계와 상관없이 모든 간선을 **한 그래프**에 둔다(지금의 같은 단계 제한을 없앤다). 순환 검사(`Reaches`)도 전체 그래프에서 한다. 항목마다 요청 단계(`TickSettings::phase`)와 **실효 단계**를 두고, 실효 단계 = max(요청 단계, 모든 선행의 실효 단계)를 전체 그래프 위상 순서로 계산한다(UE demotion). 선행이 더 이른 단계인 간선도 지우지 않는다 — 나중에 선행이 늦춰지거나 단계가 바뀌면 계산에 다시 쓰인다. 같은 실효 단계 안의 간선만 실행 순서 정렬에 쓰인다.
  - 반영 시점: 간선·요청 단계가 바뀌면 표시만 하고 **프레임의 첫 단계 실행 전**(`TickPhaseFrame::frameIndex`가 바뀐 첫 `RunPhase` — `BeginFrame` 호출 여부와 무관해 hook 안에서 `BeginFrame`을 불러도 같은 프레임에 다시 계산하지 않는다)에 실효 단계를 다시 계산해 항목을 단계 배열 사이로 옮긴다. 재계산의 할당이 실패하면 그 프레임은 이전 실효 단계로 실행하고(상태는 바뀌지 않는다) 다음 프레임에 다시 계산하며 `TickStats::phaseRecomputeFailures`에 센다. 그 프레임의 첫 단계 전에 생긴 변경(시작 처리에서 등록된 항목의 선언 포함)은 그 프레임에, 단계가 하나라도 실행된 뒤의 변경은 다음 프레임에 반영된다. 단계 경계에서 옮기면 한 프레임에 두 번 실행되거나 빠질 수 있어서다.
  - Physics(고정 스텝)는 늦춤 대상이 아니다. Fixed hook(요청 단계 Physics)과 다른 hook 사이 간선은 고정 스텝 횟수가 달라 뜻이 없으므로 `InvalidArgument`다. 그래서 Update·Late hook의 실효 단계는 Physics가 될 수 없다(계산 결과가 Physics면 PostPhysics — UE도 Start/EndPhysics를 건너뛴다).
  - 해제된 선행 handle은 순서 재구성뿐 아니라 `AddPrerequisite`와 실효 단계 재계산에서도 지운다(단계를 넘는 간선은 선행이 해제돼도 dependent의 단계가 재구성되지 않을 수 있다).
  - 한계(성능): 의존 수(`dependents`)가 단계를 넘는 의존도 세므로, 다른 단계에만 의존 항목이 있는 선행을 해제해도 자기 단계를 재구성한다. 늦춰진 항목이 하나라도 있으면 의존 항목이 있는 선행의 해제가 다음 프레임에 전체 재계산(O(항목 + 간선))을 부른다. 생성·파괴가 잦은 장면에서 비용이 보이면 단계별 의존 수와 늦춤 출처 추적으로 좁힌다.
  - hook별 실효 단계: Fixed는 Physics만, Update·Late는 Physics를 뺀 어느 단계든 될 수 있다(예: LateUpdate 선행을 가진 Update hook은 LateUpdate에서, PreRender 선행을 가진 Late hook은 PreRender에서 실행). `IsValidTickSettings`는 사용자가 정한 요청 단계만 검사한다.
- **순환(ERD2).** 사용자 호출이 순환을 만들면 지금처럼 `CycleDetected`로 거부한다(UE는 실행 때 Warning 후 무시한다 — 원인 호출에서 실패하는 쪽이 진단이 쉽다). 엔진이 자동으로 거는 간선(부착·Controller→Pawn)이 순환을 만들면 그 간선만 걸지 않고 Warning을 남긴다(UE와 같은 결과).
- **건너뛴 자동 간선(ERD254).** 순환이라 걸지 않은 자동 간선은 World가 기억한다. 의존을 떼거나 객체가 없어졌으면, 다음 단계를 시작하기 전에 이제 순환이 아닌 것을 건다. 그 단계의 순서부터 듣고, 단계를 넘는 간선이면 다음 프레임부터 듣는다. 떼는 자리에서 바로 걸지 않는 까닭은 다시 붙이는 도중이기 때문이다. 옛 부모를 떼고 새 부모를 걸기 전에 옛 간선이 먼저 걸리면 부착의 순서를 잃는다. 둘 가운데 하나만 걸 수 있으면 부착이 이긴다. 사용자 간선을 걸 때도 먼저 다시 건다. 걸다가 메모리가 모자라면 다음 단계에서 다시 건다. 부착이나 따라가는 대상을 한 프레임 안에서 뒤집으면 새 간선이 아직 남은 옛 간선과 잠깐 순환하는데, 그대로 버리면 순서가 영영 돌아오지 않는다. UE는 간선을 모두 갖고 있다가 프레임마다 순환을 보므로 저절로 풀린다. 기억한 것도 같은 출처로 떼면 없어진다. 경고는 기억할 때 한 번이다. 기억한 것이 없으면 비용이 없고, 있어도 간선이 없어진 단계에서만 기억한 수만큼 본다. 사용자 간선은 거부한 것이므로 기억하지 않는다.
- **자동 간선(ERD1).** Component Tick이 소유 Actor Tick 뒤에 오는 지금의 자동 간선을 **없앤다**. 8절은 이것이 "UE의 기본 순서와 같다"고 적었으나 UE에는 그런 기본이 없다(15.2절). 대신 UE처럼 SceneComponent 부착 때 자식의 각 hook에 부모의 같은 hook 선행을 걸고 떼면 뺀다. 같은 단계의 Actor·Component 순서는 (priority, 등록 순서)를 따른다. 시작 처리가 Actor Tick을 Component Tick보다 먼저 등록하므로(`WorldStarts.cpp:128`·`:142`) 같은 priority면 간선이 없어도 지금처럼 Actor가 먼저다. 달라지는 것은 Component가 더 작은 priority로 Actor보다 앞설 수 있게 된다는 점이다.
- **실행 중 변경(ERD6).** priority·interval 변경은 즉시 기록하고 그 단계의 다음 경계에서 반영한다(실행 중 배열을 바꾸지 않는 8절 규칙). 단계 변경은 단계를 넘는 간선과 같이 다음 프레임 시작에 반영한다. interval 변경은 누적을 0으로 되돌린다. Physics로 바꾸거나 Physics에서 다른 단계로 바꾸는 것은 `InvalidArgument`다(hook 종류가 바뀌는 것이라서).
- **실행 중 새 등록.** 지금처럼 다음 단계 경계에서 반영한다(UE NewlySpawned와 같은 결과 — 현재 단계가 이미 지났으면 다음 프레임).

### 15.4 엔진 단계 자리(ERD7)

사용자 등록이 아닌 엔진 단계를 단계 경계에 고정 순서로 둔다. World가 소유하는 `EngineStage` 콜백 표이며, 모듈(물리·애니메이션·Gameplay)이 World 생성 때 등록한다.

| 자리 | 순서 | UE 대응 |
|---|---|---|
| 시계 진행 뒤, 네트워크 수신 앞(Plume PUD567) | `WorldSubsystem::OnFrameBegin(World&, const TickContext&)`를 subsystem마다 초기화 차례로 부른다(엔진 단계 콜백이 아니라 subsystem hook — 기본은 아무것도 안 함). 문맥 phase는 PrePhysics다. pause 중·Initialized 프레임에도 돌고, 편집 프레임에는 돌지 않는다. 이 안에서는 객체를 만들거나 파괴하지 않는다 | UE `FWorldDelegates::OnWorldTickStart`(`LevelTick.cpp:1522` — `BroadcastTickDispatch` `:1574` 앞) |
| 시계 진행 뒤, 시작 처리 앞(ERD102) | `ScriptInput` 스크립트 입력 batch(문맥 phase PrePhysics) | UE에는 스크립트 단계 자리가 없다(Blueprint는 tick 함수 안에서 돈다). 입력 처리 `PlayerController::TickActor`는 TG_PrePhysics 안 |
| 각 tick 단계 시작과 끝(Plume PUD568) | 시작: `WorldSubsystem::OnPhaseBegin(World&, const TickContext&)`를 그 단계의 엔진 단계(CrowdUpdate·ScriptResume·Timers 등)·tick보다 앞에서 부른다. Physics는 프레임에 한 번, 첫 고정 스텝 앞이다. 끝: `OnPhaseEnd`를 그 단계 tick 뒤(Physics는 PhysicsResults·SkeletalPhysicsFinalize 뒤)에서 부른다. 둘 다 subsystem마다 초기화 차례, 변경 창 안(객체 만들기·파괴 가능), pause 중에도 돌고 편집 프레임에는 돌지 않는다 | UE Niagara World 관리자 tick 함수는 tick 그룹마다 `bHighPriority`로 그룹 맨 앞에서 돈다(`NiagaraWorldManager.cpp:459`, `EngineBaseTypes.h:226`) |
| PrePhysics 단계 시작(시작 처리 뒤, PrePhysics tick 앞, ERD121) | `CrowdUpdate` crowd 계산(문맥 phase PrePhysics — [내비게이션](../Navigation/07-Crowd.ko.md) 7.6절 NV7b2) | UE 내비 시스템 Tick(crowd `UCrowdManager::Tick` 포함)이 `TG_PrePhysics` 앞(`LevelTick.cpp:1646` 대 `:1750`) |
| Physics 단계의 고정 스텝마다(그 스텝의 사용자 Fixed hook 뒤) | `PhysicsSimulate` 물리 진행 | 스텝마다: UE async 물리 `FAsyncPhysicsTickCallback`(step 직전 사용자 async tick — `PhysScene_Chaos.cpp:145–157`) 뒤 `AdvanceAndDispatch_External`(`PhysicsCore/Private/ChaosScene.cpp:363–386`). UE 동기 모드는 프레임에 한 번 `TG_StartPhysics` → `StartPhysicsSim`(`PhysLevel.cpp:239–245`)·`StartFrame`(`:215–223`) |
| Physics 단계의 고정 스텝마다(그 스텝의 사용자 Fixed hook 앞, ERD102) | `ScriptFixedResume` 스크립트 고정 재개(그 스텝 문맥 — `PhysicsSimulate`와 같다) | 없음(위와 같다) |
| Physics 단계 끝(고정 스텝 뒤, 프레임에 한 번) | (1) `PhysicsResults` 물리 결과 반영 → (2) `SkeletalPhysicsFinalize` | `TG_EndPhysics`(8절 표) |
| PostPhysics 단계 시작(PostPhysics tick 앞, ERD102) | `ScriptResume` 물리 이벤트 batch → 스크립트 재개(phase PostPhysics) | 없음. UE 충돌 통지는 물리 결과 동기화(TG_EndPhysics 쪽)의 이벤트 처리 `FPhysScene_Chaos::HandleCollisionEvents` → `DispatchPendingCollisionNotifies` → `DispatchPhysicsCollisionHit`(`PhysScene_Chaos.cpp:1133–1214`) |
| LateUpdate 단계 시작 | (1) `Timers` 타이머·LifeSpan(17.5절) → (2) `TickableSubsystems`(16.5절) → (3) `CameraUpdate`(20.6절) | `LevelTick.cpp:1778–1883`: PostPhysics 뒤 타이머 → tickable → `UpdateCameraManager` → PostUpdateWork |
| PreRender 끝(시스템 상태 다시 만들기·파괴 정리·우회 파괴 복구 정리 뒤, `ScriptFrameEnd` 앞 — Plume PUR19) | `WorldSubsystem::OnFrameEnd(World&, const TickContext&)`를 subsystem마다 초기화 차례로 부른다(엔진 단계 콜백이 아니라 subsystem hook — 기본은 아무것도 안 함). pause 중·Initialized 프레임에도 돈다. 이 안에서는 객체를 만들거나 파괴하지 않고 수명 hook도 돌지 않는다(그 프레임 정리가 끝났다). 쓰는 곳: Plume 비동기 충돌 질의([Plume](../Plume/09-DataPorts/09.22-Pu8g5CollisionQueryPort.ko.md) 9.22.4절) | `FWorldDelegates::OnWorldPostActorTick`(모든 tick 그룹 뒤 — Niagara World 관리자)과 그 뒤 `FinishAsyncTrace`(`LevelTick.cpp:1870–1915`). UE는 Actor 파괴가 그 자리에서 body를 없애므로 Rocks는 파괴 정리 뒤에 둔다 |
| PreRender 끝(`ScriptFrameEnd` 뒤, GC 조각 앞, ERD169) | `LevelStreaming` 레벨 편입(문맥 phase PreRender — [레벨 패키지](../LevelPackage/03-SaveLoad.ko.md) 3.3절 LP5b) | UE는 레벨 편입(`UWorld::UpdateLevelStreaming` → `AddToWorld`)을 World Tick 밖, `UGameEngine::Tick`의 World Tick 뒤에서 한다(`GameEngine.cpp:1955`·`:2078`, 5.8.4 `f45729c0`) — Actor tick·hook 안이 아니다. `UWorld::Tick` 안의 `InternalUpdateStreamingState`(`LevelTick.cpp:1865`)는 스트리밍 상태만 갱신한다 |

- 자리마다 등록은 최대 하나이고(중복은 `AlreadyExists`), 비어 있으면 건너뛴다. 콜백은 `World::SetEngineStage(stage, function, user)`로 두고 World `Shutdown`이 모두 비운다. 콜백이 받는 `TickContext`는 그 프레임의 delta·pause 정보이며 `handle`·`fixedStepIndex`는 비어 있다. 단 `PhysicsSimulate`는 그 고정 스텝의 문맥이다(`deltaSeconds`·`unscaledDeltaSeconds` = 고정 스텝 길이, `fixedStepIndex` = 그 스텝 번호, `fixedStepCount` = 그 프레임의 고정 스텝 수 — 사용자 Fixed hook과 같다, 물리 kinematic 목표 나눔 [PMD34](../PhysicsModule/09-Ragdoll/09.04-SceneExtension.ko.md)). 고정 스텝이 0번인 프레임은 `PhysicsSimulate`가 돌지 않고, pause 중에는 고정 스텝이 없으므로 돌지 않는다(디버그 단일 스텝 프레임은 한 번 — 8절). 진단 시간(`WorldStats::engineStageNanoseconds`)은 모든 자리에서 마지막 Tick 안 실행의 합이다(그 프레임에 돌지 않은 자리 — 0번 스텝 프레임의 PhysicsSimulate, pause 중 CameraUpdate — 는 0). World는 WorldKind로 거르지 않는다. Editor·Preview World에서 step을 돌지 않게 하는 것은 등록 주체(Physics 모듈)가 Game·Tryout World에만 등록하는 것이다([물리 모듈](../PhysicsModule/03-Stepping.ko.md) 3.1절). Physics 끝 두 단계는 고정 스텝이 0번인 프레임과 pause 중에도 프레임마다 한 번 돈다(pause 판단은 `context.paused`로 콜백이). 콜백 안에서 Spawn·Destroy·의존 선언 같은 World API를 부를 수 있다(Spawn은 다음 프레임 시작, Destroy는 곧바로 Tick에서 빠진다 — 단 스크립트 진입 안의 파괴·활성 전환은 그 콜백 끝에 적용한다, 7.4절 ERD104). 콜백은 `Result`를 돌려주며 실패는 그 프레임 Tick 실패로 집계한다(6절 Tick 실패 요약).
- **레벨 편입 자리(ERD169).** `LevelStreaming`은 그 프레임의 수명 hook·파괴 정리·`ScriptFrameEnd`가 모두 끝난 뒤다. 이 자리 콜백 안에서는 `World::AdoptLevel`을 받는다(World가 그 자리의 hook 깊이를 기록한다 — `ScriptFrameEnd`의 `EndActorsForRegeneration`과 같은 꼴). Tick의 다른 곳(Actor·Component Tick, tickable Subsystem `OnTick`, 다른 엔진 단계)에서 편입하면 그대로 `Busy`다(29.2절). 그래서 Tick으로 진행하는 비동기 레벨 로더(`LevelLoader`)는 `OnTick`에서 편입 전 단계(에셋 준비·본문 읽기·해석·검증)를 넘기고 편입만 이 자리에서 한다. 편입은 이 자리에서 수명 hook을 돌린다(등록 hook·PreAwake·Awake·Enable, 외부 Awake·Enable, LevelScript — 29.2절 6). 편입한 Actor의 시작(OnStart)은 다음 프레임 시작 처리다(Rocks Spawn 규칙 7.2절). UE와 다르다: UE는 `AddToWorld` → `ULevel::RouteActorInitialize`가 World가 BeginPlay했으면 그 자리에서 `DispatchBeginPlay(bFromLevelStreaming)`를 부른다(`Level.cpp:3895–3910`) — Rocks는 시작을 한 곳(시작 처리)에 모은다. 이 자리 hook이 요청한 파괴는 다음 프레임 정리 몫이고(그 프레임 파괴 정리·`ScriptFrameEnd`는 이미 지났다), 스크립트 지연 변경은 이 콜백 끝(7.4절 ERD104 창)에 적용된다. 스크립트 reload 경계·frame end 통지는 이 hook보다 앞이므로 이 hook이 남긴 프레임 끝 요청은 다음 프레임 `ScriptFrameEnd` 몫이다. pause 중에도, World가 Initialized(BeginPlay 전)인 프레임에도 돈다. 자리 등록은 다른 자리와 같다(하나 — `LevelLoader`가 `Initialize`에서 두고 `Deinitialize`에서 비운다). 버린 대안: `TickableSubsystems` 자리에서 편입을 받는 것 — LateUpdate tick 도중 Actor 묶음을 등록·시작해 그 프레임 tick 목록과 수명 순서가 섞인다. World Tick 밖(엔진 루프)에서 편입 — World 혼자(Tryout·도구·시험) Tick할 때 진행 주체가 없다.
- 스크립트 자리 넷(ERD102, [스크립트 런타임](../ScriptRuntime/11-EI3-Plan.ko.md) 14절 EI3a — 다섯째 `ScriptStarted`는 [44.2절](44-NetworkWorld.ko.md))의 넷째 `ScriptFrameEnd`는 PreRender 끝의 파괴 정리와 우회 파괴 복구 정리(7.4절) 뒤, GC 조각 앞이다(문맥 phase PreRender — 스크립트 프레임 끝 지연 요청·reload 경계). 우회 복구와 그 정리는 이 개정에서 GC 조각 밖, `ScriptFrameEnd` 앞으로 옮긴다. 그래서 그 뒤에는 그 프레임에 수명 hook이 돌지 않는다 — 다만 `LevelStreaming`(ERD169) 편입이 부르는 hook은 예외다(위 레벨 편입 자리 문단의 결과). 자리 하나가 실패해도 뒤 자리는 그대로 돈다. `ScriptInput`은 시작 처리 앞이므로 그 안에서 Spawn한 Actor는 같은 프레임 시작 처리에서 OnStart를 받는다(7.2절 "다음 프레임 시작"은 Spawn 뒤 첫 시작 처리이고, 콜백이 끝난 뒤라 재진입이 아니다). 네 자리는 pause 중에도 돌며 판단은 `context.paused`로 콜백이 한다. `ScriptFixedResume`은 고정 스텝이 있을 때만 돈다(`PhysicsSimulate`와 같다). `CrowdUpdate`(ERD121)도 pause 중에 돌며 판단은 콜백이 한다(Navigation은 pause 중 계산하지 않는다). World가 Initialized(BeginPlay 전)인 프레임에도 돈다. `ScriptFrameEnd` 콜백이 요청한 파괴는 다음 프레임 정리 몫이다. 엔진 단계 콜백 하나하나와 각 phase dispatch는 스크립트 진입 안 변경 지연의 창이다(7.4절 ERD104 — 그 안의 스크립트 요청은 그 콜백·phase 끝에 적용한다).
- 물리 장면의 미룬 kinematic 갱신(skeletal `deferKinematicBoneUpdate` — [물리 모듈](../PhysicsModule/09-Ragdoll/09.09a-DeferredItemsLater.ko.md) 9.9.6절)은 엔진 자리가 아니라 World가 직접 반영한다(`World::FlushDeferredKinematicUpdates`): Physics 단계에 들어갈 때 고정 스텝 루프 전에 한 번(pause 중 제외 — UE TG_StartPhysics), 그리고 고정 스텝마다 사용자 Fixed hook 뒤 `PhysicsSimulate` 앞에 한 번이다. Tick 시작부터 루프가 끝날 때까지 `World::FramePhysicsPending()`이 참이다(부모에서 전해진 이동은 이때만 미룬다).
- pause 중에는 `Timers`(게임 시계가 멈춤)·`TickableSubsystems`(16.5절)가 pause 정책을 따르고, `CameraUpdate`는 실행하지 않는다. UE는 pause 중 `!bIsPaused || ShouldPerformFullTickWhenPaused()`일 때만 `UpdateCameraManager`를 부른다(`LevelTick.cpp:1844–1851`, 기본 거짓). 디버그 단일 스텝 프레임은 pause가 아닌 것으로 본다(8절).
- 네트워크 자리 여섯(`NetReceive`·`NetReconcile`·`NetInterpolate`·`NetStepBegin`·`NetStepEnd`·`NetSend`)과 고정 스텝마다의 `PhysicsResults`는 [44.2·44.3절](44-NetworkWorld.ko.md)이 더한다. `NetReceive`(가장 앞, `ScriptInput` 앞)와 `NetSend`(가장 뒤)는 구현했고 나머지는 설계만이다.

### 15.5 시험(완료 조건)

- hook 세 종류 × Actor·Component 조합의 의존 순서, 의존 제거 뒤 원래 순서 복귀(재구성 결과 = 처음부터 정렬한 결과).
- 시작 전 선언: Spawn 직후 선언 → 시작 뒤 순서 보장, 한쪽 미등록이면 무효, 시작 전 선언끼리의 순환을 호출 시점에 거부.
- 늦춤: PrePhysics 대상이 PostPhysics 선행을 가지면 다음 프레임부터 PostPhysics에서 그 뒤에 실행(같은 프레임에 두 번 실행·누락 없음), 선행 제거 뒤 다음 프레임에 PrePhysics로 복귀, 전이 늦춤, 늦춤 뒤 역방향 간선의 순환 거부(단계를 넘는 순환), Fixed↔Update 의존 거부, Update hook의 LateUpdate·Late hook의 PreRender 늦춤.
- 순환: 사용자 호출 거부, 자동 간선은 Warning과 함께 생략. 막던 간선을 떼거나 그 객체를 없애면 걸린다. 걸리기 전에 뗀 것은 걸리지 않는다.
- 부착 의존: 부착·떼기·다시 붙이기, 부모 파괴 뒤 자식 실행.
- 실행 중 변경: 단계·priority·interval 변경이 다음 경계에 반영, 실행 중 배열 불변.
- 엔진 단계: 자리 순서, 중복 등록 거부, 실패 집계, pause 중 동작(Camera 생략, 단일 스텝 프레임은 실행). 고정 스텝마다 자리: 스텝 문맥(고정 스텝 길이·스텝 번호 = 그 스텝 Fixed hook과 같음), 0번 스텝 프레임·pause 중 없음, 단일 스텝 한 번, 스텝마다 실패 집계(첫 오류가 프레임 결과), 진단 시간 0(돌지 않은 프레임).
- 무작위 연산(등록·해제·의존 추가·제거·단계·priority 변경)의 매 프레임 실행 순서가 처음부터 계산한 기준 모형과 같다(증분 경로 대조), hook 안 변경·고정 스텝 사이 재계산 없음·할당 실패 뒤 재시도·해제된 선행이 쌓이지 않음.
- 8절의 기존 TickScheduler 시험은 그대로 통과한다(자동 Actor→Component 간선을 쓰던 시험은 ERD1에 맞게 고친다).

### 15.6 보조 Tick 항목(ERD148 — 천 시뮬레이션 CXR9)

설계일 2026-12-16. [천 시뮬레이션](../ClothSimulation/13-CX7Component/13.02-CX7aTickFunctions.ko.md) 13.2절(CX7a)이 요청했다. 천 시작·합류 항목(4.2절)을 Component 주 Tick과 다른 단계에 두려면 Component 하나가 hook 셋 밖의 Tick 항목을 더 가져야 한다.

**UE 5.8.** Component는 `PrimaryComponentTick` 밖에도 `FTickFunction` 멤버를 더 가질 수 있다.

- 쓰임: SkeletalMeshComponent `ClothTickFunction`(`TG_PrePhysics` 시작, `TG_PostPhysics` 끝)·`ClothEndTickFunction`(`TG_LastDemotable`)·`EndPhysicsTickFunction`(`TG_EndPhysics`)(`E/Private/Components/SkeletalMeshComponent.cpp:452–465`). CharacterMovementComponent Pre·PostPhysics tick(`CharacterMovementComponent.cpp:607–640`).
- 등록·해제: `SetupActorComponentTickFunction`(`E/Private/Components/ActorComponent.cpp:1739–1753` — `bCanEverTick`이고 템플릿이 아니면 소유 Level에 등록)과 `UnRegisterTickFunction`.
- 하위 클래스의 끼어드는 자리:
  - 가상 함수 `RegisterComponentTickFunctions(bool)`(`:1800–1818` — BeginPlay 등록과 해제 때 불린다). SkeletalMeshComponent는 이것을 재정의해 천 항목을 등록한다.
  - 가상 함수 `SetComponentTickEnabled`(`:1755–1761` — 주 Tick만 켜고 끈다). SkeletalMeshComponent는 이것을 재정의해, 주 Tick을 끌 때 천 항목 둘을 해제한다(`SkeletalMeshComponent.cpp:748–758`).
- 의존: `AddPrerequisite(object, tickFunction)`는 주 Tick과 같은 규칙이다(15.2절).
- pause: `bTickEvenWhenPaused` 기본은 거짓이다.

**Rocks 계약(ERD148).**

- **자리.** Component 하나에 보조 항목 최대 `ComponentTickFunctionCount`(4)개를 둔다. 번호는 0–3이다.
  - 클래스가 생성자에서 쓸 번호를 선언한다: `DeclareTickFunction(function)`. UE `bCanEverTick`과 같다. 저장하지 않는 코드 값이다.
  - 의존 선언의 판정(15.3절 — 켜지 않은 hook은 `InvalidArgument`)은 이 선언으로 한다.
  - Actor에는 보조 항목이 없다(필요해지면 같은 방식으로 더한다).
- **의존 지점.** `TickHook`에 `Function0`–`Function3`을 더한다. 도우미 `TickFunctionHook(function)`이 번호를 hook으로 바꾼다.
  - `TickPoint{component, TickFunctionHook(n)}`는 15.3절 API 전부(`AddTickPrerequisite`·`RemoveTickPrerequisite`·`GetTickEffectivePhase`)에 그대로 쓴다.
  - 시작 전 선언(ERD5)·순환 거부(ERD2)·늦춤(ERD3)도 hook과 같다.
  - 보조 항목은 가변 단계 항목이라 Fixed hook과의 의존은 `InvalidArgument`다.
- **설정.** `TickFunctionSettings{phase, priority, intervalSeconds, tickWhenPaused}`. 기본은 PrePhysics·0·0·거짓이다(UE `FTickFunction` 기본과 같다 — pause 중 멈춤).
  - phase는 PrePhysics·PostPhysics·LateUpdate·PreRender 중 하나다. Physics는 안 된다: 고정 스텝 보조 항목은 UE에도 없다.
  - interval은 0 이상 유한이다.
  - 설정은 등록할 때 정한다. 바꾸려면 해제한 뒤 다시 등록한다. 선언한 의존은 남아 다시 걸린다(ERD5).
- **World API.**

```cpp
// 보조 항목 하나를 등록한다. component는 이 World의 Playing Component(소유 Actor도 Playing)다.
Result<void> RegisterTickFunction(ObjectHandle component, uint8 function,
                                  const TickFunctionSettings& settings) noexcept;
// 등록을 푼다. 등록돼 있지 않으면 NotFound다.
Result<void> UnregisterTickFunction(ObjectHandle component, uint8 function) noexcept;
bool IsTickFunctionRegistered(ObjectHandle component, uint8 function) const noexcept;
```

- **오류.** `RegisterTickFunction`의 오류는 다음과 같다. 실패하면 아무것도 바꾸지 않는다.

| 경우 | 오류 |
|---|---|
| 이 World의 Component가 아님 | `StaleHandle` |
| Component나 소유 Actor가 파괴 대기 | `Destroyed` |
| 번호 ≥ 4, 선언하지 않은 번호, 잘못된 설정 | `InvalidArgument` |
| Component나 소유 Actor가 아직 Playing이 아님(시작 전) | `NotReady` |
| 이미 등록됨 | `AlreadyExists` |
| 할당 실패 | `OutOfMemory` |

Tick·hook 안에서도 부를 수 있다. 반영 시점은 8절 새 등록과 같다: 다음 단계 경계부터이고, 지금 단계가 이미 지났으면 다음 프레임이다. 실행 중 해제는 즉시다(남은 실행에서 빠진다).
- **실행.** 가상 함수 `Component::OnTickFunction(uint8 function, const TickContext& context)`를 부른다(기본은 아무것도 하지 않는다).
  - 건너뛰는 조건은 OnTick과 같다: Component가 Playing·활성이 아니거나 소유 Actor가 Playing·활성이 아니면 건너뛴다.
  - 스크립트 통로 Tick은 없다(C++ 전용).
- **켜짐.** 보조 항목은 Component 활성(Enable·Disable)과 Start 보류(EI3b1a)를 따른다.
  - 주 Tick 켜짐(`SetTickEnabled`)과 스크립트 Tick 중지(`StopExternalTicks`)는 보조 항목에 영향이 없다. UE `SetComponentTickEnabled`도 주 Tick만 바꾼다.
  - 주 Tick과 함께 끄려면 아래 hook에서 하위 클래스가 해제한다.
- **hook 둘.**
  - `virtual void OnRegisterTickFunctions() noexcept`: Component가 Tick에 들어갈 때 한 번 부른다. 시작 처리가 주 Tick을 등록한 직후이고, 이때 Component와 소유 Actor는 Playing이다. UE `RegisterComponentTickFunctions(true)` 재정의 자리다. UE는 Component `BeginPlay` 앞에서 부르고(`Actor.cpp:4824–4825`), Rocks는 기존 주 Tick 등록과 같은 자리인 `OnStart` 뒤에 부른다(`WorldStarts.cpp:56–80`) — `OnStart`가 보조 항목 등록에 쓸 상태를 먼저 마련할 수 있다. 여기서 등록한 항목은 그 프레임의 다음 단계 경계부터 돈다. 시작 처리는 PrePhysics 앞이라 첫 프레임의 PrePhysics부터다.
  - `virtual void OnTickEnabledChanged(bool enabled) noexcept`: `Component::SetTickEnabled`가 값을 바꾼 뒤 부른다(World 밖 포함, 같은 값이면 부르지 않는다). UE `SetComponentTickEnabled` 재정의 자리다.
- **수명.** 등록은 실행 상태다. 저장·복제·재생성(41장)이 옮기지 않는다.
  - Component의 Tick 등록이 풀리는 모든 경로(파괴·EndPlay·GC 정리·우회 파괴 복구)가 보조 항목도 함께 푼다.
  - 보조 지점에 선언한 의존도 hook처럼 파괴 때 지운다.
- **진단.** `DumpTickGraph`는 보조 항목을 `OnTickFunction<n>` hook 이름으로 적는다. `TickStats`는 주 Tick과 함께 센다.

**시험(완료 조건).**

- 등록·해제·`IsTickFunctionRegistered`와 오류 표 전부.
- 단계별 실행: PrePhysics·PostPhysics·LateUpdate·PreRender에 넣은 보조 항목이 그 단계에서 실행되고 `OnTickFunction`이 번호와 문맥을 받는다.
- 의존:
  - 주 Tick ↔ 보조 항목, 보조 항목끼리, 다른 Component의 hook ↔ 보조 항목의 같은 단계 순서.
  - 시작 전 선언이 등록 때 걸린다.
  - 늦춤(PostPhysics 선행을 가진 PrePhysics 보조 항목은 다음 프레임부터 PostPhysics).
  - 순환 거부, 선언하지 않은 번호·Actor 보조 지점·Fixed 의존 `InvalidArgument`.
- 시점: hook·Tick 안 등록은 다음 단계 경계부터, 실행 중 해제는 즉시.
- `OnRegisterTickFunctions`에서 등록한 PrePhysics 항목이 첫 프레임에 돈다. 소유 Actor보다 먼저 시작한 Component도 한 번만 불린다.
- 켜짐: Disable·Enable, 소유 Actor Disable, Start 보류 동안 멈춤. `SetTickEnabled(false)`는 영향이 없고 `OnTickEnabledChanged`가 불린다.
- pause: `tickWhenPaused` 거짓이면 멈추고, 참이면 unscaled delta로 돈다. interval 누적.
- 수명: 파괴·EndPlay·World 종료 뒤 등록이 남지 않고, 같은 slot을 다시 쓴 Component가 옛 선언을 물려받지 않는다.
- 진단: `DumpTickGraph` 줄.
