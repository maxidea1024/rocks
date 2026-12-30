# 게임플레이 디버거 — 3. 디버거 본체(GD2)

[목차](README.ko.md)

## 3.1 보고서

`GameplayDebuggerReport`는 항목 하나가 채우는 값이다. 글을 한 버퍼에 모으므로 자리가 잡힌 뒤에는 매 프레임 할당하지 않는다.

| 넣는 것 | 함수 |
|---|---|
| 줄 | `Line()`이 돌려준 것에 `Text`(흰색), `Value`(노란색), `Colored(color, …)`, `At(x)` |
| 단과 바탕 | `BeginColumns`, `BeginColumn`, `EndColumns`, `Background`, `Bar`(2장과 같다) |
| 도형 | `AddPoint`, `AddSegment`, `AddArrow`, `AddBox`, `AddCylinder`, `AddCapsule`, `AddCone`, `AddCircle`, `AddPolygon` |
| 월드 글자 | `AddLabel`, `AddLabelAbove` |

- `Value`는 글, 정수, 실수, 참거짓, `Vec3d`와 `Formatter`가 있는 타입을 받는다. `Name`은 이름 풀이 있어야 글이 되므로 `World/ObjectName.h`의 `AppendNameText`로 바꿔 넣는다. 실수는 소수 둘째 자리까지다(UE `%.2f`).
- 도형은 UE `FGameplayDebuggerShape`의 종류다. 옆에 글을 붙일 수 있다. 유한하지 않은 값이면 넣지 않는다.
- 점은 꽉 찬 정이십면체(삼각형 20개)로 그린다. UE는 선 512개의 구다. EQS 항목은 점을 2,048개까지 넣으므로 선으로 그리면 `LineBatcher`의 선 상한에 닿아 다른 선이 빠진다.
- 도형의 상한은 보고서마다 16,384개다(GDD7). 넘치면 넣지 않고 `IsIncomplete()`가 참이다. 화면에 `(incomplete)`를 붙인다. 조용히 빠지지 않는다.
- 할당 실패도 `IsIncomplete()`다. 항목이 자기 목록을 다 모으지 못했을 때는 `MarkIncomplete()`로 알린다. 짧아진 목록을 온전한 것처럼 보이지 않는다.

## 3.2 본체

`GameplayDebuggerSubsystem`은 Game과 Tryout World에 생긴다. 로컬 플레이어마다 다음을 가진다.

- 켜졌는지, 대상 Actor, 줄 번호(항목이 열을 넘을 때), 항목 객체와 켠 항목, 보고서.

모듈의 GameInstance Subsystem이 World가 열릴 때 디버거를 게임과 항목의 목록에 잇고, 닫힐 때 끊는다. 게임 없이 만든 World에서는 `Connect`를 직접 부른다. 키와 거리 같은 설정도 이을 때 읽는다.

입력은 받는 대로 요청으로 모으고, 일은 LateUpdate에서 한다. 입력을 받는 동안에는 PlayerController를 빌려 쓰고 있어 읽을 수 없다.

플레이어가 World에서 나가면 상태를 버린다. 대상이 사라지거나 파괴 대기가 되면 대상만 비운다. 마지막 대상의 이름은 머리 줄에 `(destroyed)`와 함께 남긴다.

처음 켤 때 항목 객체를 만든다. 켜지 않는 게임은 키 하나를 보는 비용만 든다. 끄면 보고서를 비우고 객체는 남긴다. 다시 켜면 켠 항목과 줄 번호는 그대로이고, 대상은 새로 고른다(3.3절).

**모으기**(1.4절)의 문맥 `GameplayDebuggerContext`는 World, 플레이어의 PlayerController와 그가 조종하는 Pawn(없을 수 있다), 대상(없을 수 있다), 시점(자리와 방향)이다. 항목은 World를 고치지 않는다. 값을 읽는 함수만 부른다. 항목이 불리는 동안(만들기, 모으기, 키, 대상 바뀜 알림) 디버거를 고치는 함수는 `WrongContext`다. 그때 연결을 끊는 것은 코드 오류이므로 Fatal이다.

## 3.3 대상 고르기

키를 0.2초 이상 누르고 있으면 보고 있는 Pawn을 고른다. 누르는 동안 매 프레임 다시 고르고, 떼면 정해진다(UE와 같다).

- 후보는 Pawn이다. 자기 Pawn, 관전 Pawn, 숨긴 Actor, 충돌을 끈 Actor는 뺀다.
- 시점에서 25,000cm 안이고 시선과 45도 안이어야 한다. 두 값은 설정이다.
- 시선과 가장 가까운 각도의 것을 고른다. 각도가 같으면 가까운 것이다. UE는 먼저 찾은 것이다.
- 후보가 없으면 앞의 대상을 그대로 둔다.
- Shift를 누른 채면 자기 Pawn이다. 조종하는 Pawn이 없으면 PlayerController다.

켤 때는 매번 새로 고른다(UE `ToggleActivation`).

- 보고 있는 Pawn을 고르고, 후보가 없으면 자기 Pawn이다. PlayerController도 없으면 대상 없이 켜진다.
- Shift를 누른 채 짧게 누르면 바로 자기 Pawn이다.
- 길게 눌러서 켜면 고르기만 한다. 후보가 없으면 앞의 대상을 그대로 둔다.
- 특정 Actor를 보려면 먼저 켜고 대상을 정한다. 명령 `game.debugger.select`가 그렇게 한다.

## 3.4 키

| 키 | 하는 일 |
|---|---|
| `'` 짧게 | 켜고 끄기. 켤 때 보고 있는 Pawn을 고른다 |
| Shift + `'` 짧게 | 켜고 끄기. 켤 때 자기 Pawn을 고른다 |
| `'` 길게 | 대상 고르기. 꺼져 있으면 켠다. Shift를 누르고 있으면 자기 Pawn이다 |
| 숫자 패드 0–9 | 그 자리의 항목 켜고 끄기 |
| 숫자 패드 +, − | 항목 줄 넘기기(열을 넘을 때) |
| 항목의 키 | 항목이 켜져 있을 때만 |

누르고 있던 시간은 게임 시각이 아니라 실제 시간으로 잰다. World가 멈춰 있어도, 느려져 있어도 같다.

**가로채기(GDD5).** PlayerController에 입력 가로채기를 더한다.

```cpp
class PlayerInputInterceptor {
    // 이 프레임의 입력을 게임보다 먼저 본다. 쓴 키는 input.Hide(key)로 숨긴다.
    virtual void OnPlayerInput(PlayerController& player, input::InputState& input) noexcept = 0;
};
Result<void> PlayerController::AddInputInterceptor(PlayerInputInterceptor& interceptor);
```

입력을 복사한 바로 뒤, 제스처와 액션 평가보다 먼저 부른다. `InputState::Hide(Key)`는 그 프레임의 눌림, 누른 순간, 뗀 순간을 모두 지운다. 디버거는 자기가 누름을 받은 키를 뗄 때까지 숨긴다. 켜기 전에 게임이 누름을 받은 키는 뗄 때까지 게임 것이다. 게임이 뗌을 놓치면 키가 눌린 채로 남기 때문이다.

UI가 입력을 가진 동안(`InputModeUiOnly`)에는 PlayerController에 입력이 오지 않으므로 디버거도 받지 않는다. UE와 같다. 그때는 명령을 쓴다.

항목이 받는 키가 본체의 키와 같으면 본체가 받는다. 다른 항목의 키와 같으면 자리가 앞선 항목이 받는다. 받지 못한 키는 항목을 만들 때 Warning을 남긴다. 항목끼리는 Shift, Ctrl, Alt가 다르면 다른 키다.

## 3.5 화면

위에서부터 다음 차례다.

1. 안내 줄: `Tap ['] to close or hold to select a new pawn (hold [Shift+'] to select the local player). Use [Num0]-[Num9] to toggle categories.`
2. 대상과 시각: `Debug actor: Guard#12   Time: 31.42s`. 네트워크 게임에서 대상의 권한(서버, 복제본)을 붙이는 것은 GD7에서 한다.
3. 항목 줄: `0:Navmesh 1:AI 2:BehaviorTree 3:EQS`. 켠 것은 초록, 끈 것은 회색, 숫자는 노랑이다. 열을 넘으면 줄이 늘고 지금 줄만 숫자를 보인다.
4. 켠 항목마다 `[CATEGORY: AI]`와 그 내용.

머리 줄에는 옅은 검은 바탕을 깐다. UE는 대상과 시각을 첫 줄의 오른쪽과 가운데에 놓는다. 창이 좁으면 겹치므로 둘째 줄에 둔다.

## 3.6 명령

| 명령 | 하는 일 | UE |
|---|---|---|
| `game.debugger.toggle` | 켜고 끄기 | `gdt.Toggle`, `EnableGDT` |
| `game.debugger.select [actor]` | 대상 바꾸기. 이름이 없으면 보고 있는 Pawn | — |
| `game.debugger.select_player` | 자기 Pawn을 대상으로 | `gdt.SelectLocalPlayer` |
| `game.debugger.category <name> [on\|off]` | 항목 켜고 끄기. 상태가 없으면 뒤집는다 | `gdt.ToggleCategory`, `gdt.EnableCategoryName` |
| `game.debugger.camera [on\|off]`, `game.debugger.ui [on\|off]` | 자유 카메라, 게임 UI([5장](05-CameraAndGameUi.ko.md)) | — |
| `game.debugger.list` | 항목의 이름, 자리, 상태를 적는다 | — |

명령은 첫 로컬 플레이어의 것이다. 한 프로세스에 게임이 둘이면 나중에 시작한 게임이 받는다([능력 11.1.2절](../Abilities/11-ToolsTests.ko.md)과 같다). Actor의 이름도 같은 규칙(`Hero#12`, `#12`, `Hero`)으로 읽는다. 그 코드를 World로 옮겨 함께 쓴다.

## 3.7 설정

`GameplayDebuggerSettings`(branch `Engine`, 섹션 `GameplayDebugger`)다.

| 칸 | 기본값 |
|---|---|
| `activationKey` | `Apostrophe` |
| `nextRowKey`, `previousRowKey` | `Add`, `Subtract` |
| `categoryKeys`(열 개) | `NumPadZero` … `NumPadNine` |
| `cameraKey`, `gameUiKey` | `Tab`, `Tilde`([5.5절](05-CameraAndGameUi.ko.md)) |
| `maxSelectDistance` | 25,000cm |
| `maxSelectAngle` | 45도 |
| `holdMilliseconds` | 200 |
| `enabledCategories`, `disabledCategories` | 빈 목록(사용자 설정) |

- 키는 이름으로 적는다(`ParseInputKey`). 모르는 이름이면 그 층을 얹지 않고 Warning이다. 같은 키를 두 곳에 적거나 `holdMilliseconds`가 0이어도 그렇다. 0이면 짧게 누를 수 없어 디버거를 끌 수 없다.
- 항목을 켜고 끄면 기본과 다른 것만 사용자 설정에 적고 저장한다. 설정 문맥이 없는 World(시험)는 적지 않는다.
- 저장은 두 프레임에 걸친다. 설정 문맥은 프레임의 시작에 값을 맞추고, 파일에는 맞춘 값만 쓰기 때문이다. World가 끝나면 설정 문맥을 그 자리에서 맞추고 남은 것을 바로 쓴다. 다음 World의 디버거가 이을 때 설정을 읽기 때문이다. 맞추지 못하면(문맥이 이미 맞추는 중) Warning이다.
- 적재되지 않은 모듈의 항목도 이름을 그대로 남긴다.
- 저장에 실패하면 Warning을 한 번 남기고 계속한다. 화면의 상태는 바뀐 대로다.

## 3.8 시험

- 짧게와 길게 누르기의 경계, 멈춘 World와 느린 World, Shift.
- 고르기: 거리와 각도의 경계, 빼는 것들, 같은 각도, 후보 없음.
- 켤 때마다 새로 고르는 대상, 후보가 없을 때, Shift.
- 대상 파괴, 플레이어 퇴장, PlayerController 재생성, World 끝, 맵 이동 뒤 켠 항목.
- 간격이 있는 항목, 대상을 바꾼 프레임.
- 숨긴 키를 게임이 못 봄, 켜기 전에 누르고 있던 키, 꺼진 동안의 숫자 키.
- 겹친 키의 Warning, 자리 겹침, 열을 넘는 항목.
- 명령마다 결과 글과 없는 이름.
- 설정 저장과 다시 읽기, 모르는 키 이름, 겹친 키, 0인 시간.
- 상한을 넘은 보고서, 할당 실패 뒤 되살아남.
- 켜지 않은 World는 항목 객체를 만들지 않음.
