# 게임플레이 디버거 — 5. 자유 카메라와 게임 UI 숨기기(GD6)

[목차](README.ko.md)

디버거가 켜져 있는 동안 화면을 보는 방법을 바꾸는 도구 둘이다. UE의 확장 `GameplayDebuggerExtension_Spectator`와 `GameplayDebuggerExtension_HUD`의 대응이다.

## 5.1 키와 화면

| 키 | 하는 일 | UE |
|---|---|---|
| `Tab` | 자유 카메라 켜고 끄기 | 같다 |
| Ctrl + `` ` `` | 게임 UI 숨기고 보이기 | 같다 |

- 디버거가 켜져 있을 때만 받는다. 누른 키를 떼기까지 게임에 숨기는 것은 본체의 다른 키와 같다(3.4절).
- 대상 줄 다음에 `Tab: Camera   Ctrl+Grave: Game UI`를 보인다. 카메라는 켜져 있으면 초록, 게임 UI는 보이면 초록이다. 나머지는 회색이다.
- 디버거를 끄거나, 플레이어가 나가거나, World가 끝나면 둘 다 원래대로 돌린다.

명령은 다음 둘이다. 상태가 없으면 뒤집는다. 디버거가 꺼져 있으면 `the gameplay debugger is off`라고 알리고 아무것도 바꾸지 않는다.

| 명령 | 하는 일 |
|---|---|
| `game.debugger.camera [on\|off]` | 자유 카메라 |
| `game.debugger.ui [on\|off]` | 게임 UI. `off`가 숨기기다 |

## 5.2 자유 카메라

플레이어의 화면만 떼어 내어 날아다니는 카메라다. 게임은 그대로 돈다. 멈춘 World에서도, 느려진 World에서도 실제 시간으로 움직인다. 벽에 막히지 않는다.

**시작과 끝.** 켜면 게임 카메라의 자리, 방향, 화각에서 시작한다. 롤은 버린다. 게임 카메라가 아직 없으면 켜지지 않는다. 끄면 게임 카메라로 바로 돌아간다. 두 경우 모두 그 프레임의 시점에 `cameraCut`을 세운다. 앞 프레임과 이어지지 않는 화면이므로 렌더러가 시간 누적을 버려야 한다.

**조작.**

| 입력 | 하는 일 |
|---|---|
| W, S, ↑, ↓, 왼쪽 스틱 | 보는 방향으로 앞뒤 |
| A, D, 왼쪽 스틱 | 좌우 |
| E, Space, 오른쪽 트리거 | 위(월드 +Z) |
| Q, C, 왼쪽 트리거 | 아래 |
| 마우스, 오른쪽 스틱, ←, → | 돌아보기. 피치는 ±89.9도까지다 |
| 휠, 패드 어깨 버튼 | 속도 0.5배씩 바꾸기(0.5배부터 20배) |
| `,` `.`, 패드 십자 위아래 | 화각 넓히고 좁히기(5도–170도) |
| O | 대상 둘레 돌기 켜고 끄기 |
| Ctrl + O | 화면 가운데에 보이는 자리의 둘레 돌기 켜고 끄기 |

- 이동 식과 수치는 UE `SpectatorPawnMovement`와 같다. 최고 1,200cm/s, 가속 4,000, 감속 12,000이고 속도 배율은 셋에 모두 곱한다.
- 마우스는 픽셀마다 0.175도, 스틱과 화살표는 초당 45도다(UE `DefaultPawn`).
- 화각은 누르는 순간 1도, 누르고 있으면 초당 30도 바뀐다. UE는 OS의 키 반복 속도를 따른다.
- 속도를 바꾸는 키에 숫자 패드 +, −는 없다. 디버거가 항목 줄을 넘기는 데 쓴다. LeftControl로 내려가기도 없다. Ctrl을 함께 누르는 키와 겹친다.
- 패드는 그 플레이어의 것이다(`PlayerController`의 패드 번호).

**둘레 돌기.** 중심에서 거리를 지키며 돈다. 중심은 대상 둘레 돌기면 대상의 보이는 컴포넌트를 모두 담은 상자의 가운데다. 그런 컴포넌트가 없으면 Actor의 자리다. 대상이 움직이면 중심도 따라간다. 대상이 사라지면 마지막 자리에 남는다. 보이는 자리의 둘레 돌기는 카메라에서 앞으로 1km까지 쏜 선이 `Visibility` 채널에서 처음 맞은 자리다. 맞은 것이 없으면 켜지지 않는다.

- 돌아보기와 좌우, 위아래 이동은 중심 둘레를 돈다. 앞뒤 이동은 거리를 바꾼다.
- 거리는 30cm 아래로 줄지 않는다. 위나 아래에서 10도 안으로는 들어가지 않는다. 수직에서 방향이 뒤집히기 때문이다.

**원래 카메라 표시.** 켜져 있는 동안 게임 카메라의 시야를 선으로 그린다(끝까지 10m, UE `DrawFrustumComponent`의 기본값). 게임 카메라가 움직이면 따라간다. UE는 떼어 낸 순간의 자리에 남는다.

## 5.3 게임과 화면을 나누는 자리

UE는 PlayerController를 디버그용 것으로 바꿔 끼운다. 플레이어와 Pawn의 소유 관계가 잠깐 바뀌므로 게임 코드가 그 순간을 볼 수 있다. Rocks는 PlayerController를 그대로 두고 `CameraDirector`에 화면용 시점을 따로 둔다(GDD9).

```cpp
void CameraDirector::SetOutputOverride(const CameraView& view) noexcept;
void CameraDirector::ClearOutputOverride() noexcept;
bool CameraDirector::HasOutputOverride() const noexcept;
CameraView CameraDirector::OutputView() const noexcept;
```

| 쓰는 곳 | 시점 |
|---|---|
| 게임 로직: `View()`, `PlayerViewPoint`, 카메라 흔들림, 조준 | 게임 카메라 |
| 화면: `OutputView()`, `LodDistanceFactor()`, `CollectPostProcessLayers()` | 자유 카메라가 켜져 있으면 자유 카메라 |

- 장면을 그리는 호스트는 `View()`가 아니라 `OutputView()`를 읽는다. 화면용 시점이 있으면 게임 카메라의 fade와 후처리는 적용하지 않는다. 화면이 어두워지는 연출 중에도 볼 수 있어야 한다.
- 디버거의 "보고 있는 Pawn"(3.3절)과 항목에 주는 시점은 자유 카메라의 것이다. UE와 같다.
- 켜져 있는 동안 카메라 자리에 스트리밍 소스를 하나 더 낸다. 플레이어의 소스는 그대로다.
- 소리의 듣는 자리는 아직 게임이 정한다(`AudioWorldSubsystem::SetListener`). 호스트가 카메라에 이을 때 `OutputView()`를 쓴다.

**입력.** 카메라가 켜져 있으면 플레이어의 입력은 게임에 가지 않는다.

- 켠 다음 첫 프레임에 게임은 누르고 있던 키를 뗀 것으로 본다. 그러지 않으면 달리던 Pawn이 계속 달린다(`InputState::ReleaseHeld`). 그 뒤로는 빈 입력이다(`InputState::HideAll`).
- 끌 때 누르고 있던 키는 뗄 때까지 게임에 숨긴다(`InputState::HideHeld`). W로 날던 중에 끄면 Pawn이 바로 달리지 않는다.
- 커서 위치와 패드의 연결 상태는 남긴다. 입력이 아니라 장치의 상태다.

## 5.4 게임 UI 숨기기

PlayerController에 표지를 둔다(GDD10).

```cpp
void PlayerController::SetGameUiHidden(bool isHidden) noexcept;
bool PlayerController::IsGameUiHidden() const noexcept;
```

게임 viewport가 프레임마다 읽어 그 플레이어의 화면 Widget과 화면에 붙은 월드 Widget을 숨긴다. 전체 화면 층은 플레이어의 것이 아니므로 한 명이라도 숨기면 숨긴다. 디버그 글자는 따로 있는 층이라 남는다. 3D 월드 Widget은 장면의 물체라 남는다. `ui.capture`가 아닌 스크린샷에도 쓸 수 있게 디버거와 관계없는 공개 함수로 둔다.

- 숨겨도 입력의 길은 바뀌지 않는다. UI가 입력을 가진 동안에는 디버거가 키를 받지 못하므로(3.4절), 메뉴를 연 채 숨긴 UI는 `game.debugger.ui on`으로 되돌린다.
- PlayerController가 바뀌면 새 것에 다시 적용한다.

UE는 디버거를 켜면 HUD를 숨기고 시작한다. Rocks의 화면 Widget에는 메뉴와 자막도 있으므로 보이는 채로 시작한다.

## 5.5 설정

`GameplayDebuggerSettings`에 칸 둘을 더한다.

| 칸 | 기본값 |
|---|---|
| `cameraKey` | `Tab` |
| `gameUiKey`(Ctrl과 함께) | `Tilde` |

다른 키와 겹치면 안 되는 규칙은 3.7절과 같다.

자유 카메라의 조작 키는 고정이다. 카메라가 켜져 있을 때 항목의 키와 겹치면 항목이 먼저 받는다. 화면에 이미 그 키가 보이기 때문이다.

## 5.6 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| GDD9 | 자유 카메라는 `CameraDirector`의 화면용 시점이다. PlayerController를 바꾸지 않는다 | 디버그 도구가 게임의 소유 관계를 바꾸면 보려던 상태가 달라진다. 네트워크 게임에서도 서버가 모른다 |
| GDD10 | 게임 UI 숨기기는 PlayerController의 표지다 | 디버거 모듈은 UI를 모른다(1.2절). UI는 이미 프레임마다 PlayerController를 읽는다 |
| GDD11 | 확장을 더하는 공개 API를 두지 않는다 | UE의 확장은 키를 받는 것이 전부다. Rocks에서는 항목이 키를 받는다. 필요한 둘은 본체에 넣는다 |

## 5.7 UE와 다른 점

1. 화면 메시지(`AddOnScreenDebugMessage`)를 켜고 끄는 Ctrl+Tab이 없다. 그런 화면 메시지가 없다.
2. 클릭으로 고른 Actor의 정보와 재질 이름을 보이지 않는다. 디버거의 대상과 항목이 그 일을 한다. 그래서 둘레 돌기의 중심도 고른 Actor가 아니라 디버거의 대상이다.
3. 렌더링 얼리기(F), 보기 모드(V), 버퍼 보기(B, Enter)가 없다. 렌더러의 보기 모드가 게임 화면에 들어올 때 더한다.
4. 둘레를 도는 중심이 움직이는 대상을 따라간다.

## 5.8 시험

- 이동: 가속, 최고 속도, 감속, 대각선, 속도 배율과 그 한계, 긴 프레임, 입력 없음.
- 돌아보기의 피치 한계, 화각의 한계.
- 둘레 돌기: 거리 유지, 최소 거리, 위아래 한계, 움직이는 중심, 중심에 붙은 카메라.
- `OutputView`: 켠 프레임과 끈 프레임의 `cameraCut`, 멈춘 World, 게임 `View()`가 그대로임, 후처리와 거리 배율.
- 입력: 켠 첫 프레임의 뗌, 그 뒤의 빈 입력, 끈 뒤 누르고 있던 키, 같은 프레임의 눌림.
- 멈춘 World와 느린 World에서 같은 속도.
- 디버거 끄기, 플레이어 퇴장, PlayerController 교체, World 끝에서 되돌림.
- 자유 카메라로 고른 Pawn, 스트리밍 소스.
- 게임 UI: 층마다 숨김과 되돌림, 나중에 만든 층, 두 플레이어의 전체 화면 층, 디버그 글자는 남음.
- 명령의 결과 글, 디버거가 꺼져 있을 때.
