# 엔진 런타임 — 19. GameDirector·GameState·PlayerState(S11)

[목차](README.ko.md)

## 19. GameDirector·GameState·PlayerState(S11)

설계일 2026-11-23. UE 경로 약어: `E/` = `Engine/Source/Runtime/Engine/`. 이름은 2절(GameDirector = UE `AGameModeBase`, GameState = `AGameStateBase`, PlayerState = `APlayerState`).

### 19.1 UE 5.8 계약

- GameMode는 Actor 초기화 전에 spawn한다(`SetGameMode` — 서버·standalone만, `E/Private/World.cpp:5927–5941`). 클래스 우선순위(`E/Private/GameInstance.cpp:1529–1603`): 맵 WorldSettings `DefaultGameMode`로 시작하고 URL `?Game=`이 풀리면 그것이 덮는다 → 둘 다 비었을 때만 맵 접두 별칭 → 그래도 비면 프로젝트 기본(`GetGlobalDefaultGameMode` — 전용 서버면 서버 기본) → 그래도 비면 raw `AGameModeBase`이고 이때는 `OverrideGameModeClass`를 부르지 않는다. 앞 단계에서 정했으면 GameInstance `OverrideGameModeClass`를 거친다.
- `InitGame`은 Actor 초기화(`RouteActorInitialize`) 전에 부르고 이때 GameState는 아직 없다(`World.cpp:6032–6034`, `E/Private/GameModeBase.cpp:82–105`). GameState는 GameMode의 `PreInitializeComponents`에서 spawn하고 `InitGameState`로 클래스 정보를 넘긴다(`GameModeBase.cpp:116–144`). GameState의 PostInit이 World에 자신을 등록하고 이미 있는 PlayerState를 모은다(`E/Private/GameStateBase.cpp:54–75`).
- `StartPlay` → `GameState::HandleBeginPlay` → `WorldSettings::NotifyBeginPlay`(모든 Actor `DispatchBeginPlay`, `SetBegunPlay(true)`) → `NotifyMatchStarted`(`GameModeBase.cpp:204–207`, `GameStateBase.cpp:205–211`, `E/Private/WorldSettings.cpp:363–386`).
- PlayerState는 Controller가 PostInit에서 spawn(Owner = Controller)하고(`E/Private/Controller.cpp:652–694`, `E/Private/PlayerController.cpp:1073–1077`), PlayerState PostInit에서 `GameState::AddPlayerState`, Destroyed에서 `RemovePlayerState`(`E/Private/PlayerState.cpp:139–150, 204–210`). Pawn이 죽거나 possession이 바뀌어도 유지되고 Controller 파괴 때 `CleanupPlayerState`로 없앤다.
- GameMode가 없는 World(client·편집)는 `InitGame`·`StartPlay`가 없고, client는 GameState 복제가 BeginPlay를 트리거한다(`GameStateBase.cpp:196–203`).

### 19.2 GameDirector

`GameDirector : Actor`(배치 불가, 서버·standalone 전용). 가진 것과 hook:

| 항목 | 뜻 | UE |
|---|---|---|
| `gameStateType`·`playerControllerType`·`playerStateType`·`defaultPawnType`·`aiControllerType` | 만들 클래스(TypeId, 기본은 엔진 기본 클래스). 파생은 생성자에서 정한다 | `GameStateClass` 등 |
| `InitGame(MapDesc options)` | FinishSpawning 전에 부른다. options 해석 | `InitGame` |
| `OnFrameworkPreAwake`(17.8절, 사용자 `OnAwake` 전) | GameState spawn → `InitGameState` | `PreInitializeComponents` |
| `Login(LocalPlayer&) → Result<ObjectHandle>` | PlayerController spawn(지연) → FinishSpawning → `InitNewPlayer` | `Login` |
| `PostLogin(PlayerController&)` | `OnPostLogin` hook → `HandleStartingNewPlayer` | `PostLogin` |
| `HandleStartingNewPlayer`·`RestartPlayer`·`FindPlayerStart`·`SpawnDefaultPawnFor`·`FinishRestartPlayer` | 21.2절 9단계 | 같은 이름 |
| `Logout(Controller&)` | PlayerController 파괴 때(EndPlay 전) | `Logout` |
| `StartPlay()` | `GameState::HandleBeginPlay`를 부른다 | `StartPlay` |

- 사용자 재정의는 UE와 같은 이름의 `virtual`로 두되, 엔진 순서를 깨지 않도록 각 단계의 기본 구현은 `protected` 도우미로 노출한다(파생이 기본 흐름을 그대로 부를 수 있게).
- 경기 상태 기계(UE `AGameMode`의 MatchState — WaitingToStart·InProgress·WaitingPostMatch)는 후속이다. GameDirector는 `AGameModeBase` 범위다.
- 네트워크 접속 승인·원격 플레이어 Login·끊김과 재접속 hook은 [44.5절](44-NetworkWorld.ko.md), 월드 전환 이어받기는 44.7절이다(설계만).
- **PlayerStart 선택.** `PlayerStart : Actor`(배치 표지, root Transform만). `FindPlayerStart`는 이름 일치(`options`의 `?start=`) → PlayerStart 중 **Spawn 순번**(World가 Actor마다 매기는 단조 증가 번호 — `populate` 순서가 그대로 남는다. Level `actors_`는 순서를 보장하지 않으므로 쓰지 않는다 — 7.2절)이 가장 작은 것 → 원점이다. UE `ChoosePlayerStart`는 겹치지 않은 자리 중 무작위를 쓴다. Rocks는 재현성(결정적 시험)을 위해 첫 번째로 두고(문서화된 차이, 무작위가 필요하면 파생이 재정의), 겹침은 아래의 "빈 시작 위치"가 본다.
- **PlayerStart 목록**(2026-12-30, ERD267). `PlayerStart`는 프레임워크 PostAwake에서 `GameplayWorldSubsystem::PlayerStarts`에 들고 EndPlay에서 빠진다. `FindPlayerStart`는 World의 Actor 대신 이 목록만 보므로 접속 비용이 Actor 수와 무관하다. 고르는 규칙은 위와 같고 목록의 순서에는 기대지 않는다. 목록에는 파괴를 요청했지만 아직 정리되지 않은 것이 남을 수 있어 고를 때 거른다. 이 Subsystem이 없는 World와 게임 hook이 돌지 않는 편집 World에서는 전처럼 Actor에서 찾는다. `FindPlayerStart`를 재정의하는 게임도 이 목록을 쓴다.
- **빈 시작 위치**(2027-01-01, ERD277). Pawn은 막힌 자리에 만들지 않으므로(물리 모듈 5.7절) 시작 위치도 빈 것을 고른다. 이름이 맞는 것이 있으면 그것들만, 없으면 모두가 후보다. 후보를 Spawn 순번 차례로 보아 첫 빈자리, 그런 것이 없으면 옮겨서 놓을 수 있는 첫 자리, 그것도 없으면 순번이 가장 작은 것이다. UE는 이름이 맞는 첫 것을 겹침을 보지 않고 쓰고, 이름이 없는데 모두 막혔으면 원점을 쓴다. 같은 이름을 여럿 두는 것은 한 팀의 자리를 여럿 두는 것이므로 그 안에서도 빈 것을 고른다.
  - 놓아 볼 Pawn은 `defaultPawnType`을 지연 Spawn한 견본이고 고른 뒤 없앤다. Rocks에는 UE의 클래스 기본 객체가 없다. 견본은 깨우지 않으므로 hook이 불리지 않고, `transient`라 난수 순번도 쓰지 않는다. `OnAwake`에서 충돌을 만드는 Pawn은 충돌이 없는 것으로 본다(UE의 기본 객체도 native Component만 안다). 루트의 상대 Transform과 시작 위치의 크기까지 곱해 실제로 설 자리와 크기로 본다.
  - 후보가 하나뿐이면 견본을 만들지 않는다. 이미 Pawn이 있는 Controller는 그 Pawn을 다시 쓰고, 구경만 하는 플레이어(`MustSpectate`)에게는 Pawn을 만들지 않으므로 겹침을 보지 않는다.
  - 아직 읽지 않은 스트리밍 셀의 것은 막지 않는다. 그런 곳의 시작 위치는 비어 보인다.
  - 모두 막혀 Pawn을 만들지 못하면 Warning을 남기고 Controller는 구경하는 채로 남는다(UE와 같다). 엔진은 다시 해 보지 않는다. 게임이 자리가 난 뒤 `RestartPlayer`를 부른다.
  - UE `AController::StartSpot`(지난 자리를 다시 씀)과 `APlayerStartPIE`는 없다. Strata의 "여기서 시작"은 Strata가 정한다.
- **시작 위치가 없을 때**(ERD278). 원점은 누가 고른 자리가 아니다. `SpawnDefaultPawnFor`는 `start`가 null이거나 그 자리를 알 수 없으면 `AdjustOrSpawn`으로 만든다. 바닥이 원점을 지나는 맵에서도 전처럼 시작하고, `StartSpectatorAt`이 만든 뒤 보던 자리로 옮길 수 있다. UE는 이때도 클래스의 값을 쓰므로 Pawn을 만들지 못할 수 있다.

| 결정 | 내용 | 이유 |
|---|---|---|
| ERD267 | PlayerStart가 스스로 목록에 들고 난다 | 객체 10만 개인 서버에서 접속 한 번에 약 7 ms가 이 순회였다(Networking 측정). UE의 `TActorIterator<APlayerStart>`도 클래스별 목록만 돈다 |
| ERD277 | 시작 위치는 Spawn 순번 차례의 첫 빈자리다 | UE는 빈자리 가운데 무작위다. 재현성 때문에 첫 번째로 두되, 늘 같은 자리를 주면 여럿이 접속할 때 뒤 사람의 Pawn을 만들지 못한다 |
| ERD278 | 시작 위치가 없으면 막혀도 만든다 | 시작 위치를 놓지 않은 맵과 시험이 전처럼 돈다 |

### 19.3 클래스 선택과 생성 조건

- GameDirector는 World 종류가 `Game`·`Tryout`이고 `NetMode`가 `Client`가 아닐 때만 만든다(UE: 서버·standalone만, 편집 World 없음).
- 타입 우선순위(UE 19.1절과 같다 — [WorldSettings](../WorldSettings/04-SaveLoadStart.ko.md) 4.4절 4·WTD12):
  1. 여는 쪽 지정 `MapDesc::directorType`(UE URL `?Game=` 자리 — 맵 값을 덮는다). `?Game=` 옵션 별칭은 후속이고 생기면 이 자리다.
  2. 유효 WorldSettings의 `directorOverride`(UE `DefaultGameMode`). prepare가 주 Level을 예약했으면 맵의 것이고, 없으면 persistent Level의 것이다.
  3. 맵 접두 별칭(후속 — 앞 둘이 비었을 때만).
  4. GameInstance `defaultDirectorType`(프로젝트 기본 — 40장, 전용 서버 기본 포함).
  5. 모두 비면 `GameDirector`이고 이때는 `OverrideDirectorType`을 부르지 않는다. 1–4에서 정했으면 GameInstance `virtual OverrideDirectorType(TypeId)`를 거친다.
- 선택한 타입이 `GameDirector` 파생이 아니면 Error 한 줄(`DiagInvalidDirectorType`) 뒤 `InvalidArgument`로 OpenWorld가 실패한다(다음 순위로 조용히 내려가지 않는다 — WorldSettings WTD7). `directorOverride`는 World 모듈 필드라 형이 `ClassRef<Actor>`이고 Gameplay가 여기서 파생을 검사한다.

### 19.4 GameState

`GameState : Actor`(배치 불가, 모든 참여자에게 복제할 경기 상태 — 계획 20.5절). 가진 것: `directorType`(정보용), `playerStates`(PlayerState handle 배열, 추가 순서), `hasBegunPlay`, `matchStarted`.

- `OnFrameworkPostAwake`: `GameplayWorldSubsystem`(19.5절)에 자신을 등록하고 이미 있는 PlayerState를 모은다.
- `HandleBeginPlay()`: `hasBegunPlay = true` → `World::DispatchBeginPlay()`(21.2절 10단계) → `matchStarted = true`.
- `AddPlayerState`·`RemovePlayerState`: 중복 추가 무시, 없는 것 제거 무시(UE `AddUnique`·`Remove`).

### 19.5 World와의 연결

World 모듈은 Gameplay를 모른다(3절 의존 방향). Gameplay 모듈의 `GameplayWorldSubsystem`(GameInstance의 `OpenWorld`가 World Subsystem 목록에 넣을 때만 생긴다 — World 종류만으로 기본 생성하지 않는다. 그래서 GameInstance 없이 만든 Game World에는 없다, 21.4절)이 GameDirector·GameState handle과 Controller 목록을 든다. World 쪽에는 시작 위임 자리 하나만 더한다.

- `World::SetBeginPlayDispatcher(BeginPlayDispatcher*)`: 있으면 `World::BeginPlay`가 Subsystem `OnWorldBeginPlay` 뒤 `dispatcher->StartPlay(world)`를 부르고, dispatcher가 정확히 한 번 `World::DispatchBeginPlay()`(상태를 Playing으로 바꾸고 대기 Actor를 시작)를 불러야 한다. 안 부르거나 StartPlay가 그 전에 실패하면 `BeginPlay`가 실패하고(미호출은 `NotReady`) `OnWorldBeginPlay`를 받은 Subsystem에 `OnWorldEndPlay`로 짝을 맞춘 뒤 Initialized에 남으며(다시 시도할 수 있다), 두 번째 호출과 `StartPlay` 밖의 호출은 `WrongContext`다(진단 `BeginPlayDispatchContractViolated`). 없으면 `BeginPlay`가 바로 `DispatchBeginPlay`한다 — **Director 없는 World 시나리오**(21.4절).
- `GameplayWorldSubsystem`이 dispatcher이며 `StartPlay`에서 `GameDirector::StartPlay()`를 부른다. GameDirector가 없는 Game World(Client)면 바로 `DispatchBeginPlay`한다(복제 트리거는 네트워크 단계).

### 19.6 PlayerState

`PlayerState : Actor`(배치 불가). Controller가 `OnFrameworkPostAwake`에서 spawn하고(Owner = Controller, 타입은 GameDirector `playerStateType`, Director 없으면 기본), PlayerState `OnFrameworkPostAwake`에서 GameState에 추가, `OnFrameworkEndPlay`에서 제거한다.

- 가진 것: `playerId`(GameDirector가 World 안에서 1부터 매기는 번호), `playerName`, `isSpectator`, `isBot`, `pawn`(현재 Pawn handle, Possess가 고친다).
- Pawn 파괴·possession 변경에도 유지되고 Controller 파괴 때 함께 파괴한다(UE `CleanupPlayerState`).
- 비활성 PlayerState(재접속 복구)와 World 전환 이어받기(`CopyProperties`)는 네트워크·travel 단계 후속이다. 모듈식 게임플레이 `PlayerStateComponent`(CR48)는 이 클래스를 소유자로 쓴다.

### 19.7 S11 구현 계약

S11은 Controller·Pawn 없이 되는 범위다. Login·RestartPlayer·Logout·`playerControllerType`·`defaultPawnType`·`aiControllerType`는 S12가 더한다.

| 타입(Gameplay 모듈) | S11 내용 |
|---|---|
| `GameplayWorldSubsystem : WorldSubsystem, BeginPlayDispatcher` | GameInstance `OpenWorld`가 만드는 World 목록 끝에 더한다(client 소유 목록 — World가 Shutdown까지 Span을 쥔다). `Initialize`에서 dispatcher로 걸고 `StartPlay`에서 Director가 있으면 `GameDirector::StartPlay`, 없으면 바로 `DispatchBeginPlay`. `Director()`·`GameStateHandle()`. 다른 모듈이 `GetSubsystem`으로 찾으므로 키를 모듈 사이에 같게 선언한다 |
| `GameDirector : Actor` | `gameStateType`·`playerStateType`(protected, 파생 생성자가 정한다). `virtual InitGame(mapName, options)`(FinishSpawning 전, options는 엔진이 먼저 보관 — `Options()`), `virtual StartPlay()`(기본: GameState `HandleBeginPlay`), `virtual FindPlayerStart(controller, incomingName)`(19.2절 규칙, incomingName이 비면 options `?start=`), `AllocatePlayerId()`(1부터). 프레임워크 hook: PreAwake = GameState spawn → `InitGameState`(directorType 기록), PostAwake = Subsystem 등록, EndPlay = 해제 |
| `GameState : Actor` | `DirectorType`·`PlayerStates`(추가 순서)·`HasBegunPlay`·`HasMatchStarted`, `AddPlayerState`·`RemovePlayerState`(중복·없음 무시), `virtual HandleBeginPlay()`(hasBegunPlay → `DispatchBeginPlay` → matchStarted, 실패하면 hasBegunPlay를 되돌린다). PostAwake = Subsystem 등록 + 이미 있는 PlayerState를 Spawn 순번으로 모음 |
| `PlayerState : Actor` | `PlayerId`·`PlayerName`·`IsSpectator`·`IsBot`·`PawnHandle`(S12가 고친다). PostAwake = Director가 있으면 `AllocatePlayerId`, GameState가 있으면 추가. EndPlay = 제거 |
| `PlayerStart : Actor` | `PlayerStartTag`(UE `PlayerStartTag`). root SceneComponent는 선언 subobject다(Spawn Transform이 등록 전에 붙는다 — 17.3절) |
| `MapDesc` | `directorType`·`options` 추가(미룬 요청은 options도 복사) |
| `GameInstanceConfig`·`GameInstance` | `defaultDirectorType`, `virtual TypeId OverrideDirectorType(TypeId)`(UE `OverrideGameModeClass`) |
| World(World 모듈) | `GetSpawnOrder(actor)` — Spawn마다 1씩 커지는 번호(FindPlayerStart·PlayerState 모으기) |

- **OpenWorld 순서(18.5절 보강).** World 생성(WorldSubsystem 초기화 — GameplayWorldSubsystem이 dispatcher가 된다) → Director 조건(19.3절)이 맞으면 타입 결정 → 엔진 TypeRegistry `IsA(type, GameDirector)`가 아니면 `InvalidArgument` → `SpawnActorDeferred` → options 보관 → `InitGame` → `FinishSpawning`(GameState spawn·등록) → `populate` → `BeginPlay`(StartPlay → HandleBeginPlay → DispatchBeginPlay). 어느 단계든 실패하면 새 World를 정리한다(실패 단계 이름 Director·InitGame·FinishSpawning).
- **GameState 타입 검사.** Director가 `gameStateType`으로 Spawn한 Actor가 GameState 파생이 아니면 그 Actor를 파괴하고 PreAwake가 `InvalidArgument`로 실패한다(Director Spawn 실패 → OpenWorld 실패). World는 TypeRegistry를 내보이지 않으므로 Spawn 뒤 빌림으로 판정한다.
- **빌림.** 프레임워크 Actor끼리는 handle로 잇고 `World::With`로 빌린다(GameplayWorldSubsystem은 handle만 든다).
- **리뷰 반영.** 프레임워크 목록·선택(PlayerState 모으기·FindPlayerStart)은 Initialized·Playing Actor만 본다. 지연 Spawn 중인 Actor는 아직 프레임워크 hook을 받지 않아서, FinishSpawning 전에 파괴되면 정리 hook도 없기 때문이다. 이런 Actor는 자기 PostAwake에서 스스로 들어온다. Director의 PostAwake 전에 실패하면 EndPlay가 PreAwake에서 만든 GameState를 파괴한다. GameState가 사라지면 Director의 handle도 비운다. `HandleBeginPlay`를 다시 부르면 `WrongContext`이고 상태는 바뀌지 않는다. 미룬 OpenWorld는 이름과 options를 둘 다 복사한 뒤에만 바꾼다. `gameStateType`을 Spawn할 수 없을 때(Actor가 아니거나 미등록)도 `InvalidArgument`다.

### 19.8 시험(완료 조건)

- Director 생성 조건(종류·NetMode)과 타입 우선순위·override hook·잘못된 타입 거부.
- InitGame이 FinishSpawning 전, GameState가 Director OnAwake에서 생성·등록.
- StartPlay → HandleBeginPlay → DispatchBeginPlay 순서, dispatcher 계약 위반(미호출·중복) 진단.
- PlayerState를 직접 spawn했을 때 GameState 등록·제거와 playerId 순번(S11). Controller가 만드는 경로·Pawn 파괴에도 유지·Controller 파괴 때 제거는 S12 시험이다.
- PlayerStart 선택 규칙(이름으로 후보 고르기 → 빈자리 → 옮길 수 있는 자리 → Spawn 순번 최소 → 원점), Level 배열 순서와 무관. 빈자리는 `PlayerStart_*`가 본다. 목록에 들고 나는 시점(`GameFramework_PlayerStartListFollowsLifetime`).

### 19.9 구경만 하는 플레이어(RocksStrata ST10d2b, 2026-12-27)

편집기의 Simulate는 플레이어를 폰 없이 구경시키며 게임을 돌리고, 나중에 게임에 들인다(RocksStrata 54.6절). UE는 URL의 `SpectatorOnly=1`과 `AGameModeBase::SpawnPlayerFromSimulate`로 한다.

- `PlayerState::IsOnlySpectator`가 참이면 `GameDirector::MustSpectate`가 참이고, `HandleStartingNewPlayer`와 `RestartPlayer`는 Pawn을 주지 않는다. `HandleStartingNewPlayer`는 대신 `FindPlayerStart`의 자리를 `PlayerController::StreamingOrigin`에 적어 그 둘레를 읽게 한다(UE `UpdatePlayerStartSpot`). Controller는 `Spectating`에 머물고 카메라는 Controller의 자리를 본다. 재생성이 이 값을 옮긴다.
- 맵 options에 `SpectatorOnly=1`이 있으면 `SpawnPlayerController`가 맵을 여는 동안 들어온 로컬 플레이어에 켠다. 접속한 사람과 게임 중에 더한 로컬 플레이어에게는 듣지 않는다(UE와 같다). UE는 `InitNewPlayer`에서 켜지만 여기서는 파생이 그 함수의 기본을 부르지 않아도 되므로 앞으로 옮겼다. 맵을 옮기면 새 맵의 options를 따른다.
- `GameDirector::StartSpectatorAt(controller, location, rotation)`이 표시를 지우고 `RestartPlayer`를 부른다. 그 전에 `FindPlayerStart`로 물어서 자리가 없으면 새 Pawn을 보던 자리로 옮기고(`Actor::TeleportTo` — 막혔으면 가까운 빈자리) control rotation을 Roll 없이 맞춘다. 루트가 없는 Pawn은 옮기지 않는다.
- 밖에서는 `GameInstance::JoinSpectator(player, location, rotation)`로 부른다. Pawn을 만드는 동안 게임이 부른 `OpenWorld`를 로그인 때와 같이 다음 `OnEngineTick`으로 미룬다. 바로 열면 쓰고 있는 World를 닫게 된다.
- UE는 World에 놓인 Pawn 가운데 `AutoPossessPlayer`가 첫 플레이어인 것을 먼저 잡는다. Rocks의 Pawn에는 이 설정이 없다. 생기면 `RestartPlayer` 앞에 둔다.

| 결정 | 내용 | 이유 |
|---|---|---|
| ERD253 | 구경만 시작하는 것은 맵 options로 청하고 `GameDirector`가 들인다 | 편집기가 게임 코드를 모른 채 청할 수 있고, 게임이 `StartSpectatorAt`을 고쳐 자기 규칙으로 들일 수 있다. UE와 같은 자리다 |

시험: `ControllerPawn_SpectatorOnlyPlayerJoinsLater`(폰 없는 시작, PlayerStart가 있을 때와 없을 때, 게임 중에 더한 플레이어), `ControllerPawn_JoiningSpectatorDefersMapTravel`, `PlayerSession_SpectatorOnlyMapLeavesRemotePlayersAlone`, `PlayerSession_RegenerationKeepsPlayersConnected`.
