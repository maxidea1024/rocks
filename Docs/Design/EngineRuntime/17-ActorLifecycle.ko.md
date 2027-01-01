# 엔진 런타임 — 17. Actor 수명 완성(S9)

[목차](README.ko.md)

## 17. Actor 수명 완성(S9)

7.2·7.3절 수명 위에 UE `AActor`의 남은 계약을 채운다. 설계일 2026-11-23. UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`.

### 17.1 Rocks와 UE의 대응

| Rocks | UE | 비고 |
|---|---|---|
| `SpawnActorDeferred` | `SpawnActor(bDeferConstruction)` → `PostSpawnInitialize` | Owner·Instigator·Transform은 이때 정한다(17.3절) |
| `FinishSpawning`: Component OnRegister → (`OnFrameworkPreAwake`) → Actor `OnAwake` → Component `OnAwake` → (`OnFrameworkPostAwake`) → `OnEnable` | `FinishSpawning` → `PreInitializeComponents` → `InitializeComponents` → `PostInitializeComponents` | Actor `OnAwake`는 Component 초기화 **전**이라 UE `PreInitializeComponents` 쪽이다. UE `PostInitializeComponents` 자리는 모든 Component `OnAwake` 뒤의 `OnFrameworkPostAwake`다(17.8절) |
| `OnStart`(BeginPlay 전 Spawn은 `BeginPlay` 안, 뒤 Spawn은 다음 프레임 시작) | `DispatchBeginPlay`(BeginPlay 뒤 Spawn은 즉시) | 다음 프레임 시작은 7.2절 결정(다른 hook 실행 중 OnStart 재진입 방지)이며 유지한다 |
| 정리: `OnDisable` → `OnDestroy(reason)` → `OnUnregister` | `Destroyed` → `RouteEndPlay(reason)` → `EndPlay` → unregister | 17.2절 |

hook 이름과 Component·Actor 사이 호출 순서(World.h의 hook 순서)는 2절·계획 20.2절 결정(Unity 체계)이라 바꾸지 않는다.

### 17.2 EndPlay 사유(ERD13)

`OnDestroy`에 사유를 넘긴다: `virtual void OnDestroy(EndPlayReason reason) noexcept`(Actor·Component 모두). 사유는 UE `EEndPlayReason`(`E/Classes/Engine/EngineTypes.h:3670–3685`)과 같다.

| `EndPlayReason` | 언제 | UE |
|---|---|---|
| `Destroyed` | `DestroyActor`·`DestroyComponent`·LifeSpan 만료·우회 파괴 복구 | `Destroyed` |
| `LevelTransition` | World 전환(18.5절)으로 이전 World를 끝낼 때 | `LevelTransition` |
| `RemovedFromWorld` | `DestroyLevel`(Level 내림·스트리밍 아웃) | `RemovedFromWorld` |
| `Quit` | 앱 종료로 World를 끝낼 때 | `Quit` |
| `TryoutEnded` | Tryout 종료 | `EndPlayInEditor` |

- 사유는 정리를 시작한 쪽이 정하고, 파괴 대기 중에 더 큰 정리(Level·World)가 오면 먼저 정한 사유를 유지한다(UE도 첫 `RouteEndPlay`만 부른다).
- `OnStart`를 받지 못한 객체도 `OnAwake`가 성공했으면 `OnDestroy`를 받는다(7.3절 규칙 유지). UE는 BeginPlay 전이면 EndPlay를 건너뛴다 — Rocks는 `OnAwake`에서 얻은 자원을 돌려줄 자리를 보장하려고 지금 규칙을 유지한다(문서화된 차이).

### 17.3 Spawn 인자·Owner·Instigator(ERD14·ERD15)

`SpawnParams`를 넓힌다.

| 필드 | 뜻 | UE |
|---|---|---|
| `level` | 소속 Level(있음) | `OverrideLevel` |
| `transform`·`hasTransform` | `hasTransform`이면 FinishSpawning이 root SceneComponent에 한 번 쓴다. 쓰는 때는 root가 언제 생기는지에 따른다(ERD196). root가 이미 있으면(선언 subobject, `SpawnActorDeferred` 뒤에 넣은 root) Component `OnRegister` **전**이다 — UE `PostSpawnInitialize`도 root를 옮긴 뒤 `RegisterAllComponents`를 부른다. 그래서 물리 body·렌더·navigation이 처음부터 그 자리에 생기고, Actor `OnAwake`도 그 위치를 본다. Component `OnRegister`가 만든 root는 등록을 모두 마친 뒤, `OnFrameworkComponentsRegistered` 전에 쓴다(두 World 같다). 그래도 없으면 Actor `OnAwake`까지 기다렸다가 Component `OnAwake` 전에 쓴다(자동 Possess가 Spawn 회전을 보도록(S12 리뷰), constraint frame처럼 Component `OnAwake`가 월드 위치를 읽도록(CM14b1 리뷰)). Component `OnAwake`에서 만든 root는 받지 않는다. 이미 쓴 뒤 `OnAwake`가 root를 다른 Component로 바꾸면 새 root는 받지 않는다(UE와 같다 — 옛 root의 위치를 읽어 스스로 놓는다). root의 월드 Transform = root 상대 Transform(쓰기 전에 정한 기본 offset) × Spawn Transform이다(UE `PostSpawnInitialize`의 `MultiplyWithRoot` — `E/Private/Actor.cpp:4303–4336` — 옮긴 뒤 `RegisterAllComponents`). 크기에 0인 축이 있으면 곱한 행렬에서 회전을 되찾을 수 없으므로 성분별로 곱한다(납작한 자리에도 놓인다. UE는 음수 축까지 섞이면 회전을 잃지만 여기서는 지킨다). root에 부모가 있으면 부모 월드의 역으로 상대 Transform을 구한다. Actor `OnAwake`에서 만든 root도 받는다. root가 없으면 무시한다(UE도 root 없으면 위치가 없다). 유효하지 않은 Transform(비유한 성분·단위가 아닌 회전, `Transform::IsValid`)은 Spawn 전에 `InvalidArgument`, 합성 실패는 Actor를 파괴하고 Spawn 실패다(등록 전이면 Component는 `OnRegister`도 `OnUnregister`도 받지 않는다). 등록 전 이동의 통지(`OnTransformUpdated`) 안에서 Actor 파괴를 요청하면 `OnRegister` 안 파괴와 같다: Spawn이 `Destroyed`로 실패하고 `OnRegister`·`OnAwake`·`OnDestroy`를 부르지 않는다. `SpawnParams::At(transform, level)` 도우미 | `SpawnTransform` |
| `owner` | 소유 Actor(`ObjectHandle`) | `Owner` |
| `instigator` | 원인 Pawn(`ObjectHandle`, 20절) | `Instigator` |
| `editorPreview` | 편집기가 잠시 보이는 Actor다(편집 데이터 빌드, 편집 World만 — 아니면 `InvalidArgument`). `SpawnedActors`에 들고 저장과 `ForEachActor`에서 빠진다. 모두 넘기는 순회는 `ForEachActorWithPreviews`다(Strata 42.10절 6, STD352) | `bIsEditorPreviewActor` |
| `spawnCollision` | 자리가 막혔을 때의 규칙이다. `Default`면 Actor의 `spawnCollision` 필드를 따른다([물리 모듈](../PhysicsModule/05-MovementEvents.ko.md) 5.7절). 게임 hook이 도는 World에서만 본다 | `SpawnCollisionHandlingOverride` |

- **저장하지 않는 Actor(ERD236, 2026-12-25).** `SpawnParams::transient`가 참이면 World의 종류와 관계없이 `Runtime` 출처이고 `Level::SpawnedActors`에 든다(UE `RF_Transient`). 레벨 저장, 사본, Tryout 복사가 부분 트리째 뺀다. 엔진이 다른 데이터에서 만들어 내는 Actor에 쓴다(처음 쓰는 곳은 지형의 grass다). 게임 중 Spawn 순번(`RandomSeedOf`)을 쓰지 않는다: 카메라가 온 길에 따라 만드는 때가 달라져도 다른 Actor의 난수가 그대로다. `entityGuid`와 함께 주면 `InvalidArgument`다. `World::IsTransientActor(actor)`로 가린다. World에서 저장할 결과를 만드는 도구(Ignis 조명 굽기)는 이런 Actor를 건너뛴다.
- `Actor::Owner()`·`SetOwner(handle)`: 소유 고리(자기 자신 포함)는 `InvalidArgument`와 Error 로그로 거부한다(UE `SetOwner` — `E/Private/Actor.cpp:2605–2630`). Owner가 파괴되면 handle은 generation 검사로 무효가 된다(4.2절). UE의 `Children` 배열은 두지 않는다(필요한 조회는 `ForEachActor`).
- Owner·Instigator는 게임 논리 참조이며 수명 소유가 아니다(소유 사슬은 4.2절 그대로). 없는 대상은 `StaleHandle`, 파괴 대기 대상은 `Destroyed`로 거부한다(`SetOwner`·`SetInstigator`와 Spawn 인자 모두). Spawn 인자 검사는 Actor를 만들기 전에 하므로 실패해도 hook·부작용(다른 대기 파괴의 정리 등)이 없다.
- Actor 이름(UE `FName` 고유 이름)은 객체 이름 체계(Core)가 정해질 때 다룬다. 진단은 타입 이름과 handle을 쓴다(22절).

### 17.4 Component 시작 준비(ERD18, CR4)

`Component::IsReadyToStart()`를 더한다(기본 참). 소유 Actor는 자신과 **켜진 모든 Component**가 준비됐을 때 시작한다(Actor 시작이 Component 시작을 묶으므로). 이미 Playing인 Actor에 나중에 추가한 Component(Actor `OnStart` 안에서 추가한 것 포함)는 자기 준비만 기다린다. 매 프레임 확인하고 기다리느라 막지 않는다(7.2절과 같다). 요구 출처는 Sparks 연동 SE-W2([컴포넌트 도입](../ComponentCatalog/04-Prerequisites.ko.md) CR4).

### 17.5 LifeSpan(ERD16)

- `Actor::SetLifeSpan(seconds)`: 게임 시간으로 seconds 뒤 `DestroyActor`(사유 `Destroyed`). 0 이하면 해제한다. 다시 부르면 새 값으로 바꾼다(UE `SetLifeSpan` — `E/Private/Actor.cpp:6577–6604`). 아직 시작하지 않은 Actor(Initialized World·준비 대기)에 건 값은 보관했다가 시작(Playing)할 때부터 센다(UE `InitialLifeSpan`을 `BeginPlay`에서 거는 것과 같다).
- 만료 판정은 LateUpdate 시작 엔진 단계 `Timers`(15.4절)에서 한다(UE 타이머가 PostPhysics 뒤에 돈다 — `LevelTick.cpp:1816`). World가 (만료 시각, 설정 순번) 순 힙으로 들어 만료 시각이 같으면 먼저 설정한 것부터 파괴한다. pause 중에는 게임 시계가 멈추므로 흐르지 않는다.
- 판정은 상대 허용오차 1e-9로 한다(게임 시간이 프레임 delta 합이라 같은 길이도 경로에 따라 아주 조금 다르다 — GameClock·TickScheduler interval과 같다). World의 만료 처리는 `Timers` 자리의 콜백보다 먼저다.
- 한계: 다시 설정·해제한 옛 힙 항목은 그 만료 시각까지 남는다(번호가 달라 무시). 같은 Actor가 긴 LifeSpan을 매 프레임 다시 설정하면 힙이 자란다 — 필요하면 Actor별 한 항목 갱신으로 바꾼다.
- 범용 타이머(UE `FTimerManager`)는 이 단계에서 만들지 않는다. 같은 `Timers` 자리에 나중에 붙인다.

### 17.6 World EndPlay 분리(ERD17)

`World::EndPlay(EndPlayReason)`를 더한다. Playing World에서만 뜻이 있고 두 번째 호출은 성공이다.

1. 상태를 `EndingPlay`(새 `WorldState` 값)로 바꾼다(새 `OnStart` 시작 금지 — Spawn은 된다, 종료 정리용 객체를 위해).
2. Level마다 `DestroyLevel`과 같은 규칙으로 정리한다: `levelScript` 간선을 먼저 끊고 LevelScript를 그 Level의 다른 Actor보다 먼저 파괴 대기에 넣은 뒤(LD8·LD16 — `DestroyActor`는 LevelScript를 거부하므로 이 길을 쓴다) 나머지 Actor를 그 사유로 넣고, 즉시 정리한다(프레임 밖이므로 안전 지점을 기다리지 않는다). Level 자체는 남긴다.
3. WorldSubsystem `OnWorldEndPlay`(역순).
4. 바깥 Subsystem 조회 창을 닫는다(16.3절 ERD10).
5. 상태를 `Initialized`로 돌린다(UE도 EndPlay 뒤 World는 정리 전까지 남는다). 끝난 World는 다시 `BeginPlay`하지 않는다(`InvalidArgument` — UE도 새 World를 만든다). 정리 hook·`OnWorldEndPlay`에서 Spawn한 Actor는 Initialized로 남아 `Shutdown`에서 정리되고, `OnWorldEndPlay`가 요청한 파괴는 EndPlay 안에서 끝낸다.

`Shutdown(reason = Quit)`은 Playing이면 먼저 `EndPlay(reason)`를 부르고 남은 Actor도 그 이유로 정리한다(그 뒤 `Shutdown`은 `OnWorldEndPlay`를 다시 부르지 않는다). 2단계의 LevelScript 먼저 규칙은 `DestroyAllActors`가 Level마다 LevelScript를 먼저 큐에 넣어 지킨다(같은 flush 안 — [LevelScript](../LevelScript/README.ko.md) 11.6절, 2026-12-18 LS1). `Engine::DestroyWorld(world, reason)`은 `EndPlay(reason)` 뒤 `Shutdown`이다(미룬 파괴는 먼저 정한 이유를 유지). `Engine::DestroyWorld(world, reason)`은 사유를 받는다(기본 `Quit`).

### 17.7 파괴 시점 규칙

- `OnStart` 안의 `DestroyActor`는 지금처럼 프레임 끝 안전 지점에서 정리한다(UE도 BeginPlay 중 파괴를 BeginPlay 뒤로 미룬다 — `E/Private/LevelActor.cpp:893–900`). 그 프레임의 Tick에는 참여하지 않는다.
- `OnAwake` 실패·`OnAwake` 안 파괴는 시작하지 않는다(UE: PostInitializeComponents 안 파괴는 BeginPlay 생략 — `E/Private/Actor.cpp:4506–4508`).
- 같은 대상의 중복 파괴 요청은 성공이다(지금과 같다, UE `IsPendingKillPending` 재진입 무시).

### 17.8 프레임워크 내부 hook(ERD19)

UE는 `PreInitializeComponents`·`PostInitializeComponents`·`Destroyed` 같은 virtual에서 `Super` 호출에 기대 프레임워크 처리를 한다. Rocks 사용자 hook(`OnAwake`·`OnDestroy`)은 기본 구현이 비어 있어 `Super` 호출을 강제하지 않으므로, 프레임워크 클래스(GameDirector·GameState·PlayerState·Controller·Pawn·CameraDirector — 19·20절)용 내부 hook 셋을 Actor에 둔다.

| hook | 시점 | UE 대응 | 쓰는 곳 |
|---|---|---|---|
| `Result<void> OnFrameworkPreAwake()` | Component `OnRegister` 뒤, Actor `OnAwake` 전 | `PreInitializeComponents` | GameDirector의 GameState spawn |
| `Result<void> OnFrameworkPostAwake()` | 모든 Component `OnAwake` 뒤, `OnEnable` 전 | `PostInitializeComponents` | GameState·PlayerState 등록, Controller의 PlayerState·CameraDirector 생성, Pawn 자동 Possess |
| `void OnFrameworkEndPlay(EndPlayReason)` | `OnDisable` 전 | `Destroyed`·`EndPlay`의 엔진 부분 | Logout·UnPossess·등록 해제 |
| `void OnFrameworkComponentsRegistered()` | 그 Actor의 Component `OnRegister`를 모두 부른 뒤, `OnFrameworkPreAwake` 전. 편집 World도 부른다. 이미 있던 root와 `OnRegister`가 만든 root는 Spawn Transform을 받은 뒤다 | `PostRegisterAllComponents` | 지형 `TerrainProxy`의 `TerrainInfo` 등록([지형](../Terrain/02-DataModel.ko.md) 2.7절 TN2c1) |
| `void OnFrameworkComponentsUnregistering()` | 정리에서 Component 등록 해제 전(`OnDestroy` 뒤) — 앞 hook을 받은 Actor만(편집 World도) | `UnregisterAllComponents`의 `Super` 전 부분 | 지형 `TerrainInfo` 등록 해제 |

Component에는 하나를 둔다(ERD189).

| hook | 시점 | UE 대응 | 쓰는 곳 |
|---|---|---|---|
| `void Component::OnFrameworkStart()` | 그 Component의 `OnStart` 바로 앞(켜져 있고 준비됐을 때) | 없음(UE는 게임이 `BeginPlay`에서 직접 확인한다) | 게임 프레임워크 컴포넌트가 이미 일어난 일(플레이어 연결, 게임 시작)을 `OnStart` 전에 알린다([모듈식 게임플레이](../ModularGameplay/02-FrameworkComponents.ko.md) 2.3절) |

이 hook이 자신을 끄거나 파괴하거나 준비되지 않은 상태로 만들면 `OnStart`를 부르지 않는다. 다시 켜지거나 준비되면 시작 전에 또 불린다.

- 실패는 `OnAwake` 실패와 같이 처리한다(Spawn 실패, OnAwake가 성공한 범위만 `OnDestroy`). `OnFrameworkEndPlay`는 `OnFrameworkPreAwake`가 성공한 Actor면 OnAwake가 실패해도 받는다(PreAwake에서 만든 것을 되돌릴 자리).
- **Component 등록 hook 짝**(2026-12-16, 지형 TN2c1 요청). 위 셋은 게임 hook이라 편집 World(LevelPackage 6.6절 LP-W9 — 등록과 시스템 상태까지만)에서는 부르지 않는다. UE는 편집 World에서도 `PostRegisterAllComponents`·`UnregisterAllComponents`가 불려 지형 같은 엔진 Actor가 World 색인에 들고 난다. 그 자리가 이 짝이다. 부르는 곳은 깨우기(`AwakenActor` — `FinishSpawning`·레벨 편입·삭제 복원이 모두 지난다)의 Component 등록 고리 뒤 한 곳과, 정리(`DestroyActorNow`)의 Component 등록 해제 고리 앞 한 곳이다. 반환이 없다(UE와 같다 — 실패는 hook이 로그로 남기고 Actor는 그대로다). Spawn Transform과의 순서: UE `PostSpawnInitialize`는 root를 옮긴 뒤 등록하므로 hook이 옮긴 위치를 본다. Rocks도 두 World 모두 같다(17.3절 ERD196 — 지형 region 맞추기가 옮긴 뒤 위치를 기준으로 한다, TN2c1 리뷰). Actor `OnAwake`에서 만드는 root는 이 hook 때 아직 없다. 등록 고리 안에서 Actor 파괴가 요청됐으면 부르지 않는다. hook 안 파괴 요청은 `OnRegister` 안 파괴와 같다(깨지 않고 정리되며 해제 hook은 받는다). 해제 hook은 등록 hook을 받은 Actor만 받는다(레코드 마커). 나중에 더한 Component(`AddComponent`)와 따로 파괴한 Component에는 부르지 않는다 — 그 Component의 `OnRegister`·`OnUnregister`가 맡는다(UE와 같다).
- Gameplay 모듈의 프레임워크 클래스와 엔진 Actor 클래스(광원 Actor·지형 `TerrainProxy` 등)만 재정의하고 `final`로 닫는다. 게임 코드는 사용자 hook만 쓴다. Sparks 노출 대상이 아니다.
- 스크립트 재정의([함수 리플렉션](../FunctionReflection.ko.md) FR3·FD13)는 사용자 hook(`OnAwake`·`OnStart`·`OnTick`·`OnEnd` 등)만 대상으로 한다. `ScriptExtensible` 클래스의 `virtual` 함수여야 하고, 프레임워크 hook과 `final`로 닫은 hook은 제외한다. FR3이 들어올 때 hook 선언에 `ScriptOverridable`을 붙인다.
- 이 hook은 World 모듈(S9)이 부르고, 쓰는 쪽은 S11·S12다.

### 17.9 시험(완료 조건)

- 사유 다섯 가지가 각 경로에서 정확히 전달, 먼저 정한 사유 유지.
- Spawn 인자: transform이 root에 반영(`OnAwake`에서 만든 root·기본 offset과 합성), 이미 있던 root는 `OnRegister`와 Actor `OnAwake`가 옮긴 위치를 보고 원점의 이동 통지가 없음, `OnAwake`가 바꾼 root는 받지 않음, 등록 전 합성 실패는 등록 hook 없이 정리, `OnRegister`가 만든 root는 등록 hook부터 옮긴 위치, 등록 전 이동 통지 안 파괴 요청은 `Destroyed`, 잘못된 transform 거부, owner 고리 거부, 파괴 대기 owner·instigator 거부(부작용 없음), instigator 보관, Owner 파괴 뒤 무효.
- Component 준비 대기: Actor 시작이 Component 준비까지 기다림, 나중 추가 Component(`OnStart` 안 추가 포함)는 따로.
- LifeSpan: 만료 프레임, 재설정·해제, pause 중 정지, 같은 프레임 다른 파괴와 겹침, 시작 전에 건 값은 시작부터 셈.
- World EndPlay: 순서(Actor 정리 → OnWorldEndPlay), 두 번 호출, EndPlay 뒤 Spawn, Shutdown이 EndPlay(Quit)를 먼저 부름.
- World EndPlay의 LevelScript 먼저 정리(LD8), LifeSpan 동률 순서.
- 프레임워크 hook 세 개의 시점(Component OnAwake 전·후, OnDisable 전)과 실패 처리.
- 기존 수명 시험은 `OnDestroy(reason)` 서명으로 고친 뒤 그대로 통과.

### 17.10 Component 미뤄 추가(ERD149)

2026-12-18, 지형 TN3c3 요청. `AddComponent`는 Actor가 깨어 있으면 그 자리에서 `OnRegister`까지 진행한다. 그래서 등록이 읽는 값을 먼저 넣을 수 없다(지형 충돌 component는 등록 때 칸 `sectionBase`로 색인에 든다 — 열 때 빠진 짝을 만드는 경우). UE는 `NewObject` → 값 설정 → `RegisterComponent` 순서다(`ALandscapeProxy::RecreateCollisionComponents` 등).

- `Result<ObjectHandle> AddComponentDeferred<T>(actor)`·`AddComponentDeferred(actor, type)`: `AddComponent`와 같은 생성·이름·출처·타입 규칙·장부 넣기를 하고 진행만 미룬다(Component는 Constructed — hook을 하나도 부르지 않았다). 오류는 `AddComponent`와 같다.
- `Result<void> FinishAddingComponent(component)`: 소유 Actor가 깨어 있으면 지금 등록·`OnAwake`·`OnEnable`(`OnStart`는 Actor 시작 또는 다음 프레임 시작)이고, 소유 Actor가 아직 Constructed면 그 `FinishSpawning`이 맡는다(성공). 그때까지는 다시 불러도 성공이다. 편집 World(게임 hook 없음)는 등록까지만 하고 상태를 Constructed로 두므로 끝냈는지는 상태와 등록 여부로 본다. 진행이 실패하면 `AddComponent`처럼 Component를 정리 대기로 두고 그 오류다. 막기는 `AddComponent`와 같다: 종료 중 `ShuttingDown`(초기화 전 `InvalidArgument`), 소유 Actor 파괴 대기 `Destroyed`. 장부 밖이면 `StaleHandle`, 이미 끝냈거나(등록됨) Component가 파괴 대기면 `InvalidArgument`다. 진행은 재생성의 `FinishComponentRegeneration`과 같다(재생성은 그 이름을 그대로 쓴다 — 같은 내부 진행을 부른다).
- 계약: 미뤄 추가한 Component는 같은 호출 흐름 안에서 끝내거나 `DestroyComponent`로 없앤다(Constructed라 즉시 정리 — 7.4절). 끝내지 않고 두면 깨어 있는 Actor 아래 등록되지 않은 Component로 남는다(hook·Tick 없음 — 계약 위반이지만 World가 막지는 않는다, `SpawnActorDeferred` 뒤 `FinishSpawning`을 빠뜨린 것과 같다).
- 시험(`WorldDeferredAddComponentTests.cpp`): 깨어 있는 Actor — 미뤄 추가 뒤 hook 없음, 값을 넣고 끝내면 `OnRegister`가 그 값을 보고 등록·깨우기 순서가 `AddComponent`와 같음. Constructed Actor — 끝내기는 성공만 하고 `FinishSpawning`이 진행. 두 번 끝내기 `InvalidArgument`(게임 World와 편집 World 둘 다), 장부 밖 handle `StaleHandle`, 끝내기 전 `DestroyComponent`는 hook 없이 즉시 파괴 대기(끝내기 `InvalidArgument`, 정리 Tick 뒤 `StaleHandle`), 소유 Actor 파괴 요청 뒤 끝내기 `Destroyed`. `OnRegister` 실패 — 끝내기가 그 오류(상태 검사와 다른 코드)이고 Component는 정리 대기, 다시 끝내기 `InvalidArgument`.

### 17.11 스크립트 안에서 만들기(ERD207)

Sparks 클래스의 Actor·Component는 만들 때 스크립트의 `Awake`·`Enable`을 돌린다. 스크립트가 부른 C++ 함수가 그런 객체를 만들면 스크립트가 이미 돌고 있다. VM은 만드는 구간을 알려 준 경우에만 그 hook을 부른 조각 안에 끼워 돌린다([스크립트 런타임](../ScriptRuntime/25-EI4-Plan.ko.md) 29.18절 b-D9).

- World의 생성 함수가 그 구간을 스스로 연다: `SpawnActor`·`SpawnActorDeferred`·`FinishSpawning`, `AddComponent`·`AddComponentDeferred`·`FinishAddingComponent`. prefab spawn(`SpawnPrefab`·`SpawnPrefabBatch` 등)도 같다. 이 함수들을 부르는 쪽은 스크립트를 신경 쓰지 않는다.
- 여는 도구는 `ScriptCreationScope`(`World/ScriptCreationScope.h`)다. 객체를 직접 만들어 `World::AdoptActors`로 넣는 엔진 코드만 직접 쓴다. 스크립트가 돌고 있지 않거나 스크립트 session이 없는 World에서는 아무 일도 하지 않는다.
- 생성 hook이 다시 만드는 사슬이 너무 깊으면(16겹) `CapacityExceeded`다. 만들기 전이면 아무것도 만들지 않는다. `FinishSpawning`은 만들던 Actor를, `FinishAddingComponent`는 그 Component를 없앤다. 다른 깨우기 실패와 같다.
- 시험은 ScriptWorld의 `ScriptWorldSpawnTests.cpp`에 있다.
