# 모듈식 게임플레이 — 2. 프레임워크 컴포넌트

[목차](README.ko.md)

단계 MG1, 묶음 CM24. UE: `MG/Public/Components/GameFrameworkComponent.h`, `PawnComponent.h`, `ControllerComponent.h`, `PlayerStateComponent.h`, `GameStateComponent.h`.

## 2.1 클래스

모두 `Gameplay` 모듈 `Gameplay/Components/`에 둔다. transform이 없는 `Component` 파생이고 추상이다.

| 클래스 | 부모 | 소유 Actor | 더하는 것 |
|---|---|---|---|
| `GameFrameworkComponent` | `Component` | 아무 Actor | `HasAuthority`, GameInstance 찾기 |
| `PawnComponent` | `GameFrameworkComponent` | `Pawn` 파생 | Pawn, PlayerState, Controller 찾기 |
| `ControllerComponent` | `GameFrameworkComponent` | `Controller` 파생 | Pawn, PlayerState 찾기, `IsLocalController`, 시점, `OnReceivedPlayer`, `OnPlayerTick` |
| `PlayerStateComponent` | `GameFrameworkComponent` | `PlayerState` 파생 | Pawn 찾기 |
| `GameStateComponent` | `GameFrameworkComponent` | `GameState` 파생 | GameDirector 찾기(권한 있는 쪽만), `OnGameStarted` |

UE의 `bAutoActivate = false`는 옮길 것이 없다. Rocks 컴포넌트의 Tick은 원할 때만 켠다.

찾기 함수는 `ObjectHandle`을 돌려준다. World 객체를 포인터로 들고 있지 않는 규칙 때문이다.

```cpp
ROCKS_CLASS(Abstract)
class ROCKS_GAMEPLAY_API PawnComponent : public GameFrameworkComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit PawnComponent(Allocator& allocator) noexcept;

    // 소유 Pawn이다(등록 뒤에는 늘 있다).
    ObjectHandle GetPawn() const noexcept;

    // 소유 Pawn의 PlayerState다. 빙의되지 않았으면 null이다.
    ObjectHandle GetPlayerState() const noexcept;

    // 소유 Pawn을 다루는 Controller다. 없으면 null이다.
    ObjectHandle GetController() const noexcept;
};
```

## 2.2 소유 Actor 검사

파생 넷은 `OnRegister`에서 소유 Actor의 타입을 확인한다. 맞지 않으면 `InvalidArgument`로 등록이 실패하고 이유를 Error 로그로 남긴다. UE는 `ensure`만 하고 null을 돌려준다. 잘못 붙은 컴포넌트가 조용히 아무 일도 안 하게 두지 않는다.

## 2.3 hook을 부르는 자리

| hook | 부르는 쪽과 시점 | UE |
|---|---|---|
| `ControllerComponent::OnReceivedPlayer()` | `PlayerController::SetPlayer`가 LocalPlayer와 이은 뒤. 이미 이어진 PlayerController에 나중에 붙은 컴포넌트는 자기 `OnStart` 앞에 한 번 받는다 | `ReceivedPlayer`(게임이 직접 부른다) |
| `ControllerComponent::OnPlayerTick(context)` | `PlayerController::OnTick`의 `OnPlayerTick` 바로 뒤. pause 중에는 부르지 않는다 | `PlayerTick`(게임이 직접 부른다) |
| `GameStateComponent::OnGameStarted()` | `GameState::HandleBeginPlay`가 성공한 뒤. 이미 시작한 GameState에 붙은 컴포넌트는 자기 `OnStart` 앞에 한 번 받는다 | `HandleMatchHasStarted`(게임이 직접 부른다) |

UE의 `HandleMatchHasEnded`는 경기 상태 기계(`AGameState::MatchState`)가 부른다. Rocks의 `GameState`에는 그 기계가 없다. 게임이 끝나는 시점은 게임이 정하므로 hook을 만들지 않는다.

- 부르는 순서는 Actor의 컴포넌트 목록 순서다.
- 부르기 전에 handle을 모아 두고, 부를 때마다 살아 있고 켜져 있는지 다시 본다. hook 안에서 컴포넌트를 더하거나 지워도 된다. 도는 중에 더한 것은 이번에 부르지 않는다.
- `OnPlayerTick`을 받을 컴포넌트가 없으면 목록을 훑는 비용만 든다. 훑는 비용을 없애려고 PlayerController가 `ControllerComponent` handle 목록을 따로 갖는다. 컴포넌트가 등록·해제할 때 스스로 들고 난다.

## 2.4 시험

- 파생 넷이 맞는 소유 Actor에 붙고, 틀린 소유 Actor에는 등록이 실패하고 Error가 남는다.
- 빙의 전후의 `GetPlayerState`·`GetController`, 빙의를 바꾼 뒤의 값.
- 서버·클라이언트·Standalone World에서 `HasAuthority`.
- `OnReceivedPlayer`: 붙인 뒤 로그인, 로그인 뒤 붙이기에서 각각 한 번. AiController에서는 부르지 않는다.
- `OnPlayerTick`: pause 중 생략, 꺼진 컴포넌트 생략, hook 안에서 자신을 파괴, 다른 컴포넌트 추가·파괴.
- `OnGameStarted`: 시작 전 붙이기, 시작 뒤 붙이기에서 각각 한 번. 시작 실패면 부르지 않는다.
