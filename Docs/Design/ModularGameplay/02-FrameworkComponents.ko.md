# 모듈식 게임플레이 — 2. 프레임워크 컴포넌트

[목차](README.ko.md)

단계 MG1, 묶음 CM24. UE: `MG/Public/Components/GameFrameworkComponent.h`, `PawnComponent.h`, `ControllerComponent.h`, `PlayerStateComponent.h`, `GameStateComponent.h`.

## 2.1 클래스

모두 `Gameplay` 모듈 `Gameplay/Components/`에 둔다. transform이 없는 `Component` 파생이고 추상이다.

| 클래스 | 부모 | 소유 Actor | 더하는 것 |
|---|---|---|---|
| `GameFrameworkComponent` | `Component` | 아무 Actor | `HasAuthority` |
| `PawnComponent` | `GameFrameworkComponent` | `Pawn` 파생 | Pawn, PlayerState, Controller 찾기 |
| `ControllerComponent` | `GameFrameworkComponent` | `Controller` 파생 | Pawn, PlayerState 찾기, `IsLocalController`, `PlayerViewPoint`, `OnReceivedPlayer`, `OnPlayerTick` |
| `PlayerStateComponent` | `GameFrameworkComponent` | `PlayerState` 파생 | Pawn 찾기 |
| `GameStateComponent` | `GameFrameworkComponent` | `GameState` 파생 | GameDirector 찾기(권한 있는 쪽만), `OnGameStarted` |

UE의 `bAutoActivate = false`는 옮길 것이 없다. Rocks 컴포넌트의 Tick은 원할 때만 켠다.

찾기 함수는 `ObjectHandle`을 돌려준다. World 객체를 포인터로 들고 있지 않는 규칙 때문이다. 이름은 `Pawn`·`Controller`와 같은 `PawnHandle`·`PlayerStateHandle`·`ControllerHandle`·`GameStateHandle`·`DirectorHandle`이다.

UE의 `GetGameInstance`는 옮기지 않는다. GameInstance는 엔진 Registry의 객체라 World 객체를 빌린 채 빌릴 수 없다. 게임 전체 기능은 `GetGameInstanceSubsystem<T>(GetWorld())`로 찾는다. 이미 있는 함수라 컴포넌트에 다시 두지 않는다.

시점은 `Controller::PlayerViewPoint(location, rotation)`이 정한다(UE `GetPlayerViewPoint`). 기본은 조종 Pawn의 눈이다. PlayerController는 카메라가 한 번이라도 갱신됐으면 카메라 시점이고, 그 전에는 보는 대상의 눈이다. UE는 그 전에 대상 Actor의 위치를 쓴다. Rocks는 스트리밍 소스와 같은 규칙(눈)을 써서 첫 프레임의 높이가 어긋나지 않게 한다. 볼 자리가 없으면 거짓이다.

스크립트 파생은 열지 않는다. `Pawn`·`Controller`·`GameState`도 아직 스크립트로 파생할 수 없다. 프레임워크 Actor를 스크립트에 여는 단계에서 함께 연다.

## 2.2 소유 Actor 검사

파생 넷은 `OnRegister`에서 소유 Actor의 타입을 확인한다. 맞지 않으면 `InvalidArgument`로 등록이 실패하고 이유를 Error 로그로 남긴다. UE는 `ensure`만 하고 null을 돌려준다. 잘못 붙은 컴포넌트가 조용히 아무 일도 안 하게 두지 않는다.

## 2.3 hook을 부르는 자리

| hook | 부르는 쪽과 시점 | UE |
|---|---|---|
| `ControllerComponent::OnReceivedPlayer()` | `GameInstance` 로그인이 Player·PlayerController·PlayerState를 서로 다 이은 뒤, `PostLogin` 앞. 로컬 플레이어와 접속한 사람 모두다. 이미 이어진 PlayerController에 나중에 붙은 컴포넌트는 자기 `OnStart` 앞에서 한 번 받는다 | `ReceivedPlayer`(게임이 직접 부른다) |
| `ControllerComponent::OnPlayerTick(context)` | `PlayerController::OnTick`의 `OnPlayerTick` 바로 뒤. pause 중에는 부르지 않는다 | `PlayerTick`(게임이 직접 부른다) |
| `GameStateComponent::OnGameStarted()` | `GameState::HandleBeginPlay`가 성공한 뒤(`HasMatchStarted`가 참이 된 직후). 이미 시작한 GameState에 붙은 컴포넌트는 자기 `OnStart` 앞에서 한 번 받는다 | `HandleMatchHasStarted`(게임이 직접 부른다) |

UE의 `HandleMatchHasEnded`는 경기 상태 기계(`AGameState::MatchState`)가 부른다. Rocks의 `GameState`에는 그 기계가 없다. 게임이 끝나는 시점은 게임이 정하므로 hook을 만들지 않는다.

- 순서: `ControllerComponent`는 등록한 순서다. `GameStateComponent`는 Actor의 컴포넌트 목록 순서다.
- 부르기 전에 handle을 모아 두고, 부를 때마다 살아 있는지 다시 본다. hook 안에서 컴포넌트를 더하거나 지워도 된다. 도는 중에 더한 것은 이번에 부르지 않는다. hook이 PlayerController를 지우거나 플레이어를 떼면 남은 컴포넌트는 부르지 않는다.
- `OnReceivedPlayer`와 `OnGameStarted`는 꺼진 컴포넌트도 받는다(UE와 같다). 한 번뿐인 일이라, 꺼져 있던 사이에 지나가면 다시 알 길이 없다. `OnAwake`까지 끝나지 않은 컴포넌트는 `OnStart` 앞에서 받는다.
- `OnPlayerTick`은 시작했고 켜진 컴포넌트만 받는다.
- `OnStart` 앞에서 부르는 자리는 `Component::OnFrameworkStart`다([엔진 런타임](../EngineRuntime/17-ActorLifecycle.ko.md) 17.8절 ERD189).
- PlayerController가 `ControllerComponent` handle 목록을 따로 갖는다. 컴포넌트가 등록·해제할 때 스스로 들고 난다. 붙은 것이 없는 PlayerController의 Tick에는 비용이 없고, 있어도 Tick에서는 할당하지 않는다.
- 재생성한 컴포넌트와 PlayerController는 새 객체로 다시 이어진다. 새 컴포넌트는 `OnStart`를 다시 받으므로 두 알림도 다시 받는다.
- 클라이언트 World의 GameState는 아직 시작을 복제하지 않는다(GameState 복제는 네트워킹 NW5 뒤). 그때 받은 `HasMatchStarted`가 같은 자리를 부른다.

## 2.4 시험

- 파생 넷이 맞는 소유 Actor에 붙고, 틀린 소유 Actor에는 등록이 실패하고 Error가 남는다.
- 빙의 전후의 `GetPlayerState`·`GetController`, 빙의를 바꾼 뒤의 값.
- 서버·클라이언트·Standalone World에서 `HasAuthority`.
- 시점: 카메라가 갱신된 뒤 카메라와 같다. Pawn 없는 AiController는 거짓이고 출력을 바꾸지 않는다.
- `OnReceivedPlayer`: 붙인 뒤 로그인(`PostLogin`보다 먼저), 로그인 뒤 붙이기(`OnStart`보다 먼저)에서 각각 한 번. 꺼진 채 붙인 것은 시작할 때 한 번. 접속한 사람도 받는다. AiController에서는 부르지 않는다. hook이 자신을 끄거나 파괴하면 시작하지 않고, 플레이어를 떼면 남은 것은 받지 않는다.
- `OnPlayerTick`: 붙은 순서, pause 중 생략, 꺼진 컴포넌트 생략, hook 안에서 자신을 파괴, 다른 컴포넌트 추가·파괴, PlayerController 파괴.
- `OnGameStarted`: 시작 전 붙이기, 시작 뒤 붙이기, hook 안에서 붙이기에서 각각 한 번. 시작 실패와 되풀이한 시작에서는 부르지 않는다.
- 재생성한 `ControllerComponent`는 목록에 한 번만 들고 플레이어를 다시 받는다.
