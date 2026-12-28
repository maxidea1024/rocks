# 엔진 런타임 — 16. Subsystem 의존성(S8)

[목차](README.ko.md)

## 16. Subsystem 의존성(S8)

설계일 2026-11-23. UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`.

### 16.1 지금 있는 것

`World/Subsystem.h`의 `SubsystemCollection<Base, Owner>`가 한 묶음 안에서 선언된 의존(`dependencies` 키 목록)으로 위상 정렬하고, 중복 키·목록에 없는 의존·순환을 아무것도 만들기 전에 `InvalidArgument`로 거부하며, 초기화 실패 때 이미 만든 것을 역순으로 정리한다. 쓰는 종류는 EngineSubsystem(6절)과 WorldSubsystem(`Initialize`·`OnWorldBeginPlay`·`Deinitialize`) 둘이다.

### 16.2 UE 5.8 계약

- 기본 `ShouldCreateSubsystem`은 true이고, WorldSubsystem은 `DoesSupportWorldType`(기본 Game·Editor·PIE)으로 거른다(`E/Public/Subsystems/Subsystem.h:56`, `E/Private/Subsystems/WorldSubsystem.cpp:18–32`).
- 생성 순서는 클래스 맵 순서라 형제 사이 순서를 보장하지 않고, 순서는 `InitializeDependency<T>()`로만 만든다. 대상이 생성 안 되면 nullptr와 로그, 순환은 감지하지 않고 초기화가 끝나지 않은 인스턴스를 돌려준다(`E/Private/Subsystems/SubsystemCollection.cpp:366–396, 483–543`).
- Deinitialize는 삽입 순서 **정방향**이다(`SubsystemCollection.cpp:349–358`). World는 `PreDeinitialize` 일괄 → `Deinitialize` 순서다(`E/Private/World.cpp:6474–6487`).
- 수명: Engine은 `UEngine::Init`·`PreExit`(`E/Private/UnrealEngine.cpp:2403, 2757`), GameInstance는 `UGameInstance::Init` **마지막**과 Shutdown에서 LocalPlayer를 다 지운 **뒤**(`E/Private/GameInstance.cpp:100, 129, 147–167`), LocalPlayer는 `PlayerAdded`·`PlayerRemoved`(`E/Private/LocalPlayer.cpp:262, 270, 280`).
- World 순서: `InitializeSubsystems` → `PostInitialize` → (컴포넌트 갱신 `OnWorldComponentsUpdated`) → Actor 초기화 → `OnWorldBeginPlay`(Actor BeginPlay **전**) → … → Actor EndPlay → `OnWorldEndPlay` → `PreDeinitialize` → `Deinitialize`(`World.cpp:2447–2610, 6154–6211`).
- Tickable WorldSubsystem은 PostPhysics 뒤 TimerManager 다음에 Tick한다(`E/Private/LevelTick.cpp:1778, 1816–1821`).
- 모듈 로드·언로드 때 살아 있는 묶음에 동적으로 더하고 빼며, 늦게 더한 WorldSubsystem에는 놓친 `PostInitialize`·`OnWorldBeginPlay`를 보충 호출한다(`World.cpp:752–772`).

### 16.3 Rocks 계약

- **엄격한 정적 의존 유지(ERD8).** 의존은 지금처럼 타입 정의에 정적으로 선언하고, 순환·누락을 생성 전에 거부한다. 정리는 초기화의 **역순**이다. UE와 다르다(UE는 순환 미감지·정방향 정리). 의존하는 쪽이 정리될 때까지 의존 대상이 살아 있어야 해서다. `InitializeDependency` 같은 실행 중 의존 요청은 두지 않는다.
- **조건부 생성(ERD9).** `SubsystemType`에 `shouldCreate(const void* owner)` 판정을 더한다(없으면 소유자 기본 판정 — `SubsystemCollection::Initialize`의 세 번째 인자, 없으면 생성). 생략한 것은 `Skipped()`(`SkippedSubsystem{name, reason, missing}`)에 남고 World는 `SkippedSubsystems()`로 보여 준다. WorldSubsystem 기본 판정은 World 종류가 Game·Editor·Tryout일 때 생성이다(UE `DoesSupportWorldType`, 16.4절 World 종류). 필수 의존이 생성되지 않으면 의존하는 쪽도 생성하지 않고 진단 `SubsystemSkippedMissingDependency`를 남긴다(오류는 아니다). UE와 다르다 — UE는 `InitializeDependency`가 nullptr를 돌려줘도 의존하는 쪽을 그대로 만든다. Rocks는 필수로 선언한 의존이 언제나 있다는 계약을 지키려고 의존하는 쪽을 뺀다(문서화된 차이). 있으면 순서만 맞추는 `optionalDependencies`를 따로 둔다.
- **바깥 계층 조회(ERD10).** 계층은 Engine ⊃ GameInstance ⊃ LocalPlayer, Engine ⊃ World다. World 모듈은 Engine·Gameplay를 모르므로(3절) World에는 **타입을 지운 조회 창**만 둔다: `WorldDesc::outerSubsystems`(`OuterSubsystemLookup` — `void* Find(SubsystemKey) const`)를 생성 때 넘기고 World는 해석하지 않는다. 타입 있는 도우미는 바깥 모듈의 자유 함수다: `GetEngineSubsystem<T>(World&)`(Engine 모듈), `GetGameInstanceSubsystem<T>(World&)`(Gameplay 모듈). 바깥이 안쪽을 조회하는 API는 두지 않는다.
  - 수명: GameInstance Subsystem은 게임 World의 `Deinitialize`보다 먼저 정리된다(18.2절 종료 순서, UE도 `GameEngine.cpp:1374–1381`에서 같다). 그래서 조회 창은 World `EndPlay`가 끝날 때(Director 없는 World는 `Shutdown` 시작 때) 닫히고, `PreDeinitialize`·`Deinitialize` 안의 조회는 nullptr다. 정리 단계에서 바깥 Subsystem이 필요하면 `OnWorldEndPlay`에서 끝낸다. 초기화 실패의 되돌림(이미 초기화한 것의 `Deinitialize`)도 창을 먼저 닫는다. 창이 돌려주는 `void*`는 그 계층 묶음의 Base 포인터이고, 창의 context는 World `Shutdown`이 끝날 때까지 살아 있어야 한다(World.h `OuterSubsystemLookup` 계약). Engine도 생략된 EngineSubsystem을 `SkippedSubsystems()`로 보여 주고 필수 의존 누락은 Warning을 남긴다.
- **새 종류(ERD11).** `GameInstanceSubsystem`(Gameplay 모듈, 18절)과 `LocalPlayerSubsystem`(18.4절)을 같은 `SubsystemCollection`으로 만든다. 초기화·정리 시점은 UE와 같다: GameInstance `OnInit` 뒤 마지막, LocalPlayer 추가 때. 정리는 LocalPlayer(제거 때) → GameInstance(LocalPlayer를 모두 지운 뒤).
- **동적 추가·제거.** 모듈 로더(ML)의 실행 중 모듈 적재가 생길 때 다룬다(후속). 지금은 묶음 생성 때 정해진 목록만 쓴다.

### 16.4 World 종류

`WorldDesc::kind`(`WorldKind`)를 더한다: `Game`(독립 실행·서버), `Editor`(편집 World), `Tryout`(편집 World 복제 실행 — 2절), `Preview`(에셋 미리보기·썸네일), `Inactive`(적재됐지만 실행하지 않는 World). UE `EWorldType`의 Game·Editor·PIE·EditorPreview·GamePreview·Inactive에 대응한다(GamePreview는 Preview로 합친다). Editor·Inactive World의 `BeginPlay`는 `InvalidArgument`이고 Engine은 Inactive World를 Tick하지 않는다. 종류는 Subsystem 생성 판정(ERD9)과 GameDirector 생성(19.3절)에 쓴다.

### 16.5 WorldSubsystem hook(ERD12)

| hook | 시점 | UE |
|---|---|---|
| `Initialize` | World `Initialize`, 의존 순서 | 같음 |
| `PostInitialize` | 모든 `Initialize` 뒤, 같은 순서 | `PostInitialize` |
| `OnWorldBeginPlay` | `World::BeginPlay`, Actor `OnStart` 전 | 같음 |
| `OnWorldEndPlay` | `World::EndPlay`(17.6절)에서 Actor 정리 **뒤**, 역순 | 시점 같음, 순서만 다름(UE 정방향 — `World.cpp:6203–6206`, ERD8) |
| `PreDeinitialize` | Shutdown, 모든 `Deinitialize` 전 일괄(역순) | 시점 같음, 순서만 다름(UE 정방향 — `World.cpp:6476–6479`) |
| `Deinitialize` | 역순 | 순서만 다름(ERD8) |

- **Tick하는 WorldSubsystem.** `WorldSubsystem`의 `IsTickable()`·`TickWhenPaused()`·`OnTick(World&, const TickContext&)`(구현 S8). LateUpdate 시작 엔진 단계 `TickableSubsystems`(15.4절)에서 World가 초기화 순서대로 먼저 부르고, 그 자리에 등록된 콜백(`SetEngineStage`)은 그 뒤에 부른다. World가 Initialized·Playing일 때만 실행하고 pause 중에는 `tickWhenPaused`가 참인 것만 unscaled delta로 실행한다(UE `ETickableTickType`·`IsTickableWhenPaused`).
- **편집 World의 Tick**(2026-12-24, ERD202). `TickInEditor()`가 참인 tickable Subsystem은 Tick하지 않는 World에서도 `World::UpdateEditorFrame`마다 `OnTick`을 받는다(UE `IsTickableInEditor`). 자리는 넘긴 지연 변경을 적용한 뒤, 시스템 상태를 다시 보내기 전이다. 시간은 그 프레임의 시계 값이다. 기본은 거짓이다. 디버그 선과 글자가 쓴다. 이것이 없으면 편집 World에 그린 선과 글자가 사라지지 않고 상한까지 쌓인다.
- **편집 프레임 청하기**(2026-12-26, ERD250). 편집기는 할 일이 없으면 쉰다. `TickInEditor()`인 Subsystem이 여러 프레임에 나누어 일하거나 방금 그린 것을 바꿨으면 `WantsEditorFrame()`으로 하나 더 청한다. `World::HasPendingFrameUpdates()`가 이것을 세므로 편집기가 깨어 있고, 레벨 뷰포트는 Realtime이 꺼져 있어도 다시 그린다. 멈춘 World에서 돌지 않는 Subsystem의 요청은 세지 않는다. 일이 끝나면 거짓이어야 한다.
- 늦은 추가가 없으므로 보충 호출은 필요 없다(동적 추가를 들일 때 UE처럼 보충한다).

### 16.6 시험(완료 조건)

- `shouldCreate` 거짓 → 생성 안 됨, 필수 의존 대상이 생성 안 되면 의존자도 생략(진단), 선택 의존은 순서만.
- World 종류별 기본 생성 판정.
- 바깥 계층 조회: WorldSubsystem이 Engine Subsystem을 `Initialize`에서 조회(S8), GameInstance Subsystem 조회는 S10 시험, `PreDeinitialize`·`Deinitialize`에서는 nullptr.
- hook 순서: Initialize → PostInitialize → OnWorldBeginPlay → (Actor OnStart) → … → Actor 정리 → OnWorldEndPlay → PreDeinitialize(역순) → Deinitialize(역순).
- Tickable: 실행 자리(LateUpdate 시작, Timers 뒤·CameraUpdate 전), pause 정책.
- GameInstance·LocalPlayer Subsystem의 초기화·정리 시점(18절 시나리오와 함께).

### 16.7 요청 — 계약 키 객체와 World 끝 통지(ScriptRuntime 34장, 2026-12-15)

[ScriptRuntime](../ScriptRuntime/34-EI6e.ko.md) 32.92절 EI6e가 스크립트 session 소유자를 Engine Subsystem으로 둔다. World `Shutdown`의 정리 hook이 runtime을 쓰고 session 풀기는 `Shutdown` 뒤여야 하는데, GameInstance Subsystem은 그보다 먼저 정리되기 때문이다(UE `PreExit` 순서와 같다). 그래서 다음을 더한다(구현은 ScriptRuntime EI6e3).

- **계약 키 객체(ERD10 보충):** `EngineSubsystem::OuterObjectKeys()`(기본 빈 span)에 적은 키에 대해 `EngineSubsystem::FindOuterObject(SubsystemKey)`(기본 nullptr)가 Subsystem이 아닌 객체를 World 창에 내놓는다(예: `SubsystemKeyOf<ScriptSession>()` → `ScriptSession*`). `Engine::Initialize`는 Subsystem 초기화 뒤 계약 키를 모으고, 두 Subsystem이 같은 키를 적거나 계약 키가 Subsystem 키와 같으면 `AlreadyExists`와 Error 로그로 실패한다. `Engine::FindOuterObject(key)`는 `FindSubsystem(key)`가 없으면 그 키를 적은 Subsystem에 묻는다. Subsystem 키의 뜻(Base 포인터)과 `GetEngineSubsystem<T>`는 그대로다.
- **GameInstance 창의 계약 키:** 창 순서는 GameInstance Subsystem → GameInstance 계약 키 → `Engine::FindOuterObject`다. GameInstance 계약 키는 지금 `SubsystemKeyOf<input::ActionNameDictionary>()`(`GameInstance::ActionNames()`) 하나다(`visible` 동안).
- **World 끝 통지:** `EngineSubsystem::OnWorldDestroyed(Engine&, World&)`(UE `FWorldDelegates::OnPreWorldFinishDestroy` 자리). `DestroyWorldNow`가 `Shutdown` 성공 뒤 client 통지 다음, 저장소 해제 전에 초기화된 Engine Subsystem마다 부른다. 이 안의 `DestroyWorld`는 client 통지와 같이 5단계로 미뤄진다.
- **World 생성 실패 경로:** `CreateWorld`의 `Initialize`·`BeginPlay` 실패 분기도 `Shutdown`이 성공하면 버리기 전에 같은 통지(client → Engine Subsystem)를 한다. World Subsystem 하나가 바깥 계층 객체에 이미 묶인 뒤 다른 Subsystem이 실패하는 경우다. 두 통지의 공개 주석에 "생성이 끝나지 않은 World에도 온다"를 적는다. 이 분기에서 `Shutdown`까지 실패하면 Fatal이다(표에 없는 World라 다시 시도할 길이 없다).
- **미룬 파괴 중 새 World:** 외부 보유로 파괴가 미뤄진 World는 통지가 없으므로 그 World에 묶인 바깥 객체도 묶인 채다. 새 World 생성은 기다리지 않는다. 묶인 쪽이 새 World 초기화를 원인 문장과 함께 실패시킨다(ScriptRuntime 34장 e-D7).
- **시험:** 13절 목록에 더한다 — 계약 키 조회(Subsystem 키 우선, 적은 Subsystem, 정리 뒤 null, 중복 `AlreadyExists`), 액션 사전 키, `OnWorldDestroyed` 시점(World 포인터 유효, `Shutdown` 뒤, 생성 실패 경로).

**16.7 구현 기록(ScriptRuntime EI6e3a, 2026-12-15):**

- `EngineSubsystem::OuterObjectKeys`·`FindOuterObject`·`OnWorldDestroyed`, `Engine::FindOuterObject`. 계약 키는 Subsystem 초기화가 모두 끝난 직후(초기화 단계 `Subsystems` 안) 모으고 Subsystem 정리 직전에 비운다(정리 중·뒤의 창은 계약 키를 보지 않는다). 중복 문장은 "Engine subsystem {Second} offers an outer object key that engine subsystem {First} already offers; an outer object key has one owner", Subsystem 키와 같으면 "… that is the key of engine subsystem {Subsystem}", null 키는 `InvalidArgument`다.
- `Engine::SubsystemLookup`(GameInstance 없이 만든 World의 기본 창)도 `FindOuterObject`다 — GameInstance 없는 호스트의 World도 계약 키 객체를 본다.
- 통지는 private `NotifyWorldDestroyed`(client → Engine Subsystem 초기화 순, 그동안 `DestroyWorld`는 5단계로)를 `DestroyWorldNow`와 `CreateWorld` 실패 분기가 같이 쓴다. 생성 실패 분기의 `Shutdown` 실패는 Fatal "World {World} could not shut down after its creation failed ({Error}); the engine cannot keep or retry it"이다.
- GameInstance 창: GameInstance Subsystem → (`visible`이면) `SubsystemKeyOf<input::ActionNameDictionary>()`에 `ActionNames()` → `Engine::FindOuterObject`. `ActionNameDictionary`에 `ROCKS_DECLARE_NATIVE_TYPE_KEY`(InputActions export).
- 시험: `Engine_OuterObjectKeysFindContractObjects`·`Engine_OuterObjectKeyConflictsFailInitialization`·`Engine_WorldDestroyedNotifiesSubsystems`(`EngineOuterObjectTests.cpp`), `GameInstance_OuterWindowOffersActionNames`.

### 16.8 요청 — WorldSubsystem tick 함수(Plume PU5h, 2026-12-23)

[Plume](../Plume/08-Simulation/08.22-Pu5hWorldAndComponent.ko.md) 8.22.2절 요청이다. UE `FNiagaraWorldManager`는 Actor에 매이지 않은 `FTickFunction`을 tick 그룹마다 건다(`NiagaraWorldManager.cpp:447–469`). 지금 Rocks에서 Tick하는 WorldSubsystem은 LateUpdate 시작 한 자리(16.5절)에서만 돈다. 그래서 컴포넌트 보조 Tick 항목(15.6절 ERD148)과 같은 꼴의 subsystem 대상을 더한다.

- `WorldSubsystem::OnTickFunction(World&, uint8 function, const TickContext&)`: 기본은 빈 몸이다.
- `World::RegisterSubsystemTickFunction(WorldSubsystem&, uint8 function, const TickFunctionSettings&)`:
  - 대상: subsystem은 객체가 아니어서 `ObjectHandle`이 없다. 그래서 `TickTarget`에 `uint32 slot`(종류별 번호, 기본 0)을 더한다. subsystem 대상은 kind `TickKindSubsystem`(2), slot = World subsystem 목록 번호, hook = `TickHookFunctionFirst` + function이고 object는 빈 handle이다.
  - `World::ExecuteTick`은 kind로 나눈다. 지금은 Actor가 아닌 대상을 모두 Component로 다루는데, Component·Subsystem을 따로 처리하고 모르는 kind는 assert로 막는다.
  - 설정 검사는 `RegisterTickFunction`과 같다(`Physics` phase 불가).
  - 결과는 `Result<void>`다. Actor·Component와의 선행 의존은 걸지 않는다. UE World 관리자에도 컴포넌트 선행이 없고, 의존 API `TickPoint`는 객체 대상뿐이다.
  - 오류:
    - 이 World의 초기화된 subsystem이 아님, 어느 subsystem의 `Initialize` 안(앞서 초기화한 subsystem도 — 뒤 subsystem이 실패하면 되돌림이 지운다), 함수 번호 ≥ 4: `InvalidArgument`.
    - 같은 번호가 이미 등록됨: `AlreadyExists`.
    - World가 Initialized·Playing이 아님: `NotReady`. `PostInitialize`·`OnWorldBeginPlay`·게임 진행 중에 부를 수 있다.
- `UnregisterSubsystemTickFunction(WorldSubsystem&, uint8)`, `SetSubsystemTickFunctionEnabled(WorldSubsystem&, uint8, bool)`.
- 수명:
  - World는 `PreDeinitialize`·`Deinitialize`를 부르기 전에 그 subsystem의 항목을 모두 푼다.
  - 실행 중에 해제하면 남은 실행에서 바로 빠진다(15.6절과 같다).
- 실행 조건:
  - World가 Playing일 때만 돈다.
  - pause 정책은 `tickWhenPaused`를 따른다.
  - 함수 번호는 subsystem마다 0–3이다(`SubsystemTickFunctionCount` — 컴포넌트 보조 Tick과 같다).
  - Playing이 아닌 World(Initialized의 Tick, EndPlay 뒤)에서는 등록이 남아도 건너뛴다(`skippedTicks`에 세지 않는다). tickable subsystem의 `OnTick`(16.5절)은 Initialized World의 Tick에서도 돈다는 점이 다르다.
  - 해제·끄기는 실행 중인 단계의 남은 실행에서 바로 빠지고, 등록은 다음 단계 경계부터다.

| ERD195 | WorldSubsystem tick 함수(`RegisterSubsystemTickFunction`·`OnTickFunction`). Actor·Component 대상 항목과 같은 스케줄러·pause 정책을 쓴다(`TickTarget.slot`, 선행 의존 없음) | UE World 관리자 `FTickFunction`(Actor 없음)과 같다. 숨은 Actor 우회를 쓰지 않는다 |
| ERD202 | 편집 World에서 돌 Subsystem은 `TickInEditor()`로 고른다 | UE `IsTickableInEditor`와 같다. 기본이 거짓이라 이미 있는 Subsystem의 편집 World 동작은 바뀌지 않는다 |
| ERD250 | 편집 프레임이 더 필요한지는 Subsystem에게 묻는다(`WantsEditorFrame`) | 몇 프레임을 더 돌릴지 편집기가 짐작하지 않는다. UE는 Realtime이 꺼진 뷰포트에서 다음 다시 그리기까지 결과가 보이지 않는다 |

시험(Plume PU5h1이 구현과 함께 둔다):
- phase·priority 차례.
- pause.
- 실행 중 해제.
- Deinitialize 앞 자동 해제.
- Actor·Component 항목과 섞인 phase에서 차례.
- 오류마다.

구현 기록(Plume PU5h1a, 2026-12-23):
- 파일: `World/Private/WorldSubsystemTicks.cpp`(등록·해제·켜짐·실행), `WorldTicks.cpp`(`ExecuteTick` kind 갈래), `World.cpp`(Shutdown·초기화 되돌림 해제), `WorldTickDependencies.cpp`(`DumpTickGraph` 이름 "Subsystem 이름"), `WorldTypes.h`(`SubsystemTickFunctionCount`·`TickKindSubsystem`), `TickScheduler.h`(`TickTarget.slot`).
- 시험(`World/Tests/WorldSubsystemTickFunctionTests.cpp`): `World_SubsystemTickFunctionPhasesAndPriority`, `…PauseAndEnabled`, `…UnregisterDuringRunAndShutdown`, `…Errors`, `…BeginPlayRegistrationAndDisableDuringRun`, `…RejectedDuringInitializeRollback`.

### 16.9 호스트 준비 시점(RocksStrata ST10e, 2026-12-26)

Engine Subsystem 가운데에는 호스트가 만든 재료를 붙여야 일하는 것이 있다(렌더 장면 연결 `RenderSceneEngineSubsystem::Attach`). 기본 맵은 client 시작(`GameInstanceClient::OnEngineReady`)에서 열리므로, World가 이 재료를 찾기 전에 붙일 자리가 필요하다.

- `EngineLoopHooks::OnSubsystemsReady(Engine&)`를 Engine Subsystem 초기화와 World 클래스 확인이 끝난 뒤, client 시작 전에 한 번 부른다. 기본 구현은 아무 일도 하지 않고 성공한다.
- 이때 World는 없다. 엔진 게임 스레드이고 객체 소유 권한 안이다.
- 실패하면 초기화가 새 단계 `HostSetup`의 그 오류로 끝난다. client는 시작하지 않고, 이미 초기화한 Subsystem은 평소처럼 정리한다.
- 붙인 것은 붙인 쪽이 거둔다. `Shutdown`에 짝이 되는 호출은 두지 않는다. 연결을 맺은 호스트가 `Shutdown`을 부르는 쪽이라 순서를 스스로 정한다.

| 결정 | 내용 | 이유 |
| --- | --- | --- |
| ERD251 | 호스트 준비는 `EngineLoopHooks`의 함수 하나로 둔다 | 호스트는 이미 이 객체를 넘긴다. client를 감싸는 방법은 `GameInstanceClient`가 상속을 막아 쓸 수 없고, Subsystem 형식마다 설정 값을 두면 Engine이 렌더를 알아야 한다 |

시험: `Engine_HostSetupRunsBetweenSubsystemsAndClientStart`(차례, 실패하면 client를 시작하지 않고 정리).

### 16.10 편집 World에서 도는 subsystem(지형 TN11c, 2026-12-25)

편집 World는 Tick하지 않는다. `World::UpdateEditorFrame`이 프레임마다 시계와 시스템 상태만 맞춘다([Rocks Strata 37.18절](../RocksStrata/37-LevelViewport.ko.md)). 그래서 16.5절의 tickable subsystem은 에디터에서 한 번도 돌지 않았다. 카메라 둘레에 grass를 만드는 시스템과, 콘솔 변수가 바뀌면 지형의 렌더 값을 다시 보내는 처리가 에디터에서 빠졌다. UE는 `FTickableGameObject::IsTickableInEditor`가 참인 것을 편집 World의 Tick에서도 부른다.

- 고르는 것은 16.5절의 `TickInEditor()`다(ERD202). `IsTickable()`과 함께 참이면 `UpdateEditorFrame`이 `OnTick`을 부른다. 초기화 순서이고, 자리는 미룬 편집 효과 → 넘긴 지연 변경 → **여기** → 넘긴 지연 변경 → 시스템 상태 다시 보내기다. 만든 component가 그 프레임의 장면에 실린다.
- 게임플레이를 진행하는 subsystem은 켜지 않는다. 화면에 보일 것을 편집 결과에 맞추는 것만 켠다.
- 같은 함수의 끝에서 대기 중인 파괴를 Tick과 같은 예산(`MaxFrameDestroyRounds`)으로 정리한다. 앞에서는 저장이 `Settle`할 때까지 지운 것이 장면에 남았다. `HasPendingFrameUpdates`도 파괴 대기를 센다.
- 여러 프레임에 나눠 일하는 subsystem은 `WantsEditorFrame()`으로 남은 일을 알린다(16.5절, ERD250). `IsSettled`에는 들지 않으므로 저장을 막지 않는다.

시험: `WorldSubsystem_EditorFrameTicksEditorSubsystems`(켠 것만 돎, 프레임 delta, 안팎에서 요청한 파괴의 정리, 남은 일 알리기).

### 16.11 World를 끝내기 직전(RocksStrata ST10d1b, 2026-12-27)

호스트가 게임 World의 객체를 쥐는 일이 있다. 편집기는 도는 게임의 Actor를 고치려고 World마다 편집 문서를 연다. 문서의 실행 취소 기록은 그 World의 객체 저장소와 타입을 쥐므로, World가 끝나기 전에 놓지 않으면 World가 끝나지 못한다. `OnWorldDestroyed`(16.7절)는 정리가 끝난 뒤라 늦다.

- `EngineLoopHooks::OnWorldEnding(Engine&, World&)`를 World를 끝낼 때 `EndPlay`보다 먼저 부른다. World와 Actor가 모두 살아 있다. 기본 구현은 아무 일도 하지 않는다.
- World를 스스로 끝내는 쪽은 `Engine::AnnounceWorldEnding(World&)`을 먼저 부른다. `GameInstance`가 그렇다. 맵을 옮길 때와 끝낼 때 자기가 플레이어를 내보내고 `EndPlay`를 부른 뒤에야 `DestroyWorld`에 온다. 거기서 알리면 Actor가 이미 없다. 게임 쪽 `OnWorldEnding`(44.9절)보다도 앞이다. `DestroyWorld`는 알리지 않은 World만 알린다.
- `Engine::IsWorldEnding(World&)`은 알렸거나 파괴가 미뤄진 World면 참이다.
- World마다 한 번이다. 밖에서 쥔 것이 있어 끝내지 못하고 다음 프레임에 다시 시도할 때는 부르지 않는다.
- 맵을 옮길 때, `DestroyWorld`를 부를 때, 엔진을 끝낼 때 모두 온다. 만들다 실패한 World에는 오지 않는다.
- 이 안에서 부른 `DestroyWorld`는 다른 정리 hook과 같이 미뤄진다.

| 결정 | 내용 | 이유 |
| --- | --- | --- |
| ERD252 | World를 끝내기 직전의 알림을 `EngineLoopHooks`에 둔다 | 게임 Subsystem이 아니라 호스트가 쥔 것을 놓는 자리다. UE의 `FWorldDelegates::OnWorldBeginTearDown`과 같은 때다 |

시험: `Engine_WorldEndingComesOnceBeforeEndPlay`(살아 있는 Actor, 다시 시도할 때 한 번, 미룬 World, 엔진 끝), `PlayerSession_HostHearsTheEndingBeforePlayersLeave`(맵 이동과 엔진 끝에서 Logout보다 먼저).

### 16.12 World를 만든 직후(RocksStrata ST10d6, 2026-12-28)

호스트가 게임 World마다 무엇을 등록해야 할 때가 있다. 편집기는 조종을 놓은 화면의 카메라를 스트리밍 소스로 등록한다. `BeginPlay` 앞에서 셀을 기다리므로(WorldStreaming 4.7.3절) 그보다 먼저여야 하고, 게임이 맵을 옮겨 만드는 World에도 등록해야 한다.

- `EngineLoopHooks::OnWorldCreated(Engine&, World&)`를 `CreateWorld`가 World를 초기화한 뒤, `BeginPlay`를 부르기 전에 부른다. World마다 한 번이다. 기본 구현은 아무 일도 하지 않는다.
- World Subsystem은 모두 초기화되었고 Actor와 플레이어는 아직 없다. World는 아직 엔진의 목록에 없으므로 `DestroyWorld`를 부르지 않는다.
- 초기화에 실패한 World에는 오지 않는다. 온 뒤에 `BeginPlay`가 실패하면 `OnWorldEnding` 없이 사라진다. World에 등록만 한 것은 World와 함께 없어지므로 거두지 않아도 된다.

| 결정 | 내용 | 이유 |
| --- | --- | --- |
| ERD255 | World를 만든 직후의 알림을 `EngineLoopHooks`에 둔다 | `OnWorldEnding`과 짝이다. UE의 `FWorldDelegates::OnPostWorldInitialization`과 같은 때다. `GameInstanceSubsystem::OnWorldOpening`은 게임이 고른 목록에서 만들어 호스트의 객체를 넘길 길이 없다 |

시험: `Engine_WorldCreatedComesBeforeBeginPlay`(시작하기 전, World마다 한 번, 초기화 실패).
