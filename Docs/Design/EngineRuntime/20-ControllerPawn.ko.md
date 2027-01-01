# 엔진 런타임 — 20. Controller·Pawn(S12)

[목차](README.ko.md)

## 20. Controller·Pawn(S12)

설계일 2026-11-23. UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`.

### 20.1 UE 5.8 계약

- `AController::Possess` → `OnPossess`: 기존 Pawn UnPossess → 대상 Pawn의 기존 Controller UnPossess → `Pawn::PossessedBy`(Owner·Controller·PlayerState 연결, `NotifyControllerChanged`) → `SetPawn`(Pawn·이동 컴포넌트 Tick이 Controller Tick 뒤) → `SetControlRotation` → `Pawn::DispatchRestart`(`E/Private/Controller.cpp:320–384, 495–540`, `E/Private/Pawn.cpp:671–711`).
- `UnPossess` → `OnUnPossess` → `Pawn::UnPossessed`(PlayerState·Owner·Controller 해제, Pawn 입력 컴포넌트 파괴, `NotifyControllerChanged`) → `SetPawn(null)`(`Controller.cpp:386–419`, `Pawn.cpp:713–751`).
- Pawn 파괴: `APawn::Destroyed`(EndPlay 전)가 `DetachFromControllerPendingDestroy` → `Controller::PawnPendingDestroy`(UnPossess, PlayerState 없는 Controller는 자신도 파괴)(`Pawn.cpp:550–562, 1112–1124`, `Controller.cpp:421–440`). Controller 파괴는 기본적으로 Pawn을 남긴다(`Controller.cpp:595–612`).
- PlayerController: Login 중 PostInit에서 PlayerState·`PlayerCameraManager` 생성(`E/Private/PlayerController.cpp:1069–1090`), `SetPlayer(LocalPlayer)`로 양방향 연결과 입력 시스템 초기화(5346–5400, 756–776). Tick은 `PlayerTick`(입력 처리) 뒤 `Tick`(5636–5685). 카메라는 모든 tick group과 타이머·tickable 뒤, PostUpdateWork 전에 `UpdateCameraManager`(`E/Private/LevelTick.cpp:1778–1883`, `PlayerController.cpp:6477–6493`).
- Pawn 입력 컴포넌트는 로컬 PlayerController가 possess할 때 `PawnClientRestart`에서 만들고(`Pawn.cpp:509–525`) UnPossessed에서 없앤다. 입력 스택은 push된 것 > Controller > LevelScript > Pawn(`PlayerController.cpp:2668–2740`).
- AI: `AutoPossessAI`가 Pawn PostInit에서 `SpawnDefaultController`(`Pawn.cpp:145–158, 384–406`).

### 20.2 프레임워크 내부 hook

이 절의 클래스는 17.8절의 `OnFrameworkPreAwake`·`OnFrameworkPostAwake`·`OnFrameworkEndPlay`(ERD19)로 엔진 처리를 한다. `OnFrameworkPostAwake`는 그 Actor의 모든 Component `OnAwake` 뒤라 UE `PostInitializeComponents`와 같은 자리다(자동 Possess가 Pawn·Component 초기화 뒤에 일어난다).

### 20.3 Controller

`Controller : Actor`(배치 불가). 가진 것: `pawn`, `playerState`, `controlRotation`(`Rotator`, 도 단위 — UE `FRotator`), `state`(`Inactive`·`Playing`·`Spectating`).

| API | 순서·규칙 |
|---|---|
| `Possess(pawn)` | 권한 확인(서버·standalone) → `OnPossess` → Pawn이 바뀌었으면 `OnPossessedPawnChanged(old, new)` 이벤트 |
| `OnPossess(pawn)`(virtual) | 기존 Pawn UnPossess → 대상의 기존 Controller UnPossess → `pawn.PossessedBy(this)` → `SetPawn` → `SetControlRotation(pawn 회전)` → `pawn.Restart()` |
| `UnPossess()`·`OnUnPossess()` | `pawn.UnPossessed()` → `SetPawn(null)` |
| `SetPawn` | Pawn Tick에 Controller Tick 선행을 건다(15.3절 자동 간선, UE `AddPawnTickDependency`). 바뀌면 이전 간선을 뗀다 |
| `PawnPendingDestroy(pawn)` | UnPossess → `state = Inactive` → PlayerState가 없으면 자신 파괴 |
| `OnFrameworkPostAwake` | PlayerState 생성(PlayerController는 언제나, AiController는 `wantsPlayerState`일 때) → `GameplayWorldSubsystem`에 등록 |
| `OnFrameworkEndPlay` | GameDirector가 있고 PlayerState가 있으면(UE `Controller.cpp:597`) 사유와 무관하게 `Logout`(UE는 `Destroyed`에서 부르고, 전환·종료에서도 PlayerController를 `DestroyActor`로 지워 결국 부른다 — 21.3절) → PlayerState 파괴 → UnPossess(Pawn은 남긴다) → 등록 해제 |

### 20.4 Pawn

`Pawn : Actor`. 가진 것: `controller`, `playerState`, `autoPossessAi`(`Disabled`·`PlacedInWorld`·`Spawned`·`PlacedInWorldOrSpawned`), `aiControllerType`.

- `PossessedBy(controller)`: Owner = controller → controller·PlayerState 연결 → 사용자 hook `OnPossessed(Controller&)` → 바뀌었으면 `OnControllerChanged(old, new)`.
- `UnPossessed()`: PlayerState·Owner·controller 해제 → 입력 연결 해제 → `OnUnpossessed()` → `OnControllerChanged`.
- `Restart()`: 사용자 hook `OnRestart()`(UE `Restart` — 이동 정지·입력 소비는 이동 컴포넌트가 생기면 그쪽 일).
- `OnFrameworkPostAwake`: `autoPossessAi`가 맞으면(배치 여부는 21.2절 7단계 `populate` 중이면 배치) `aiControllerType`으로 AiController를 spawn해 Possess(UE `SpawnDefaultController`).
- `OnFrameworkEndPlay`: Controller가 있으면 `controller.PawnPendingDestroy(this)`(UE `DetachFromControllerPendingDestroy`).
- `GetControlRotation()`: Controller가 있으면 그 값(UE도 Controller에 위임).

### 20.5 PlayerController

`PlayerController : Controller`. 가진 것: `localPlayer`(handle — 엔진 Registry 객체), `playerInput`(그 프레임 입력 스냅숏), `cameraDirector`(handle).

- `OnFrameworkPostAwake`: Controller 부분(PlayerState) → CameraDirector spawn(Owner = 이 PlayerController) → `state = Spectating`.
- `SetPlayer(LocalPlayer&)`: 양방향 연결(LocalPlayer의 PlayerController handle) → `playerInput` 초기화 → Spectating이면 관전 시작 상태 유지.
- 원격 플레이어도 받도록 인자를 공통 기반 `Player`로 넓히는 것은 [44.5절](44-NetworkWorld.ko.md)이다(설계만).
- **PlayerTick.** PlayerController의 `OnTick`은 엔진이 닫고(`final`) ① `TickPlayerInput`(LocalPlayer의 `InputSource`에서 이번 프레임 키·마우스·게임패드 상태를 `playerInput`으로 복사) → ② `OnPlayerTick(ctx)`(UE `PlayerTick` — 입력 해석) → ③ `OnControllerTick(ctx)`(UE `Tick` 본문) 순으로 부른다. Pawn은 `Controller().PlayerInput()`으로 읽는다.
- **pause.** PlayerController Tick은 `tickWhenPaused`가 참이다(UE `PlayerController.cpp:204`). pause 중에는 ① `TickPlayerInput` → ③ `OnControllerTick`만 부르고 ② `OnPlayerTick`은 건너뛴다(UE pause 중 `TickPlayerInput`·`Tick`만 — `PlayerController.cpp:5504–5519`). pause 해제 입력은 `OnControllerTick`에서 `ctx.paused`를 보고 처리한다.
- **입력 스택**(UE `PushInputComponent`·`BuildInputStack`)과 Pawn 입력 컴포넌트(`SetupPlayerInputComponent`)는 `InputComponent`(입력 액션·매핑 — [컴포넌트 도입](../ComponentCatalog/04-Prerequisites.ko.md) CR21·CR26)와 함께 들인다. 이 단계는 9절 경계(PlayerController가 LocalPlayer `InputState`를 읽는다)까지다.
- **커서 자리와 화면 크기**(2026-12-30, ERD266).
  - `GetMousePosition(x, y)`(UE 같은 이름)는 게임 화면 전체를 기준으로 한 커서의 pixel 자리다. 메뉴나 게임 UI가 입력을 가져가도 맞는다. 자리를 모르면 거짓이고 `x`·`y`를 바꾸지 않는다.
  - `GetViewportSize(x, y)`(UE 같은 이름)는 게임 화면 전체의 pixel 크기다. 화면을 나눠도 플레이어의 자리가 아니라 전체다. 화면이 없으면 0이다.
  - 호스트가 `GameScreenState`(크기, 커서)를 `GameInstance::SetGameScreen(screen)`으로 넣는다. 프레임마다 게임 틱 앞, 게임 UI가 입력을 거르기 앞이다. 그래서 창 크기가 바뀐 프레임에도 둘이 맞는다.
  - 커서는 `GameScreenState::TrackMouse(events)`가 거르기 전 이벤트로 따라간다. `InputState`의 커서는 게임이 받은 이동만 알아서, 메뉴가 열린 동안 옛 자리에 머문다.
  - `GameInstance`는 지금 `PlayerController`에 바로 건네고, 뒤에 로그인하는 것에는 `SetPlayer` 뒤에 건넨다. 틀린 값은 `InvalidArgument`이고 앞 값이 남는다. `ClearPlayer`는 빈 값으로 되돌린다.
  - 기본 맵은 엔진 초기화 안에서 열린다. 창을 먼저 만드는 호스트는 `GameInstanceConfig::gameScreenSize`로 첫 크기를 준다.
  - 호스트는 Sandbox 창과 Strata의 Tryout 화면이다. Tryout은 첫 배치 전에는 크기를 몰라 0이다. 최소화한 Sandbox 창은 앞 크기를 둔다.
- `OnPossess`는 Controller 부분 뒤 `state = Playing`, CameraDirector view target = Pawn.
- `OnUnPossess`는 view target을 자신으로 되돌린다.
- `OnFrameworkEndPlay`: CameraDirector 파괴 → Controller 부분 → LocalPlayer 연결 해제. 로컬 플레이어가 없는(접속 끊김) PlayerController만 Pawn도 파괴한다(UE `PawnLeavingGame`).

### 20.6 CameraDirector(최소)

`CameraDirector : Actor`(배치 불가, UE `APlayerCameraManager`, 계획 20.5절 정본). 이 단계의 범위:

- view target(`ObjectHandle`, 기본은 소유 PlayerController)과 결과 `CameraView{location, rotation, fov}`. `fov` 기본 90도(UE `DefaultFOV`).
- `UpdateCamera(deltaSeconds)`: LateUpdate 시작 엔진 단계 `CameraUpdate`(15.4절)에서 PlayerController 등록 순서대로 부른다. pause 중에는 부르지 않는다(UE `LevelTick.cpp:1844–1851` — 15.4절). view target의 root SceneComponent 월드 Transform을 결과로 쓴다. view target이 Pawn이면 회전은 Controller `controlRotation`이다(UE 기본 `CalcCamera` — 카메라 컴포넌트가 없을 때 eye 위치·control rotation).
- 사용자 hook `OnUpdateView(CameraView&)`로 결과를 고칠 수 있다.
- 카메라 컴포넌트 우선(UE `CalcCamera`의 `UCameraComponent`)은 CM0c(23.4절), blend·camera modifier·시점 제한·fade·shake는 CR29([37장](37-CameraSystem.ko.md))가 넓힌다.

### 20.7 AiController(최소)

`AiController : Controller`. `wantsPlayerState`(기본 거짓), Possess·UnPossess hook만. focus·control rotation·brain·경로 추종·이동 요청은 [39장](39-AiController.ko.md)(CR39), perception은 CR31·CM16이다.

### 20.8 S12 구현 계약

| 대상 | S12 내용 |
|---|---|
| `Controller` | `PawnHandle`·`PlayerStateHandle`·`ControlRotation`(`Rotator<double>`)·`SetControlRotation`·`State`(`ControllerState`). `Possess`(권한 — GameplayWorldSubsystem이 있고 권한이 없으면(Client) `InvalidArgument`, 대상이 Pawn이 아니면 `InvalidArgument`) → `virtual OnPossess` → 바뀌었으면 `virtual OnPossessedPawnChanged(old, new)`. `UnPossess` → `virtual OnUnPossess`. `PawnPendingDestroy`. `wantsPlayerState`(protected). 프레임워크 hook은 PlayerController가 이어 쓰므로 Controller에서는 닫지 않고 PlayerController·AiController에서 `final`로 닫는다 |
| `Pawn` | `ControllerHandle`·`PlayerStateHandle`·`IsPlacedInWorld`·`GetControlRotation`, `autoPossessAi`(기본 `PlacedInWorld` — UE `Pawn.cpp:53`)·`aiControllerType`(protected). 사용자 hook `OnPossessed(controller)`·`OnUnpossessed()`·`OnControllerChanged(old, new)`·`OnRestart()` |
| `PlayerController` | `PlayerHandle`·`PlayerInput()`(`input::InputState` 스냅숏)·`CameraDirectorHandle`. `OnTick`을 닫고 `TickPlayerInput` → `OnPlayerTick`(pause 중 생략) → `OnControllerTick`. 생성자에서 `tick`·`tickWhenPaused`를 켠다 |
| `CameraDirector` | `ViewTarget`·`SetViewTarget`·`View()`(`CameraView{location, rotation, fov = 90}`)·`UpdateCamera(dt)`·사용자 hook `OnUpdateView(CameraView&)`. view target이 Controller면 위치는 직전 값을 두고 회전만 그 controlRotation이다(Controller는 root가 없다) |
| `AiController` | `wantsPlayerState` 기본 거짓 |
| `GameDirector` | `playerControllerType`·`defaultPawnType`·`aiControllerType`(protected), `Login(localPlayer)`(PlayerController 지연 Spawn → FinishSpawning → `InitNewPlayer`), `PostLogin` → `HandleStartingNewPlayer` → `RestartPlayer`(`FindPlayerStart` → `SpawnDefaultPawnFor` → `FinishRestartPlayer`: Possess → controlRotation = 시작 위치 회전(roll 0 — UE와 같다)), `RestartPlayer`는 파괴 대기 Controller면 하지 않고 Pawn이 있으면 다시 쓰며, 막혀서 Pawn을 만들지 못하면 구경하는 채로 두고(19.2절 ERD277), 만든 Pawn을 Possess하지 못하면 파괴한다(UE `FailedToRestartPlayer`), `Logout`. 모두 `virtual`이며 기본 흐름은 `GameDirector::이름`으로 부른다 |
| `GameplayWorldSubsystem` | Controller 목록(등록 순서), 권한(`HasAuthority` — NetMode가 Client가 아니면 참), 배치 중 표시(`IsPopulating` — OpenWorld가 `populate` 동안 `World::SetPopulating`으로 세운다), 엔진 단계 `CameraUpdate`를 맡아 PlayerController 등록 순서로 `UpdateCamera`를 부른다 |
| `GameInstance`·`LocalPlayer` | `CreateLocalPlayer(controllerId, spawnPlayerController = true)`(현재 World가 Playing이고 Director가 있으면 바로 Login), `RemoveLocalPlayer`가 그 PlayerController를 파괴, `LocalPlayer::PlayerControllerHandle`, `GameInstance::SetLocalPlayerInput(player, input)`(LocalPlayer 입력 원천과 현재 PlayerController를 함께 바꾼다 — PlayerController는 엔진 Registry를 빌리지 않고 입력 원천 포인터만 든다) |

- **Login 자리.** OpenWorld는 `populate` 뒤 LocalPlayer마다 Login(Director가 있을 때만 — Client·편집 World는 Login이 없다) → `SetPlayer` → `PostLogin`을 하고 BeginPlay한다. 실패하면 단계 이름 `Login`으로 새 World를 정리한다.
- **정리(21.3절).** OpenWorld의 이전 World 정리와 `OnEngineShutdown`은 LocalPlayer마다 Spawn된 Pawn(`IsPlacedInWorld`가 거짓)을 먼저, 그다음 PlayerController를 `DestroyActor`로 대기에 넣고 `EndPlay`를 부른다. `EndPlay`가 대기 큐를 넣은 순서대로 먼저 정리하므로 Pawn → PlayerController(`Logout`) → 나머지 순서가 된다.
- **배치 판정.** `IsPlacedInWorld`는 Pawn `OnFrameworkPostAwake` 때 GameplayWorldSubsystem의 `IsPopulating`이다(레벨 에셋이 생기면 Level 적재 출처로 바꾼다). AI 자동 Possess도 이 값을 쓰며, GameplayWorldSubsystem이 없거나 권한이 없거나 Game·Tryout World가 아니면 하지 않는다(UE `IsGameWorld`·Authority).
- **리뷰 반영(S12).** Spawn Transform을 `OnFrameworkPostAwake` 전에 적용한다(17.3절). AI 자동 Possess가 Spawn 회전을 controlRotation으로 받게 하려는 것이다. OpenWorld의 Login 반복은 LocalPlayer handle을 복사해 돈다. 그 동안 현재 World를 새 World로 둔다(hook 안의 `RemoveLocalPlayer`가 PlayerController를 지우도록). Login·BeginPlay가 실패하면 현재 World와 LocalPlayer→PlayerController 연결을 되돌린다. 전환·종료 정리에서는 `World::EndPlay`가 PlayerState에 먼저 그 정리 사유를 매긴다. 그래서 PlayerController가 부르는 `DestroyActor(playerState)`는 사유를 바꾸지 않는다(첫 사유 유지, 17.2절).
- **ERD266 화면 상태를 시점·입력과 따로 넣는다.** `PlayerSceneView`는 장면을 그린 프레임에만 있고 그 플레이어의 자리만 안다. `InputState`는 게임 UI가 거른 뒤의 것이다. UE는 둘 다 `UGameViewportClient`가 주며, `FSceneViewport`는 입력을 게임에 주지 않을 때도 커서 자리를 갱신한다. 그래서 `GameInstance`가 화면 상태를 따로 받아 건넨다.
- **Tick 간선.** `SetPawn`은 Pawn `OnTick` → Controller `OnTick` 선행을 Framework 출처로 건다. 한쪽이 OnTick을 켜지 않았으면 걸지 않는다(오류 아님).

### 20.9 시험(완료 조건)

- Possess 순서(기존 해제 → PossessedBy → SetPawn 간선 → ControlRotation → Restart)와 이벤트, 다른 Controller의 Pawn 빼앗기.
- UnPossess, Pawn 파괴 → Controller Inactive(PlayerState 유지), AI는 자신도 파괴, Controller 파괴 → Pawn 남음·Logout이 EndPlay 전.
- SetPawn 간선: 같은 단계에서 Pawn Tick이 Controller Tick 뒤, Pawn 교체 시 간선 이동.
- PlayerTick: 입력 스냅숏 → OnPlayerTick → OnControllerTick 순서, 헤드리스 입력 주입, pause 중 OnPlayerTick 생략.
- CameraDirector: 갱신 자리(LateUpdate 시작, Timers·tickable 뒤), view target 기본·Possess 뒤 Pawn·UnPossess 뒤 복귀, pause 중 갱신 안 함·단일 스텝 프레임은 갱신.
- PlayerState 수명(S11에서 옮김): Controller가 만들고 GameState에 등록, Pawn 파괴에도 유지, Controller 파괴 때 제거.
- 커서 자리와 화면 크기: 이동·단추·휠·나감 추적, 모르면 거짓이고 값 유지, 시점과 입력 원천 없이도 앎, 첫 World는 설정의 크기, 다시 연 World와 뒤에 더한 플레이어가 받음, 연결이 끊기면 빈 값, 틀린 값 거부. Tryout은 초점이 없거나 게임 UI가 입력을 모두 가져가도 커서를 알고, 크기가 바뀐 첫 프레임에 새 크기를 안다.
- AutoPossessAI 네 값 × 배치·spawn.
