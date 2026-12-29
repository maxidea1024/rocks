# 6g. 복제 — 플레이어와 게임 상태(NW6f)

[6f장](06f-ReplicationLevels.ko.md)에 이어지는 장이다. GameState·PlayerState·PlayerController·Pawn을 복제하고, 접속한 플레이어가 게임을 시작할 때까지의 순서를 정한다. 세션 쪽 순서는 [5.3·5.6절](05-Session.ko.md), 클라이언트 World의 시작은 [엔진 런타임 44.6절](../EngineRuntime/44-NetworkWorld.ko.md)에 있다.

## 6.61 단계

| 단계 | 내용 | 진단 |
| --- | --- | --- |
| NW6f1 | 프레임워크 클래스의 복제 기본값과 필드, 받는 쪽에서 만들지도 없애지도 않는 것, 받은 연결 잇기와 알리기 | `net.player`(이 연결의 네 객체와 이어진 상태) |
| NW6f2 | `hasBegunPlay`로 World 시작, `PlayerStart`를 받은 뒤 `Player`와 잇기, 시작 자리와 `ready`, 없으면 접속이 성립하지 않는 객체 | 접속 구간별 시간 |
| NW6f3 | 서버의 초기 집합과 `PlayerStart`를 보내는 때, 시한 | `net.session.initial_sync.*` |
| NW6f4 | schema 묶음 해시, 콘텐츠 해시, 불일치 진단 | 다른 타입과 필드의 이름 |

f1과 f2가 끝나야 클라이언트가 실제로 플레이할 수 있다. f3 전까지는 서버가 `WorldReady` 뒤 바로 `PlayerStart`를 보내므로, f2의 "받은 뒤 기다림"이 순서를 지킨다.

## 6.62 기본값

| 클래스 | `enabled` | `filter` | 까닭 |
| --- | --- | --- | --- |
| `GameState` | 켬 | `Always` | 모든 클라이언트의 World가 이것으로 시작한다 |
| `PlayerState` | 켬 | `Always` | 순위표처럼 멀리 있는 플레이어의 것도 쓴다. 봇의 것도 같다 |
| `PlayerController` | 켬 | `OwnerOnly` | 남의 것은 없다 |
| `Pawn` | 켬 | `Spatial` | 루트가 없으면 자리를 몰라 모두에게 가고 경고한다(7.14절) |
| `Controller`·`AiController`·`GameDirector` | 끔 | — | 서버에만 있다 |

- 기본값은 생성자에서 넣는다. 게임의 파생 클래스와 클래스 기본값이 바꿀 수 있다.
- 레벨에 놓인 Pawn도 명단(6.50절)에 든다. 클라이언트에만 둘 장식용 Pawn은 끈다.
- LocalPlayer가 가진 PlayerController도 `enabled`는 참이다. 단독 실행에는 복제 등록부가 없으므로 비용이 없다.

## 6.63 필드

| 클래스 | 필드 | 조건 | 비고 |
| --- | --- | --- | --- |
| `GameState` | `hasBegunPlay` | — | 받는 쪽은 이 값을 시작 요청으로만 쓴다(6.66절) |
| | `directorType` | `InitialOnly` | UE의 `GameModeClass`. 이쪽에 없는 클래스면 빈 값이다 |
| `PlayerState` | `playerName` | — | 64 byte. 서버의 `SetPlayerName`이 더 긴 이름을 거절한다(`InvalidArgument`) |
| | `playerId` | `InitialOnly` | 정해진 뒤 바뀌지 않는다 |
| | `isSpectator`, `isBot`, `inactive` | — | `SetIsBot`은 게임 중에도 부를 수 있다 |
| | `accountId` | `OwnerOnly` | 아래 |
| `Controller` | `playerState`, `pawn` | — | 약한 참조. 복제되는 Controller는 PlayerController뿐이고 필터가 `OwnerOnly`라 소유 연결에만 간다 |
| | `possessCount` | — | 16 bit. `Possess`가 성공할 때마다 하나 는다. 같은 Pawn을 놓았다 다시 조종한 것을 알린다(6.65절) |
| `PlayerController` | `hasStreamingOrigin`, `streamingOrigin` | — | 시작 자리와 정했는지(6.67절). UE의 `SpawnLocation`. 재생성된 것에 이어진다 |
| | `playerSerial` | — | 32 bit. 서버가 이 플레이어의 PlayerController로 이을 때마다 1부터 하나씩 는 번호를 적는다. 잇지 않은 것은 0이다(6.65절) |
| `Pawn` | `playerState` | — | 약한 참조. 누구의 Pawn인지 모두가 안다 |

- **`Pawn::controller`는 보내지 않는다.** 남의 Controller는 받는 쪽에 없고, 자기 것은 `Controller::pawn`이 알려 준다. UE는 양쪽을 다 보내 어느 쪽이 먼저 오는지에 따라 길이 갈린다(`Pawn.cpp` `OnRep_Controller`의 주석이 그 문제를 적는다). 한쪽만 보내면 이어지는 길이 하나다.
- **`matchStarted`는 보내지 않는다.** 이쪽 World가 시작하며 스스로 세운다(UE도 `OnRep_ReplicatedHasBegunPlay`에서 이쪽의 `NotifyMatchStarted`를 부른다). 그러려면 이쪽의 시작도 GameState를 거쳐야 한다(6.66절).
- **GameState의 PlayerState 목록은 보내지 않는다.** 받은 PlayerState가 스스로 들어간다. GameState가 나중에 오면 `OnFrameworkPostAwake`가 이미 있는 것을 모은다. 순서는 이쪽의 Spawn 순서라 서버와 다를 수 있다. 순서가 필요하면 `playerId`로 정렬한다. 서버가 GameState를 다시 만들었을 때 옛것이 새것보다 늦게 생겼다 없어질 수 있다. 쓰던 GameState가 없어지면 남은 받은 것을 쓰고 목록을 다시 모은다.
- **`directorType`의 클래스는 두 쪽에 있어야 한다.** GameDirector의 파생 클래스를 서버 전용 모듈에 두면 접속마다 모르는 클래스라는 Error가 남고 값은 비어 있다.
- **계정 ID는 본인에게만 보낸다.** UE의 `UniqueId`는 모두에게 간다. 계정 ID는 밖의 서비스에서 사람을 찾는 열쇠라, 필요한 게임이 스스로 필드를 두어 보내게 한다.
- **간직하는 PlayerState**(엔진 런타임 44.12절)는 복제를 끄지 않는다. `inactive`를 받은 쪽이 GameState 목록에서 빼고, 거짓이 되면 다시 넣는다. 끄고 켜면 받는 쪽 객체가 없어졌다 새로 생겨 게임이 쥔 handle이 끊긴다. 많아도 16개다.
- 지금 이 필드들은 `ROCKS_NATIVE` handle이다. 복제하려면 리플렉션 필드여야 하므로 `ROCKS_PROPERTY(Transient, ReadOnly, Replicated, …)`로 바꾸고 참조는 `WeakObjectRef`로 둔다. 저장과 prefab에는 들어가지 않는다. 재생성은 `Transient` 필드를 옮기지 않으므로 41장의 값 옮기기는 그대로 둔다. 다른 객체의 참조는 엔진의 참조 교체가 먼저 옮겼을 수 있어, `RemapRegenerationHandles`는 아직 옛것일 때만 바꾸고 바뀌었다고 알린다. `possessCount`는 옮기지 않는다. 새 PlayerController는 받는 쪽에서도 새 객체다. `playerSerial`은 새 번호를 적는다.
- **상한.** 이름은 64 byte, 계정 ID는 128 byte다. `Player::SetJoinInfo`와 `PlayerState::SetPlayerName`이 넘는 것을 거절한다. 로그인 도중에 실패하지 않게 앞에서 본다.

## 6.64 받는 쪽에서 하지 않는 일

권한이 없는 World(`HasAuthority()`가 거짓)에서는 프레임워크가 아래를 하지 않는다. 받은 것인지가 아니라 World를 본다. 클라이언트의 게임 코드가 만든 Controller도 PlayerState를 만들지 않아야 하기 때문이다(UE의 `NM_Client` 검사와 같다).

| 자리 | 권한이 있을 때 | 없을 때 |
| --- | --- | --- |
| `Controller::OnFrameworkPostAwake` | PlayerState를 만들거나 `Reactivate`로 잇는다 | 둘 다 하지 않는다. PlayerController와 PlayerState가 한 묶음으로 오면 값이 먼저 쓰여 있으므로, `Reactivate`를 부르면 받은 `owner`와 `inactive`를 이쪽이 덮는다 |
| `Controller::OnFrameworkEndPlay` | `Logout`, PlayerState 간직이나 파괴, `UnPossess` | 이쪽 연결만 푼다 |
| `Controller::PawnPendingDestroy` | `UnPossess`, PlayerState가 없으면 자신을 파괴 | `LinkReplicated`를 부른다(6.65절). 자신을 파괴하지 않는다 |
| `PlayerController::OnFrameworkEndPlay` | `Player`가 없으면 Pawn을 파괴 | 파괴하지 않는다 |
| `PlayerState::OnFrameworkPostAwake` | 번호를 매긴다 | 매기지 않는다(Director가 없다) |
| `GameState::HandleBeginPlay` | `hasBegunPlay`를 세우고, 실패하면 되돌린다 | 그 필드를 쓰지 않는다 |
| `Pawn::OnFrameworkEndPlay` | — | `PlayerState`의 `pawn`이 자신이면 비운다. 남의 Controller가 없어 비워 줄 곳이 달리 없다 |
| `Possess`·`UnPossess` | 한다 | 경고하고 거절한다. `UnPossess`는 지금 권한을 보지 않으므로 검사를 더한다 |

- 엔진 안에서 연결을 푸는 자리는 `UnPossess`가 아니라 `UnlinkPawn`을 부른다. `UnPossess`는 권한 쪽의 hook(`OnUnPossess`·`OnUnpossessed`)을 부르기 때문이다.
- 받은 Actor를 게임 코드가 파괴하는 것을 막는 규칙은 6.24절 그대로다.

## 6.65 받은 연결 잇기

`Controller::LinkReplicated()` 하나가 이쪽의 상태를 받은 값에 맞춘다. 일을 **잇기**와 **알리기**로 나누고 상태도 둘을 둔다(둘 다 복제하지 않는다).

- `linkedPawn`: 연결과 Tick 간선을 이어 둔 Pawn.
- `announced`: 게임에 조종한다고 알린 Pawn과 그때의 `possessCount`.

**고른 PlayerController.** 서버가 PlayerController를 재생성하면 옛것의 파괴와 새것의 생성이 다른 레코드라 둘이 함께 있는 때가 있다. 살아 있는 것 중 `playerSerial`이 가장 큰 것 하나만 고른다. 0은 고르지 않는다. 한번 고른 번호보다 작은 것으로 돌아가지도 않는다. 새것이 먼저 없어지고 옛것의 파괴가 늦게 올 때 옛것을 잠깐 다시 잇지 않게 한다. 도착 순서나 "먼저 이은 것"으로 정하지 않으므로 둘 사이를 오가지 않고, 옛것이 에셋을 기다리다 늦게 생겨도 새것이 남는다. 고른 것이 이쪽에 없을 때는 같은 번호도 고른다. 서버가 복제를 껐다 켜면 같은 PlayerController가 같은 번호로 다시 온다.

- 고르지 않은 PlayerController는 아무것도 잇지 않고 알리지 않는다. 늦게 온 `pawn` 알림도 무시한다.
- 고른 것이 바뀌면 옛것의 연결과 알림을 먼저 끝까지 푼 뒤(아래의 놓기) 새것을 잇는다. 그래서 새것이 입력 컴포넌트를 다시 만들고, 그 Pawn에는 조종이 바뀐 것과 같은 hook이 온다. 옛 PlayerController의 입력 스택에 묶인 컴포넌트를 물려받지 않는다. 옛것은 `Player`에서도 떼어(`ClearPlayer`), 파괴가 늦게 와도 같은 입력을 둘이 받지 않는다.
- PlayerController가 아닌 Controller는 복제하지 않으므로 고를 일이 없다.

**잇기.** 받은 `pawn`이 `linkedPawn`과 다르면 바로 한다. World가 시작하기 전에도 한다. 게임 코드를 부르지 않는다.

1. 옛 Pawn이 살아 있고 그 Controller가 자신이면 연결과 Tick 간선을 푼다.
2. 새 Pawn의 Controller를 자신으로 적고 Tick 간선을 건다.
3. `linkedPawn`을 바꾼다.

**알리기.** `announced`가 (`linkedPawn`, 받은 `possessCount`)와 다르고, 고른 PlayerController가 `Player`와 이어졌을 때(6.66절) 한다. 뒤의 조건은 서버와 단독 실행의 hook 순서(`SetPlayer` → `OnReceivedPlayer` → `OnPlayerJoined` → Pawn)를 지킨다. 아니면 `OnSetupPlayerInput`이 클라이언트에서만 `Player`가 없는 채로 돈다. 알리기 전에 지나간 Pawn에는 아무것도 부르지 않는다.

순서는 서버의 `Possess`와 같다. 권한 쪽 hook(`OnPossess`·`OnPossessed`·`OnUnPossess`·`OnUnpossessed`)과 소유를 적는 일만 뺀다. 두 벌이 갈리지 않게 서버의 함수에서 공통 부분을 떼어 함께 쓴다.

1. **놓기**(알린 Pawn A가 있을 때). A가 살아 있고 그 Controller가 비었거나 자신이면 입력 컴포넌트를 없애고, A의 `OnControllerChanged(자신, null)`을 부르고, 쌓인 이동 입력을 버린다. view target을 자신으로 되돌린다. 자신의 `OnNewPawn(null)`과 `OnPossessedPawnChanged(A, null)`을 부른다. A가 끝나는 중이거나 없으면 `ControllerState`를 `Inactive`로 한다(서버의 `PawnPendingDestroy`와 같다). 이미 없으면 A에 하는 일만 빠진다.
2. **잡기**(새 Pawn B가 있을 때). B의 `OnControllerChanged(null, 자신)` → `controlRotation`을 B의 회전으로 → B의 `Restart()`(움직임과 쌓인 입력을 버리고 `OnRestart`를 부른다) → `ControllerState`를 `Playing`으로, 이동·시점 입력 막기의 수를 0으로 → view target을 B로 → 입력 컴포넌트를 만들고 `OnSetupPlayerInput` → 자신의 `OnNewPawn(B)`와 `OnPossessedPawnChanged(A, B)`. A와 B가 같으면(다시 조종) 마지막 둘은 부르지 않는다. 서버의 `Possess`도 그렇다.

- view target을 정하고 되돌리는 것은 모두 `autoManageActiveCameraTarget`이 참일 때만이다.
- **BeginPlay를 기다리지 않는다.** 서버의 `RestartPlayer`도 Pawn을 만든 직후 조종하므로 `OnRestart`가 Pawn의 `OnStart`보다 먼저다. 클라이언트에서만 뒤로 미루면 `OnRestart`에서 정한 값을 `OnStart`가 읽는 게임이 클라이언트에서만 틀린다. `OnReplicated`는 한 묶음의 새 객체를 모두 끝낸 뒤에 오므로(6c장) `OnAwake`가 끝나지 않은 Pawn에 부르는 일은 없다. 처음 접속에서는 `PlayerStart`를 기다리므로 `OnStart`가 먼저일 수 있다. `OnRestart` 주석에 "접속 중에 잡은 첫 Pawn은 `OnStart` 뒤에 올 수 있다"를 적는다.
- **부르는 때.** Controller의 `pawn`·`possessCount`·`playerSerial`이 바뀌었다는 `OnReplicated`, 고른 것이 바뀐 때, `Player`와 이은 때, 이어 둔 Pawn이 이쪽에서 파괴되는 때(`PawnPendingDestroy`)다. 언제 불러도 할 일이 없으면 아무 일도 없다. 마지막 것이 없으면 클라이언트의 게임 코드가 받은 Pawn을 없앴을 때 필드가 그대로라 놓기가 오지 않는다. 서버가 없앴거나 범위를 벗어난 것은 받은 참조가 null로 다시 쓰여 알림이 온다.
- **hook 안의 변화.** hook마다 대상을 handle로 다시 찾는다. `announced`나 `linkedPawn`이 시작할 때 적은 값과 달라졌거나 자신이 고른 것이 아니게 됐으면 남은 hook을 부르지 않는다. 안에서 다시 불린 `LinkReplicated`는 잇기만 하고 표시를 남긴다. 바깥의 것이 끝난 뒤 다시 본다. 되풀이는 여덟 번까지이고 넘으면 Error를 남기고 다음 알림을 기다린다.
- **살아 있지 않은 대상.** 파괴를 기다리거나 끝나는 중인 Pawn은 null로 본다. 이쪽이 없앤 뒤에도 필드에는 옛 handle이 남아 있다. 파괴는 frame의 정리 단계까지 미뤄지므로, 잡기의 hook이 Pawn이나 자신을 없애면 남은 hook을 바로 그치고 놓기는 정리할 때 한 번 온다. Pawn이 스스로 떨어졌다는 말(`DetachFromControllerPendingDestroy`)은 그때의 놓기에만 쓰고 남기지 않는다. 살아 있는 Pawn이면 서버가 다시 잡게 할 수 있다.
- **놓기의 hook이 조종을 또 바꾸면** 그 놓기를 끝까지 알리고, 다음 잡기의 `OnPossessedPawnChanged`는 앞이 null이다. 이미 null로 바뀌었다고 알렸기 때문이다.
- **같은 Pawn을 놓았다 다시 조종.** 두 송신 사이에 일어나면 `pawn`의 값은 그대로다. `possessCount`가 달라 놓기와 잡기가 한 번씩 온다. 그 사이에 여러 번 일어난 것은 하나로 보인다.
- `Pawn`의 `playerState`는 Pawn이 스스로 `OnReplicated`에서 처리한다: PlayerState의 `pawn`(이쪽의 거꾸로 찾는 handle)을 자신으로 적는다. 옛 PlayerState의 것이 자신일 때만 비운다. 그래서 두 Pawn이 한 frame에 PlayerState를 주고받아도 알림의 순서와 상관없이 결과가 같다.
- **역할.** 이 연결이 조종하는 Pawn은 `Controlling`, 아니면 `Observing`이다(6.14절). 역할은 소유에서 나오므로 `Controller::pawn`과 다른 frame에 바뀔 수 있다. 역할만 바뀌면 `OnRoleChanged`(6c장의 알림 7)만 부르고, 조종이 바뀌었다는 알림은 위에서만 한다. 둘을 하나로 묶으면 늦은 쪽을 기다리는 상태가 하나 더 생긴다.
- **진단.** `net.player [연결]`이 PlayerController·PlayerState·Pawn을 한 줄씩, GameState를 한 줄로 적는다: 번호(`#n.g`)와 클래스, `playerSerial`, 이름과 `playerId`, 관전·봇·나감, `possessCount`, 서버의 시작과 이쪽의 시작. 서버는 접속자마다 적는다. 클라이언트는 자기 것을 적고, 받은 Pawn과 이어 둔 Pawn이 다른 것(이쪽에서 없앤 Pawn), 아직 `Player`와 잇지 않은 것, 이어 두었지만 게임에 알리지 않은 것을 그 아래에 적는다. 두 쪽의 글을 나란히 보면 어느 단계에서 멈췄는지 보인다. 계정 ID는 적지 않는다.

## 6.66 클라이언트의 시작

`hasBegunPlay`와 `PlayerStart`는 다른 일을 한다. 앞의 것은 World를 시작하고, 뒤의 것은 플레이어를 시작한다. 지금은 `PlayerStart`가 World를 시작한다(NW4). 이것을 없앤다.

**World.** GameState를 받고 `hasBegunPlay`가 참이면 `RequestReplicatedBeginPlay()`를 부른다. 다음 `OnEngineTick`이 시작한다(44.6절).

- 지금 Director가 없는 World의 `StartPlay`는 `DispatchBeginPlay`만 부르므로 `matchStarted`도 `OnGameStarted`도 오지 않는다. 받은 GameState가 있으면 그 `HandleBeginPlay`를 부르게 바꾼다. "이미 시작했다"는 검사는 받은 필드가 아니라 World의 상태로 한다.
- World가 시작한 뒤에 새로 온 GameState(서버가 다시 만듦)는 `OnReplicated`에서 `hasBegunPlay`가 참이면 `matchStarted`만 세운다. 붙은 GameStateComponent는 스스로 시작할 때 그 값을 보고 `OnGameStarted`를 한 번 받는다(지금 나중에 붙는 것이 쓰는 길이다). 거짓이었다가 나중에 참이 되면 이미 시작한 컴포넌트에 `NotifyGameStarted`로 알린다. 받았는지는 컴포넌트마다 적혀 있어 두 번 오지 않는다.

**플레이어.** `PlayerStart`는 "시작해도 된다"는 **상태**다. 메시지는 PlayerController의 번호를 싣지 않고, 보낼 때 PlayerState가 있었는지 참·거짓 하나(1 byte)만 싣는다. 어느 것이 이 플레이어의 것인지는 `playerSerial`이 알려 준다(6.65절). 번호를 실으면 서버가 PlayerController를 재생성했을 때 죽은 번호를 기다린다.

이 상태인 동안 아래가 모두 맞고 고른 PlayerController가 `Player`와 이어져 있지 않으면 **잇는다**. `NetHost`가 frame마다 본다.

- World가 `Playing`이다.
- 고른 PlayerController가 있다. BeginPlay를 마쳤는지는 보지 않는다. 서버에서도 `OnReceivedPlayer`가 `OnStart`보다 먼저다. 처음 접속에서는 `OnStart`가 먼저이므로, 주석에 "`OnStart`에서 `Player`를 찾지 말고 `OnReceivedPlayer`를 쓴다"를 적는다.
- (처음 이을 때만) bit가 서 있으면 `playerState`가 있다. 서버가 그사이 null로 바꾼 것이면 기다리지 않는다. 번호는 왔는데 객체가 아직 없는 것만 기다린다.
- (처음 이을 때만) `PlayerStart`를 받은 때에 에셋을 기다리던 객체가 모두 끝났다(만들었거나 실패했거나 서버가 지웠다). 그 뒤에 온 것은 기다리지 않는다.

잇는 일은 서버의 `RunLogin`과 나누어 쓰는 `GameInstance` 함수 하나가 한다: `SetPlayer`(입력 원천·패드·설정), `Player`의 `playerController`·`playerState`, 참가 통지(`NotifyReceivedPlayer` → `GameInstanceSubsystem::OnPlayerJoined`), 조종 알리기(6.65절)의 순서다. 거꾸로 가는 handle이 비면 재생성과 로그아웃 정리가 동작하지 않는다. 이름은 `GameInstance::LinkReceivedPlayer(World&)`이고 로그인처럼 hook 안의 `OpenWorld`를 다음 `OnEngineTick`으로 미룬다.

- 첫 LocalPlayer를 쓴다. 없으면 Error를 남기고 닫는다. 한 접속에 LocalPlayer 여럿은 다루지 않는다.
- `OnPlayerJoined`는 접속(World)에서 Subsystem마다 한 번이다. 어디까지 알렸는지를 World가 기억한다. 앞의 hook이 PlayerController나 LocalPlayer를 없애 알림이 끊기면, 남은 Subsystem은 다음에 이은 PlayerController로 받는다. 빠지는 것도 두 번 받는 것도 없다. 서버가 PlayerController를 다시 만들어 새것을 고르면 다시 잇고, 새것에 붙은 컴포넌트만 `OnReceivedPlayer`를 받는다. 그 컴포넌트는 처음 받는 것이고, 이미 시작한 뒤라 스스로 받을 때가 지났기 때문이다. 그 `playerState`가 뒤에 오거나 바뀌면 `Player`의 것만 고친다.
- hook이 플레이어를 내보내거나 PlayerController를 없애면 거기서 멈추고 다음 frame에 다시 본다.
- 클라이언트에서 `GameInstance::LogoutPlayer`는 이어져 있으면 `PermissionDenied`다. 끊어도 다음 frame에 다시 잇기 때문이다. 나가려면 `NetHost::Disconnect`를 부른다. LocalPlayer를 빼는 것(`RemoveLocalPlayer`)은 연결만 떼고, 받은 PlayerController는 없애지 않는다. 서버의 것이다. 이을 LocalPlayer가 하나도 없으면 접속을 닫는다.
- 처음 이은 뒤 `World::RequestStreamingBlock`을 한 번 부르고 `NetHost`의 상태를 `Started`로 바꾼다. 게임은 이때 로딩 화면을 내린다. 세션의 `Playing`은 메시지를 받은 때라 이보다 이르다.

**기다리는 시한.** `net.client.start_timeout_ms`(기본 30000, 0이면 없음)를 `PlayerStart`부터 센다.

- 에셋만 남았으면 Warning을 남기고 시작한다. 그 객체는 나중에 생긴다. 에셋은 클라이언트가 기다린다. 서버가 기다리려면 왕복이 하나 더 든다. 발밑의 바닥이 prefab일 수 있으므로 기다리지 않고 시작하지는 않는다.
- 그 밖이면 Error를 남기고 `StartTimeout`으로 닫는다.

**시작한 뒤에 PlayerController가 없어짐.** 서버의 게임이 없앴거나 다시 만드는 중이다. 접속은 닫지 않고 새것을 기다린다. 그동안 `net.player`가 그렇다고 적고, 10 s마다 Warning을 남긴다.

**진단.** `WorldReady` 뒤 `Started`까지 10 s마다 무엇을 기다리는지 적는다: GameState나 그 시작, PlayerController, PlayerState, 셀의 이름 셋과 레벨 인스턴스의 수, 서버의 `PlayerStart`, 에셋을 기다리는 객체의 수와 타입 이름 셋. 셀과 레벨 인스턴스는 `PlayerStart`가 오기 전에만 적는다. 그 뒤에는 시작을 막지 않는다. `net.player`와 시한을 넘긴 Error가 같은 것을 보인다. 시한이 0이어도 로그에 까닭이 남는다. 시작하면 `WorldReady`부터 걸린 시간을 `PlayerStart`의 앞과 뒤로 나눠 한 줄 적는다.

**없으면 접속이 성립하지 않는 객체.** GameState, PlayerController, 이 연결의 PlayerState를 이쪽에서 만들지 못하면(타입을 만들 수 없음, `OnAwake` 실패) 그 자리에서 Error를 남기고 `InternalError`로 닫는다. 이 연결의 것인지는 레코드의 소유 표지(`owned`)로 가른다. PlayerState가 PlayerController보다 먼저 와서 실패할 수 있기 때문이다. 남의 PlayerState와 Pawn은 6c장의 규칙대로 그 객체만 빠진다. Pawn은 자기 것이어도 닫지 않는다. 관전자로 시작하는 게임이 있다.

## 6.67 시작 자리와 `ready`

클라이언트 World의 PlayerController는 `Player`와 잇기 전에도 로컬이다(44.6절). 스트리밍 소스를 내야 공간 셀을 읽고, 셀을 읽어야 `ready`인 `LevelReport`를 보낸다.

- **`ready`는 Pawn을 기다리지 않는다.** Pawn을 만들지 못할 수도 있고(그래도 접속은 유지한다), 공간 셀에 놓인 Pawn을 조종하며 시작하면 셀과 Pawn이 서로를 기다린다.
- 대신 PlayerController가 `streamingOrigin`(World 자리)을 싣는다. 서버가 `RestartPlayer`에서 시작 자리를 고른 때(Pawn을 만들지 못해도 남는다), 조종을 잡을 때, 놓을 때 그 자리로 정한다. 놓을 때도 정하므로 다음 Pawn을 받을 때까지 죽은 자리 둘레의 셀이 남는다. Pawn 없이 시작하는 게임은 `PlayerController::SetStreamingOrigin`으로 정한다. 스트리밍 소스는 view target의 눈 → Pawn의 눈 → `streamingOrigin`의 순서로 고른다. 지금은 Pawn이 없으면 소스를 아예 내지 않아(`PlayerController::AppendStreamingSources`), 관전자로 시작하면 둘레의 셀 없이 시작한다. 관심의 시점(7.16절)은 순서가 다르다. 대상이 없으면 이 자리보다 마지막 시점을 먼저 쓴다.
- 게임이 시작 자리를 정하지 않으면(관전자, 자리 없음) 원점이 아니라 "정하지 않음"이다. 이때는 소스 없이 공간 밖 셀만으로 `ready`가 선다.
- 남은 것: 처음부터 구경만 하는 접속(`GameDirector::MustSpectate`)은 `RestartPlayer`를 지나지 않아 시작 자리가 없다. UE는 이때도 `InitNewPlayer` → `UpdatePlayerStartSpot`으로 자리를 준다(GameModeBase.cpp:787). `MustSpectate`가 트렁크에 들어오면 `RestartPlayer`를 건너뛸 때도 `FindPlayerStart`의 자리를 `streamingOrigin`에 적는다. 이 기기의 구경꾼(`?SpectatorOnly=1`)도 Pawn이 없어 소스가 없으므로 UE처럼 함께 적는다. 편집기의 Simulate는 Strata가 편집 카메라의 자리를 소스로 내고 그동안 PlayerController의 소스를 빼므로 겹치지 않는다(UE WorldPartitionSubsystem.cpp:1016–1025).
- `ready`의 조건: World가 `Playing`이고, 고른 PlayerController가 있고, 그 소스가 고른 셀과 그 안의 레벨 인스턴스를 모두 끝냈다. **읽지 못한 것과 보고할 수 없는 레벨(key가 없음, 온전하지 않은 명단)은 끝난 것으로 친다.** 하나 때문에 접속이 멈추지 않게 한다. 읽지 못한 것은 이미 Error로 남는다.
- **물을 함수가 지금 없어 더한다.** NetGame은 WorldStreaming과 LevelAssets에 기대지 않으므로 World가 묻는다: 두 하위 시스템이 답할 함수(`LoadQuery`)를 `World::AddLoadQuery`로 등록하고, `World::IsLoadSettled()`는 모두 참일 때 참이다. 등록한 것이 없으면 참이다. 다른 World 통지처럼 함수 포인터와 owner의 짝이다. 편입은 한 호출 안에서 끝나므로 편입 중인 레벨은 따로 보지 않는다. `World::DescribeUnsettledLoads`가 무엇을 기다리는지 글로 준다(6.66절의 진단).
  - `WorldStreamingSubsystem`: 등록된 제공자의 소스를 **그 자리에서** 모아 셀을 새로 고르고, 바라는 상태에 닿지도 실패하지도 않은 셀이 없으면 참이다. 지난 판정의 선택을 보면 PlayerController가 온 frame에 공간 셀이 아직 골라지지 않아 너무 일찍 참이 된다. `IsAllStreamingCompleted`는 실패한 셀 하나로 영영 거짓이라 쓰지 않는다. 시작하는 중이면 거짓, 스트리밍하지 않는 맵과 시작에 실패한 맵(Error가 남는다)은 참이다. 셀을 고르다 실패하면(메모리 부족) 거짓이고 Warning을 한 번 남긴다.
  - `LevelInstanceSubsystem`: 처리할 줄과 읽는 중인 항목이 없으면 참이다. 셀이 끝나도 그 안의 레벨 인스턴스는 따로 읽는다. 기다리지 않으면 안쪽 레벨의 바닥 없이 시작한다. 안쪽의 안쪽도 같은 줄에 들어온다.
- 한 번 참이 되면 거짓으로 돌아가지 않는다. 서버는 처음 것만 본다.

## 6.68 서버의 초기 동기화

연결마다 상태가 셋이다.

| 상태 | 들어가는 때 | 하는 일 |
| --- | --- | --- |
| `WaitingLevels` | 로그인 성공 | 처음 `ready`인 `LevelReport`를 기다린다. 복제는 이미 하고 있다 |
| `Syncing` | 송신에서 메시지를 보낸 뒤, 그 보고에 든 레벨이 모두 정해지고 아직 보내지 않은 번호가 없을 때 | 그때 범위에 있는 객체로 초기 집합을 찍고 확정을 기다린다 |
| `Started` | 수신에서 결말을 받은 뒤 초기 집합이 비었을 때 | `PlayerStart`를 보내고 `GameDirector::OnPlayerStarted`를 부른다 |

상태는 `NetServerStart`가 접속자마다 하나씩 들고, 세는 일은 `NetServerReplication`(`BeginInitialSync`·`InitialSyncOf`)이 한다.

- **레벨이 정해짐.** `NetServerLevels`는 "아직 없음"만 알아 없는 것, 거절한 것, 편입하는 중인 것을 가리지 못한다. `NetWorldReplication::IsRegisteringLevelOf(연결)`이 key로 답한다. **기본은 정해짐**이고 기다리는 것은 둘뿐이다.
  - 등록하는 중: 그 key의 항목이 있고 아직 발행하지 않았으며, 거절하지도 자리가 모자라 미루지도 않은 것.
  - 레벨을 다시 훑어야 하는 동안: 항목을 만들다 메모리가 모자랐다. 무엇이 빠졌는지 모르므로 모두 기다린다.
  - 편입은 한 호출 안에서 끝나므로 편입하는 중은 볼 수 없다. 서버가 아직 올리지 않은 레벨은 없는 것과 같다.
  - 클라이언트에만 있는 셀, 온전하지 않은 명단, 겹친 key, 자리 부족은 모두 기본에 든다.
- 보내지 않은 번호(block과 그 추가)는 찍기 전에 내보낸다(`NetServerLevels::HasUnsent`). 보내기 전의 것은 레코드가 없어 셀 수 없기 때문이다. **보낸 것의 도착은 기다리지 않고** 레코드를 초기 집합에 넣어 센다(`Binding`). 도착까지 기다렸다 찍으면, 놓인 물건이 계속 부서지는 서버에서는 보낼 것이 끊이지 않아 영영 찍지 못한다. 찍은 뒤에 더해진 것은 기다리지 않는다.
- **찍는 것.** 범위에 있고, 멈추지 않았고(`paused`), 막히지 않았고(`blocked`), 확정되지 않은 레코드다. 번호의 도착을 기다리는 것(`Binding`)은 끝난 것이 아니면 든다. **확정**은 `Present`이고 확인한 순번이 0이 아니거나 손대지 않은 레벨 객체(`untouched`)인 것이다. 레코드가 가지 않으므로 이 조건이 없으면 끝없이 기다린다. `WaitingLevels`에서 이미 보내고 있으므로 PlayerController 같은 것은 벌써 확정됐고, 보낼 수 없는 객체는 벌써 막혀 있다. 둘 다 사건이 다시 오지 않는다. 센 수가 0이면 다음 수신에서 `Started`로 간다. 게임 코드가 도는 자리를 수신 하나로 둔다.
- **세는 방법.** 연결의 객체 레코드에 bit 하나(`initial`)와 연결에 남은 수 하나를 둔다. bit를 끄는 함수는 하나이고 아래가 모두 그것을 부른다.

| 길 | 자리 |
| --- | --- |
| 생성·갱신 레코드의 확정 | 결말을 처리하는 곳(`ResolveItem`). 큰 레코드(3.7절)와 전체 상태(6.11절)도 같다 |
| 보이는 변화가 없어 ACK 없이 확정 | `SettleNothing` |
| 범위를 벗어남 | `Leave`: 보내기 전이면 `Forget`, `keepWhenOutOfScope`면 `paused`, 나머지는 파괴 |
| 파괴를 시작함(등록이 풀림 포함) | `BeginDestroy` |
| 레벨 block이 열림 | `OpenBinding`의 네 갈래: 끝났음, 파괴, `paused`, 손대지 않음 |
| 보낼 수 없게 됨 | `SetBlocked`가 참으로 바뀔 때. 타입 이름을 한 번 남긴다 |
| 클라이언트가 레벨을 내림 | `NetServerLevels::Close`가 레코드를 바로 비운다(`ClearRecord`) |

- 상태를 바꾸는 가장 안쪽 함수(`ClearRecord`, `BeginDestroy`, `SetBlocked`, `paused`를 세우는 곳, 확정)가 끄게 해 새 길이 생겨도 빠지지 않게 한다. 막혔다가 풀린 것을 다시 세지는 않는다. 처음 상태를 담지 못해(메모리 부족) 손대지 않았는지 아직 모르는 것은 기다리고, 손대지 않은 것으로 정해지면 뺀다. Debug 빌드는 남은 수를 읽을 때마다(기다리는 접속자마다 frame에 한 번) bit의 수와 맞춰 보고, bit가 선 레코드가 아직 기다릴 것인지도 본다.
- `PlayerStart`는 초기 집합의 ACK을 받은 뒤 나가므로, 클라이언트는 이미 그 상태를 받았다. 신뢰 메시지와 `State` frame의 순서에 기대지 않는다. 6.66절의 "`PlayerStart`를 받은 때 에셋을 기다리던 객체"가 바닥까지 담는 것은 이 순서 덕분이다. 어기면 아무것도 기다리지 않고 시작한다.
- **기다리는 동안 수신마다 PlayerController를 본다.** 살아 있지 않으면 Warning을 남기고 `Kicked`로 닫는다. 게임이 로딩 중인 플레이어의 PlayerController를 없앤 것이다. 보내기 직전에만 보면 늦다. 클라이언트는 PlayerController 없이 `ready`를 보내지 못하므로(6.67절) 두 쪽이 시한까지 까닭 모르게 멈춘다. `Started` 뒤에 없어진 것은 게임의 일이라 닫지 않는다.
- `PlayerStart`를 보내다 메모리가 모자라면 다음 수신에 다시 한다. 이미 닫기로 한 연결이면 그 까닭대로 닫히게 둔다. 그 밖의 실패는 `InternalError`로 닫는다. `hasPlayerState`는 보낼 때 PlayerState가 World에 있고 그 연결이 갖고 있거나 곧 받을 것인지다(`NetServerReplication::HasOrAwaits`). 복제를 껐거나 너무 커서 갈 수 없는 것을 있다고 하면 클라이언트가 제 시한까지 기다린다.
- **시한.** `net.session.start_timeout_ms`(기본 120000) 안에 `Started`가 되지 못하면 `StartTimeout`으로 닫는다. 멈춘 클라이언트의 Pawn이 World에 계속 서 있지 않게 한다. 로그에 어느 상태였는지, 남은 객체 수와 타입 셋, 기다리던 레벨을 적는다. 0이면 없음이고 개발용이다. 배포 빌드의 서버는 0을 받지 않고 기본값을 쓴다.
- **Pawn은 언제 생기는가.** `PostLogin`이 `WorldReady`에서 만든다(UE와 같다). 로딩 중인 플레이어를 보호하는 일은 게임이 정한다. 그 판단에 쓰게 `GameDirector::OnPlayerStarted(controller)`를 `Started`가 될 때 부른다. 주석에 "상대가 시한까지 이 때를 늦출 수 있다"를 적는다. 로그인마다 한 번이고, 그 전에 나간 사람에는 부르지 않는다. 이 기기의 플레이어는 기다릴 것이 없으므로 `PostLogin` 바로 뒤다. `NetHost`는 `GameInstance::NotifyPlayerStarted`로 알리고, hook 안의 `OpenWorld`는 로그인처럼 다음 `OnEngineTick`으로 미룬다. hook이 자기나 남을 내보내도 된다.
- **`Started` 전의 입력과 RPC는 받지 않는다.** 늦추는 동안 무적으로 움직이는 것을 막는다. NW7과 NW11이 이 규칙을 쓴다.
- 월드 전환(NW16)은 새 World마다 처음부터 다시 한다.
- 통계: `net.session.initial_sync.levels_ms`(첫 상태), `sync_ms`(둘째), `bytes`, `objects`, `blocked`, `timeouts`. 앞의 넷은 시작할 때 접속마다 한 번 재고, `blocked`는 그때 너무 커서 한 번도 보내지 못한 객체의 수를, `timeouts`는 시한을 넘긴 사람의 수를 더한다. `bytes`는 로그인부터 그 연결에 보낸 모든 것이다. 시작하면 같은 값을 Info 한 줄로 남긴다. `net.player`는 기다리는 접속자마다 얼마나, 무엇을 기다리는지 한 줄 적는다.

## 6.69 접속 해시

**schema 묶음 해시.** 타입의 안정 ID, schema 해시(6.2절), **기본값 지문**을 안정 ID 순으로 이어 BLAKE3로 묶는다. 형식 번호(`SchemaHashVersion`)를 앞에 넣는다. 표의 순서가 곧 schema 번호이므로 번호까지 같다는 뜻이 된다.

기본값을 넣는 까닭은 레벨과 prefab이 기본값과 다른 것만 저장하고, 손대지 않은 객체는 보내지 않기 때문이다(6.55절). 코드의 기본값만 다른 두 빌드는 두 해시가 모두 같은 채 조용히 갈린다. 그래서 지문은 **저장이 실제로 빼는 기준**이어야 한다.

- 타입의 기본값: `ClassDefaults`의 Cooked 지문.
- 그 클래스가 선언한 subobject마다의 기본값: `AcquireSubobjectDefaults`의 항목별 Cooked 지문. 소유 클래스의 `InitSubobjectDefaults`가 바꾼 값이 여기에만 나타난다. 복제하지 않는 component도 넣는다. 그 자리와 보임은 서버의 상태로 견준다.
- 복제 필드의 처음 값: 클래스의 객체와 선언 subobject를 World 없이 만들고(`ClassDefaultInstance`, `ApplySubobjectDefaults`) 복제 필드를 모두 양자화해 낸 해시(`HashNetValues`). 위의 두 지문에는 `Transient` 필드가 없다. 엔진의 복제 필드 대부분이 `Transient`이고, 레벨에 놓여 손대지 않은 객체의 것은 저장되지도 보내지도 않는다. 이것이 없으면 그 기본값이 다른 두 빌드가 진단 없이 갈린다. 두 벌을 만들어 견준다. 만들 때마다 다르면 타입의 이름을 적고 역할의 시작을 실패시킨다.
- 기본값 레코드가 없는 타입은 그 까닭의 번호를 넣는다. 그런 타입은 저장이 모든 값을 쓰므로 콘텐츠 해시가 덮는다. `InitSubobjectDefaults`가 거절하는 것처럼 언제나 같은 까닭으로 레코드를 만들지 못하는 클래스도 까닭과 오류 번호를 넣는다. 저장도 같은 오류로 실패하므로 갈릴 객체가 없다. World 없이는 적용할 수 없다고 거절하는 hook(`Unsupported`)만은 실제로 만들 때 성공한다. 그때도 거절하기 전에 준 복제 필드의 값은 넣는다. 거절한 뒤에 줄 값 가운데 `Transient` 복제 필드는 알 수 없다. 엔진의 C++ 클래스에는 그런 hook이 없고, Sparks 클래스가 그런지는 NW15에서 본다. 만들 때마다 값이 다른 클래스와 일시 오류(메모리 부족)는 역할의 시작을 실패시킨다.
- 복제 필드의 값만 넣지 않는다. 자리·보임처럼 필드가 아닌 상태와 `InitSubobjectDefaults`의 값이 빠진다. 대가는 콘텐츠 해시와 같다. 화면에만 쓰는 기본값을 고쳐도 양쪽을 함께 배포해야 한다.
- Cooked 지문은 EditorOnly 값을 빼므로 에디터 빌드와 배포 빌드가 같고, World 없이 구한다.
- `EditorOnly` 클래스는 표에 넣지 않는다. 게임 World에 붙지 않고, 배포 빌드에는 모듈째 없을 수 있어 번호와 해시가 어긋난다. 선언 subobject에는 올 수 없다(RMC3002).
- `Actor`에 복제 필드가 있으므로 **모든 Actor 클래스**가 표에 든다. Actor 클래스나 복제 필드가 있는 component를 `ClientOnly`나 `ServerOnly` 모듈에 두면 두 쪽의 표가 언제나 다르다. 접속이 거절되고 진단이 그 타입을 적는다. 에디터 모듈의 Actor 클래스는 `EditorOnly`로 표시하거나 `InspectorGallery`처럼 게임의 등록부에 넣지 않는다.
- 등록하지 않은 클래스를 가리키는 `ClassRef` 기본값은 저장 기준을 만들지 못한다. 등록되면 나아질 수 있는 오류이므로 기억하지 않고, 타입의 이름을 적고 역할의 시작을 실패시킨다. EditorOnly 값의 인코딩만 실패하는 클래스는 에디터 빌드와 배포 빌드의 해시가 갈린다. 둘 다 클래스를 고칠 일이다.
- 기본값을 실행할 때 `sin` 같은 함수로 계산하면 Windows와 Linux의 마지막 bit가 달라 해시가 갈릴 수 있다. 조용히 갈리는 대신 접속이 거절되고 진단이 타입 이름을 적는다. 상수로 적는다.

- 해시와 (안정 ID, 타입 해시) 목록은 `NetSchemaDigest`가 갖는다. 표는 갖지 않는다. 표가 타입을 쥐면 모듈을 내릴 수 없다(6c장).
- 클라이언트는 접속을 청할 때 World가 없다. `TryConnect`가 등록된 타입으로 표를 만들어 `NetSchemaDigest`만 남기고 버린다. 만들지 못하면 `TryConnect`가 그 오류로 실패한다.
- 서버는 World를 열 때 복제가 만든 표로 구해 `NetSessionServer::SetSchemaHash`로 넣는다. World를 바꿀 때마다 다시 넣는다. 듣기 시작하는 것과 처음 넣는 것은 한 호출 안이므로 0과 견줘지는 접속은 없다.
- 다음 World를 열지 못한 서버는 계속 듣는다. 그동안의 접속은 앞 World의 해시와 견주고, 같으면 World가 없다는 글과 함께 `Rejected`로 거절한다.
- 해시는 요청을 받을 때와 신원 확인이 끝났을 때 두 번 견준다. 확인하는 사이 새 World가 다른 표로 열리면 앞의 해시로 들인 접속자는 레코드를 읽지 못한다.
- 클라이언트는 World를 열 때 만든 표로 다시 구해 보낸 것과 견준다. 그사이 모듈이 타입을 더했을 수 있다. 다르면 늘거나 준 타입과 바뀐 타입을 로그에 적고 `SchemaMismatch`로 닫는다. 그래서 복제하는 타입을 더하는 게임 기능의 모듈은 두 쪽 모두 접속하기 전에 올려야 한다.
- 게임이 해시를 정하는 길은 없다. `NetHostDesc::schemaHash`를 없앤다.
- 덮지 않는 것: 자기 복제 필드가 없고 어느 클래스도 선언하지 않은 component의 기본값. 레벨과 prefab이 그것을 담으면 콘텐츠 해시가 덮고(아래 기본값 지문 표), 서버가 실행 중에 붙인 것은 자리와 보임을 언제나 보낸다. 나머지 값은 복제하지 않는 값이다.
- 실행 중의 핫 리로드가 접속한 연결에 하는 일은 6.2절과 NW15의 것이다. 그 뒤 새로 들어오는 연결은 서버가 지금 쓰는 표의 해시와 견준다.
- RPC 서명은 NW7에서 같은 해시에 더한다.

**콘텐츠 해시.** 두 쪽이 같은 레벨과 prefab을 쿠킹했는지 본다. 입력은 에셋 ID 순으로 늘어놓은 레벨과 prefab마다의 (에셋 ID, **저장 내용의 해시**)다.

- **저장 내용**은 쿠커가 만든 Cooked 본문이다. 압축하기 전, 쿠킹 대상(클라이언트·서버)에 따라 빼거나 바꾸기 전의 것이다. 쿠킹 입력에서 구하면 EditorOnly 값이 들어 있어, 화면 밖에서만 쓰는 값을 고쳐도 달라진다.
  - 레벨: `RecodeLevelBodyCooked`의 본문과 **모든 스트리밍 셀의 본문**. 셀을 빠뜨리면 스트리밍 레벨의 값 대부분이 빠진다. 안에 구워 넣은 레벨 인스턴스도 셀에 든다. 다른 레벨의 대상을 가리키는 행, 층마다의 종류, 셀마다 언제 켜지는지를 정하는 칸(격자, 공간 여부, 단계, 칸 번호, `clientOnlyVisible`, 층)도 넣는다. `LevelContentHash.h`의 `HashLevelContent`다.
  - prefab: 편 원형의 Cooked 본문과 그것으로 만들 객체를 정하는 칸(노드 정보, 그래프, 경로, 별칭). 품은 prefab도 펴져서 들어 있다. `PrefabContentHash.h`의 `HashPrefabContent`다. `cookedRevision`은 편집 원본에서 나와 EditorOnly 값을 고쳐도 바뀌므로 넣지 않는다.
  - 레벨, 셀, prefab마다의 **기본값 지문 표**(`bodyTypes`·`bodySubobjects`). 본문은 기본값과의 차이만 담는다. 두 쪽이 저마다 쿠킹하면 기본값이 달라도 본문이 같고, 로드의 지문 검사는 자기 빌드와 자기 패키지만 견주므로 이 표가 없으면 갈린 것을 아무도 모른다.
  - 넣지 않는 것: component 데이터, 조명, navigation. 프로필에 따라 달라지고 복제와 무관하다. 셀의 이름·상자·우선순위도 넣지 않는다. 읽는 순서와 거리 판정은 두 쪽이 달라도 된다.
  - 레벨 본문의 배치 기록에는 놓은 prefab의 `cookedRevision`이 들어 있다. 그래서 prefab의 EditorOnly 값만 고쳐도 그 prefab을 놓은 레벨의 해시는 바뀐다. 없는 차이를 있다고 하는 쪽이므로 그대로 둔다. 두 쪽을 같은 원본에서 쿠킹하면 나오지 않는다.
- **에셋마다 적는다.** `CookedManifestEntry`에 `contentHash`를 더하고 manifest 형식 번호를 올린다. 바뀌지 않은 에셋은 쿠커가 돌지 않으므로, 이번에 계산한 것만 합치면 증분 쿠킹의 해시가 전체 쿠킹과 달라진다. 재사용(`Reuse`)과 부분 쿠킹의 병합(`CopyEntry`)이 이 값을 옮긴다. 전체 해시는 `Finish`가 합쳐진 항목으로 구한다(`ComputeCookedContentHash`). 견줄 에셋이 하나도 없어도 0이 아니다.
- **빠뜨리지 않게 한다.** 어느 타입이 해시를 갖는지는 처리기가 답한다(`CookProcessor::HasContentHash` — 레벨과 prefab이 참). `Cook`은 `CookContext::contentHash`를 채운다. 답과 다르게 채웠으면 그 에셋의 쿠킹이, 게시할 항목이 답과 다르면 게시가 `InvalidContentHash`로 실패한다. 필드를 옮기지 않은 길이 생기면 조용히 0이 되기 때문이다. manifest를 읽을 때도 항목에서 다시 구한 값과 머리의 값이 다르면 거절한다. 부분 쿠킹이 이어받은, 지금은 등록하지 않은 타입의 항목은 게시할 때 보지 않는다.
- **한쪽 프로필만 쿠킹하는 레벨과 prefab이 있으면 접속하지 못한다.** 항목의 목록도 해시에 든다. 서버에 없는 prefab으로 만든 Actor를 클라이언트가 조용히 놓치지 않게 하는 규칙이다. 화면에만 쓰는 prefab도 서버의 쿠킹 대상(`alwaysCook`이나 primary 규칙)에 넣는다. 서버 쿠킹에서만 빠지는 처리기(`CookProcessor::AlwaysPrimary`가 프로필을 본다)는 지금 `AbilityCue` 하나이고, 그것은 prefab을 가리키지 않는다. 이런 경우의 거절에는 `the two sides did not cook the same assets`가 적힌다(아래 진단).
- 편집기의 쿠킹 기록(`EditorCookedManifest`)도 같은 형식이다. 항목을 합치거나 뺄 때마다 전체 해시를 다시 구한다.
- 해시에 넣는 것이나 차례를 바꾸면 그 해시의 판과 처리기의 버전 Guid를 함께 올린다. Guid를 두면 재사용한 항목이 옛 해시로 남는다.
- 명단이나 복제하는 필드만 골라 넣지 않는다. 견줄 목록이 6.55절과 하나라도 다르면 값이 조용히 갈리는데, 그 차이를 알려 줄 것이 없다. 대가는 화면에만 쓰는 값을 고쳐도 양쪽을 함께 배포해야 하는 것이다.
- 실행 중에는 `EngineAssetsSubsystem`의 manifest의 값을 읽기만 한다. 에디터와 쿠킹하지 않은 실행에는 값이 없다(0). `NetHostDesc::contentHash`가 0이 아니면 그것이 먼저다. 에셋을 다른 길로 읽는 게임이 쓴다.
- 두 값이 0이 아니고 같으면 받는다. 그 밖은 `ContentMismatch`다. schema 해시처럼 요청을 받을 때와 신원 확인이 끝났을 때 본다. 거절의 설명은 값이 없는 쪽을 `none`으로 적는다.
- `net.dev.skip_content_check`를 켜고 연 서버는 콘텐츠가 달라도 받는다. 기본은 꺼짐이고 배포 빌드에는 없다. 서버를 열 때 꺼졌다는 것을 경고하고, 다른 상대를 받을 때마다 두 값을 경고로 남긴다. 그 뒤의 이상한 증상이 이 때문일 수 있다. schema 해시의 검사는 끄지 않는다.
- 값이 없는 서버는 검사를 끄지 않으면 아무도 받지 못한다. 까닭과 끄는 법을 서버를 열 때 경고한다. 한 PC에서 편집기의 서버와 클라이언트를 돌리는 플레이(NW17)는 이 설정을 스스로 켠다.
- 레벨을 올릴 때의 명단 해시 검사(6.52절)는 그대로 둔다. 접속 뒤에 받은 콘텐츠까지 이 해시가 덮지 못하기 때문이다.

**불일치 진단**(개발 빌드). `SchemaMismatch`로 거절된 클라이언트는 어느 타입이 다른지 물을 수 있다. 메시지는 `NetSession/NetSchemaExchange.h`, 견주기와 글은 `NetGame`의 `NetSchemaCompare.h`다. 세션은 타입을 모른다.

1. 서버는 `JoinRejected`에 "목록을 보내면 답한다"는 표시(`asksForTypes`)를 싣고, 닫는 대신 그 연결을 `WaitingSchemaList`에 둔다. 다음 메시지가 2 s 동안 오지 않으면 닫는다. 메시지는 여덟까지이므로 끝이 있다. 클라이언트는 이 표시를 봤을 때만 바로 닫지 않고 `Rejected` 상태로 답을 기다린다. 기다리는 동안 게임이 보는 상태는 `Closing`이고, 끝난 까닭은 서버가 닫든, 응답이 끊기든, 게임이 나가든 서버가 준 것이다(이쪽 소켓이 실패한 때만 다르다).
2. 클라이언트가 `SchemaList`(종류 8)를 보낸다. 차례와 전체 수, 타입마다 안정 ID의 앞 8 byte와 해시의 앞 4 byte다. 메시지 하나에 300개, 여덟까지다. 넘으면 앞의 2,400개만 보낸다. 전체 수가 함께 가므로 서버도 잘린 것을 안다. 견주기는 보낸 마지막 ID까지만 하므로 잘린 뒤의 타입이 "한쪽에만 있음"으로 나오지 않는다.
3. 서버가 `SchemaDiff`(종류 9)로 답하고, 그것이 도착하면 닫는다. 종류(클라이언트에만, 서버에만, 해시가 다름)마다의 전체 수와 타입의 이름, 다른 타입의 앞 여덟에는 필드마다의 이름과 4 byte 해시를 싣는다. 한쪽에만 있는 타입을 앞에 놓는다. 대개 그것이 원인이다. 이름은 4 KiB, 전체는 16 KiB까지다. 들지 않는 이름은 수로만 가고, 들지 않는 필드 목록은 빠진다. 서버는 클라이언트에만 있는 타입의 이름을 모르므로 ID만 싣고, 클라이언트가 제 이름으로 적는다.
4. 클라이언트가 필드를 견주어 다른 것만 적는다. 필드의 해시(`NetSchema::FieldHash`)는 schema 해시에 드는 것 가운데 차례만 뺀 것이다. 앞에 필드가 하나 끼어들어도 뒤의 필드가 모두 다르다고 나오지 않는다. 필드가 모두 같으면 차례가 다르거나, 기본값 또는 선언한 subobject가 다른 것이라고 적는다. 두 쪽 로그에 같은 타입의 목록이 남는다. 필드의 차이는 두 목록을 다 가진 클라이언트에만 남는다. 한 struct를 나눠 복제하는 필드가 둘이면 멤버의 이름과 해시가 같으므로 하나를 하나와만 짝짓는다. 한 줄에는 타입 이름 24개, 필드 16개까지 적고 나머지는 수로 적는다. 로그가 긴 줄을 자르면 뒤의 이름과 남은 수가 함께 사라지기 때문이다. 답에 필드를 붙인 타입이 여덟을 넘으면 앞의 여덟만 견준다.

- 서버의 필드 목록은 지금 World의 표에서 읽는다. World를 열지 못한 서버는 이름만 준다. 클라이언트는 표를 갖지 않으므로 답을 받았을 때 한 번 만들고 버린다. 만들지 못하면 필드 없이 적는다.
- 목록은 접속마다 한 번이다. 두 번째 목록, 틀린 차례, 어긋난 전체 수나 개수, 작아지는 ID는 위반이다. 틀린 목록은 답 없이 닫고, 다음 것이 2 s 동안 오지 않아도 닫는다. 기다리는 연결은 `net.session.max_pending`에 세고, 넘치면 거절한 연결 다음으로 닫는다. 승인받지 않은 상대가 일을 시킬 수 있는 길이므로 이 한도들이 필요하다.
- 배포 빌드의 서버는 표시를 세우지 않고, 그 상태에서 온 `SchemaList`는 위반이다. 배포 빌드의 클라이언트는 표시를 봐도 목록을 보내지 않고 닫는다. 타입과 필드의 이름이 밖으로 나가지 않는다.
- 앞 8 byte가 겹치는 타입이 둘 있으면 해시를 구할 때 알린다. 진단이 틀릴 뿐 접속 판정과는 무관하다.
- 콘텐츠 불일치는 두 쪽의 전체 해시, 항목 수, 에셋 ID만의 해시 앞 8 byte를 견주어 적는다(`NetContentSummary`). 한쪽만 부분 쿠킹해 목록이 다른 것과 내용이 다른 것을 가린다. 뒤의 둘도 접속 요청에 싣는다(개발 빌드만). 배포 빌드는 0을 보낸다. 게임이 정한 해시(`NetHostDesc::contentHash`)에는 이 값이 없다.

**프로토콜 번호.** 접속 메시지의 형식이 바뀌었으므로 `NetProtocolVersion`을 2로 올린다. 전송뿐 아니라 접속 메시지와 복제 frame의 형식을 바꿔도 올린다(NWD100). 올리지 않으면 다른 커밋으로 빌드한 두 쪽이 까닭 대신 위반이나 시한으로 끊긴다.

## 6.70 시험

- 네 클래스의 기본값과 필터. 다른 연결에는 PlayerController가 없음. 계정 ID는 본인만 받음. 접속 뒤의 `SetIsBot`이 감.
- 도착 순서 전부: PlayerController·PlayerState·Pawn·GameState의 순열마다, 한 묶음과 여러 묶음마다, World 시작 전과 뒤마다 이어진 결과와 hook의 수·순서가 같음. 받은 `owner`와 `inactive`가 그대로임.
- hook 순서가 서버와 같음: 같은 게임 코드를 단독 실행과 클라이언트에서 돌려 부른 기록을 그대로 견줌(`OnReceivedPlayer` → `OnPlayerJoined` → `OnControllerChanged` → `OnRestart` → `OnSetupPlayerInput` → `OnNewPawn` → `OnPossessedPawnChanged`). A→B의 놓기 포함. `OnSetupPlayerInput`에서 `Player`가 있음.
- 게임 중 리스폰: Pawn과 `pawn`이 한 묶음으로 와도, 어느 쪽이 먼저 와도 알리기가 정확히 한 번이고 `OnStart`보다 먼저. 알리기 전에 A→B→C면 A와 C만 알림.
- 조종 바꾸기: 다른 Pawn으로, null로, 두 플레이어가 한 frame에 서로 바꿈, 옛 Pawn이 먼저 파괴됨, 새 Pawn이 범위 밖이었다가 들어옴, 새 Pawn의 에셋을 읽는 중, 역할이 먼저 바뀌거나 나중에 바뀜, 같은 Pawn을 놓았다 다시 조종(두 송신에 걸쳐·한 송신 안에서 각각 입력 컴포넌트가 다시 생김), `possessCount`가 되감김, 입력을 막은 채 리스폰, `autoManageActiveCameraTarget`이 꺼짐.
- hook 안에서: Pawn이나 자신을 파괴함, 다시 불린 `LinkReplicated`, 여덟 번 한도.
- 받는 쪽에서 PlayerState가 둘이 되지 않음. 받은 PlayerController·Pawn이 서버에서 없어질 때 이쪽이 다른 것을 파괴하지 않음. `Possess`·`UnPossess`가 거절됨. 남의 Pawn이 없어진 뒤 `PlayerState`의 `pawn`이 null. 자기 Pawn을 이쪽이 없애면 놓기가 바로 한 번 오고, 그 뒤의 `playerState` 알림에 되살아나지 않음.
- 간직한 PlayerState: 목록에서 빠짐, 돌아오면 같은 객체로 다시 들어감.
- 서버에서 재생성: 네 클래스마다. PlayerController는 클라이언트가 기다리는 중과 시작한 뒤 각각, 새것이 먼저·옛것의 파괴가 먼저·옛것이 에셋을 기다리다 늦게 생김의 셋 모두에서 새것으로 끝나고 오가지 않음, 참가 통지는 한 번. `playerSerial`이 0인 것은 고르지 않음. 받는 쪽의 재생성은 NW15다.
- 시작: `hasBegunPlay`가 먼저·`PlayerStart`가 먼저, `OnGameStarted`가 한 번, 시작 뒤에 온 GameState(컴포넌트마다 `OnGameStarted`가 한 번), 기다리는 동안 서버가 PlayerState를 없앰, 시작 실패가 받은 값을 덮지 않음, 참가를 알리는 도중에 PlayerController가 없어짐(컴포넌트의 hook·첫 Subsystem·마지막 Subsystem), 시작한 뒤 PlayerController가 없어졌다가 새것이 옴, 에셋을 기다리는 객체가 끝남·실패함·서버가 지움, 시한(에셋만 남음·다른 것이 남음), 기다리는 동안 쫓겨남, LocalPlayer가 없음, `wantsPlayerState = false`.
- 만들지 못했을 때: GameState·PlayerController·자기 PlayerState는 닫힘(PlayerController보다 먼저 온 경우 포함). 남의 PlayerState와 Pawn은 닫지 않음.
- `ready`: Pawn을 만들지 못함, 올리지 않은 셀에 놓인 Pawn을 조종하며 시작, Pawn 없이 시작해도 시작 자리 둘레의 셀이 올라옴, 시작 자리를 정하지 않음, 셀을 읽지 못함, 맵의 스트리밍 시작이 실패함, PlayerController가 온 frame에 참이 되지 않음, 셀 안의 레벨 인스턴스와 그 안쪽을 기다림, 그것을 읽지 못함, 기다리는 것이 로그에 남음.
- 초기 집합: 찍기 전에 모두 확정됨, 범위를 벗어나거나 등록이 풀림, 매 tick 새 객체가 생겨도 끝남, 손실 30%에서 끝남, 큰 레코드, 보낼 수 없는 객체(찍기 전에 막힌 것·찍은 뒤에 막힌 것), 손대지 않은 레벨 객체, `Syncing` 중 셀을 내림·범위를 벗어나 멈춤, 서버에 없는 레벨·온전하지 않은 명단·겹친 key·자리 부족은 기다리지 않음, 서버가 등록하는 중인 레벨은 기다림, 시한, 보고가 오지 않는 클라이언트, `Syncing` 중 게임이 PlayerController를 파괴함.
- schema 해시: 타입을 더함·뺌·필드 형식을 바꿈·기본값만 바꿈·`InitSubobjectDefaults`의 값만 바꿈(복제하지 않는 component의 자리와 `Transient` 복제 필드 포함)·`Transient` 복제 필드의 기본값만 바꿈은 달라지고 EditorOnly 기본값과 이름만 바꿈은 같음. 두 번 실행해도 같음. 만들 때마다 값이 다른 클래스는 이름을 적고 실패함. 기본값 hook이 언제나 거절하는 클래스는 실패하지 않음. `EditorOnly` 클래스는 표에 없음. 해시를 보낸 뒤 World를 열 때 타입이 늘어남(양쪽 각각). 등록한 차례가 달라도 같음. 신원을 확인하는 사이 해시가 바뀜. 듣는 서버가 다음 World의 해시를 구하지 못했다가 다시 엶.
- 콘텐츠 해시: 해시가 보는 칸마다 하나씩 바꿔 달라짐, 넣지 않는 칸을 바꿔 같음, 레벨 객체의 값만·자리만·component 상태만 바꿔도 달라지고 되돌리면 같음, 담긴 타입의 기본값만 바꿔도 달라짐, EditorOnly 값만 바꾸면 같음, 쿠킹 대상과 압축이 달라도 같음, 스트리밍 셀 안의 값만 바꿔도 달라짐, 증분·부분 쿠킹이 전체 쿠킹과 같음, 편집기의 쿠킹 기록이 항목을 합치고 뺀 뒤에도 읽힘, 답과 다르게 채운 처리기는 쿠킹 실패, 0인 항목은 게시 실패, 머리와 항목이 다른 manifest는 읽기 실패. 디스크의 manifest를 읽은 서버와 클라이언트가 각각 견줌, 한쪽만 0·0과 0은 거절, 검사를 끄면 받고 다를 때만 경고, 검사를 꺼도 schema는 견줌.
- 진단: 한쪽에만 있는 타입(양쪽 각각)·필드(더함·뺌·형식 바뀜·차례만 바뀜)·기본값, 두 번 보냄·모자람·차례 바뀜·전체 수가 어긋남·ID가 작아짐, 목록의 크기 0·300·301·2,400·2,401, 잘린 목록에서 거짓 "한쪽에만 있음"이 없음, 이름과 필드가 상한을 넘음, 손상된 답, 답을 기다리는 동안 나감·상대가 멈춤, 기다리는 연결이 한도를 넘음, 나쁜 망, 배포 설정에서 표시도 이름도 나가지 않음. 콘텐츠: 목록이 다름·내용이 다름·한쪽이 모름.
- 끝단: 서버 하나와 클라이언트 둘이 접속해 서로의 Pawn과 PlayerState를 보고, 하나가 나갔다 들어옴.

## 6.71 함께 고치는 문서

| 문서 | 바뀌는 것 | 고치는 단계 |
| --- | --- | --- |
| [5.1절](05-Session.ko.md) | `PlayerStart`는 번호 대신 PlayerState 유무, `JoinRejected`의 `asksForTypes`, `JoinRequest`의 콘텐츠 요약, 종류 8 `SchemaList`·9 `SchemaDiff` | f2·f4 |
| 5.2절 | 콘텐츠 해시는 레벨과 prefab의 저장 내용. 목록을 견주는 순서와 한도 | f4 |
| 5.6절 | 이 장의 6.66–6.68절을 가리킨다. 로딩 화면은 `Started`에서 내린다 | f2·f3 |
| 5.8절 | 사유 23 `StartTimeout`: 월드에 들어온 뒤 시한 안에 시작하지 못함 | f2 |
| 월드 스트리밍·레벨 인스턴스 | `World::AddLoadQuery`와 `World::IsLoadSettled`, Pawn이 없을 때의 스트리밍 소스 | f2 |
| 에셋 시스템의 manifest | 항목의 `contentHash`, 전체 콘텐츠 해시, 형식 번호 | f4 |
| 엔진 런타임 44.6절 | 잇기와 알리기를 나눔, 부르는 hook의 목록, 시작 자리 | f1·f2 |
| 6c장 타입 표 | World 밖에서는 해시만 구하고 표를 쥐지 않음 | f4 |
| 41장 재생성 | `ROCKS_NATIVE`에서 리플렉션으로 옮긴 handle | f1 |
