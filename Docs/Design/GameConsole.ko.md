# 게임 안 콘솔

기준일: 2026-12-31, 개정 1(설계, 교차 검증 전). 구현은 Showcase 세션이 맡는다.

실행 중인 게임에서 키 하나(기본 F9)로 여닫는 창이다. 위에는 로그가 흐르고, 맨 아래 줄에 콘솔 명령과 CVar를 입력한다. 출시(Release) 구성으로 만드는 데모에서도 쓴다.

## 1. 지금 있는 것과 없는 것

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| 로그 목록, 거르기, 찾기, 복사, 입력 줄을 가진 부품 `OutputLog`가 있다. 의존은 UiCore와 UiFramework뿐이다 | `Engine/Source/Developer/ToolElements/Private/Logs/OutputLog.cpp`의 include | 새로 만들지 않는다. Release 게임은 Developer 모듈을 링크하지 않으므로 Runtime 모듈로 옮긴다 |
| 에디터에는 실행기 `ShellConsole`, 기록 `ConsoleHistory`, 출력 `ConsoleLogSink`가 있다 | `Engine/Source/Editor/EditorFramework/Private/Console` | 함께 옮겨 에디터와 게임이 같은 것을 쓴다 |
| 최근 로그를 쥐는 `RingLogSink`는 Core에 있다 | `Core/Diagnostics/RingLogSink.h` | 그대로 쓴다 |
| 출시 규칙이면 `ExecuteConsoleLine`과 `ConsoleInputPort::Execute`가 `Unsupported`다 | `ConsoleInput.cpp:1215`, `1242` | 타깃이 켜는 선택을 더한다(3장) |
| Release 빌드에서 `Cheat()` 변수와 명령은 이름과 함수까지 컴파일할 때 사라진다 | [CVar 13.1절](CVarSystem/13-CheatsNetwork.ko.md) | 실행 중에 되살릴 수 없다. 데모 명령은 치트가 아닌 일반 명령으로 등록한다(6장) |
| 게임 화면에는 전체 화면 canvas가 있고, 엔진 글꼴 셰이퍼를 `GameViewportUiSubsystem::TextShaper`가 준다 | `UiWorld/GameViewportUi.h`, `GameViewportUiSubsystem.h` | 여기에 창을 붙인다 |
| 입력 상태는 viewport 하나의 것이고 마지막에 쓴 쪽이 이긴다 | `GameViewportUi::SetInputState` | 콘솔이 상태를 저장했다 되돌리면, 열린 동안 게임이 바꾼 값을 잃는다. 덮는 층을 따로 둔다(4.2절) |

## 2. 모듈

| 모듈 | 내용 | 의존 |
|---|---|---|
| `ConsoleUi`(Runtime, ClientOnly) | 옮긴 `ui::OutputLog`와 줄 목록, `ConsoleHistory`, `ConsoleLogSink`, 실행기 `ConsoleSession`(`ShellConsole`의 새 이름) | UiFramework, Config |
| `GameConsole`(Runtime, ClientOnly) | 게임 화면에 붙는 창, 여닫기, 키, 설정 | ConsoleUi, UiWorld, Input |

- Engine 모듈에는 넣지 않는다. `GameplayDebugger`처럼 쓰는 타깃만 의존한다. 서버 타깃에는 들어가지 않는다.
- 옮기는 커밋은 내용을 바꾸지 않는다. `wip/assistant` 위에서 따로 만든다(EditorFramework를 고치는 다른 작업과 부딪치지 않게). 이름 바꾸기와 기능 추가는 그다음 커밋이다.
- 옛 경로에 이어 주는 헤더를 남기지 않는다. 쓰는 곳은 EditorFramework, UiDemo, ToolElements 시험뿐이라 모두 고친다.
- 상태 표시줄 입력 `ConsoleInput`은 에디터의 모양이라 EditorFramework에 남는다.

## 3. 출시 빌드에서 켜기

기본은 바꾸지 않는다: 출시 규칙의 문맥은 콘솔 입력을 받지 않는다([Config 5.2절](ConfigSystem.ko.md)). 타깃이 원하면 켠다.

```cpp
struct ConfigContextOptions {
    // 출시 규칙에서도 콘솔 입력을 받는다(UE ALLOW_CONSOLE_IN_SHIPPING). 치트는 열리지 않는다.
    bool allowConsoleInRelease = false;
};
```

- `HostSettingsOptions`에도 같은 칸을 두고 그대로 넘긴다. 실행 파일이 자기 코드에서 정한다. 전역 define과 명령줄 인자는 두지 않는다. 전달받은 사람이 인자로 켤 수 있으면 기본을 지키는 뜻이 없다.
- 거짓이면 지금과 같다. 참이면 두 입구가 줄을 받는다. 숨김, 읽기 전용, 부팅 봉인, 치트, 복제 판정은 그대로 지난다. `DevelopmentOnly` 값은 여전히 보이지 않고 쓸 수 없다.
- 네트워크: 클라이언트의 `Replicated()` 변수 쓰기는 지금처럼 `ReplicatedOnClient`로 거부한다(CVar 13.2절). 콘솔을 켜도 서버가 정한 값을 바꾸는 길은 생기지 않는다.
- UE와 같은 구분이다. UE도 `ALLOW_CONSOLE_IN_SHIPPING`(`Build.h:214`)을 켜는 것과 치트를 여는 것이 따로다.
- 켠 실행 파일에서는 파일을 쓰는 명령(`trace.file`, `audio.capture`)도 부를 수 있다. 그래서 기본은 꺼짐이고 타깃마다 정한다.

## 4. 창

### 4.1 모양과 조작

- 화면 위쪽에 붙고 너비는 화면 전체, 높이는 처음에 화면의 45%다. 아래 테두리를 끌어 20%에서 100%까지 바꾼다. 높이는 사용자 설정에 남는다.
- 전체 화면 canvas에서 HUD, 메뉴, 옵션창보다 위에 놓인다. 바탕은 거의 불투명한 단색이다.
- 위 줄은 찾기와 Filters, 가운데는 로그, 맨 아래는 입력 줄이다. 제안 목록은 입력 줄 위로 열린다(`SuggestionTextBox`의 `MenuPlacement::Above`).

| 조작 | 동작 |
|---|---|
| F9 | 열고 닫는다. 누르고 있는 반복은 무시한다 |
| Enter | 줄을 실행하고 입력 줄을 비운다. 포커스는 남는다 |
| Esc | 제안이 열려 있으면 닫고, 글자가 있으면 지우고, 비었으면 콘솔을 닫는다 |
| ↑, ↓, Tab | 기록과 제안을 고른다(`SuggestionTextBox` 그대로) |
| Ctrl+C, Ctrl+A, 행 메뉴 | 고른 줄 복사, 모두 고르기, 화면 비우기 |
| 휠, 스크롤 막대 | 위로 올리면 끝 따라가기를 멈추고, 끝에 오면 다시 따라간다 |

- 한글 조합 중에는 Enter와 Esc가 IME의 것이다. F9는 조합을 확정한 뒤 닫는다.
- 여는 키는 `game_console.keys`다(UE `ConsoleKeys`처럼 여럿, 기본 `["F9"]`). 모르는 이름은 Warning 한 번을 남기고 뺀다. 남은 것이 없으면 키로는 열리지 않는다. 글자를 내는 키(예: `` ` ``)로 열거나 닫으면 뒤따르는 글자 하나를 입력 줄에 넣지 않는다.

### 4.2 입력과 포커스

콘솔이 열린 동안 게임은 키보드, 마우스, 패드를 받지 않는다. 다른 화면도 받지 않는다.

- `GameViewportUi`에 덮는 입력 층을 더한다: `BeginOverlayInput(element)`와 `EndOverlayInput()`. 층이 있는 동안 사건은 그 element 안으로만 가고, 화면 라우터와 게임에는 가지 않는다. 커서는 보이고 capture는 풀린다.
- 층은 `ViewportInputState`를 건드리지 않는다. 열린 동안 게임이 `SetInputMode`를 부르면 값만 바뀌고, 닫을 때 그 최신 값대로 커서, 가둠, 상대 이동을 다시 건다.
- 열기 전의 포커스를 약하게 기억했다가 닫을 때 돌려준다. 그 요소가 사라졌으면 viewport에 준다.
- 열 때 눌려 있던 키와 단추는 게임에 놓음으로 알린다. 콘솔에서 누른 키의 놓음은 닫힌 뒤에도 게임에 가지 않는다(`GameInputFilter`의 누름 주인 규칙).
- 패드로 노는 중에 열면 게임에는 축 0과 모든 단추 놓음을 준다. 패드로 콘솔을 조작하는 기능은 없다. 닫을 때까지 누르고 있던 패드 단추는 한 번 놓아야 다시 게임에 간다.
- 창이 포커스를 잃었다 되찾으면 입력 줄이 다시 포커스를 받는다. 이때 게임이 capture를 걸지 않는다.
- 게임은 멈추지 않는다(UE와 같다).

### 4.3 비용

- 호스트가 시작할 때 `RingLogSink`(최근 2000건)를 로그에 단다. 엔진 시작 때의 경고도 콘솔에서 보인다.
- 닫혀 있으면 창을 만들지 않는다. 처음 열 때 만들고, 그 뒤에는 숨긴다. 숨긴 동안 다시 읽기 타이머는 돌지 않고, 열 때 한 번 읽는다.
- 로그가 쏟아져도 0.2초마다 한 번만 읽고 최대 2000건이다. 1초에 5000줄이 나올 때의 프레임 시간을 재서 이 문서에 적는다. 한 번 읽을 때 1 ms를 넘으면 나누어 읽는 방법을 정한다.

## 5. API

```cpp
// 게임 창 하나의 콘솔이다. 호스트가 만들고 GameViewportUi보다 먼저 지운다. 스레드: 게임 lane.
class GameConsole {
public:
    // 오류: 글꼴 셰이퍼가 없으면 NotReady(글자 없는 콘솔은 띄우지 않는다).
    Result<void> Attach(GameViewportUi& viewport, const GameConsoleDesc& desc) noexcept;
    // 여는 키를 본다. 그 사건은 events에서 빼고 넘겨야 하므로 거르기 전에 부른다.
    bool HandleKey(const input::InputEvent& event) noexcept;
    Result<void> Open() noexcept;
    void Close() noexcept;
    bool IsOpen() const noexcept;
};
```

- `GameConsoleDesc`는 설정 문맥, `RingLogSink`, 셰이퍼, 기록을 둘 폴더다. 폴더가 비면 기록은 이번 실행에만 남는다.
- 실행은 `ConsoleSession`이 한다. 입력한 줄은 `Cmd: <줄>`로 로그에 남고, 거부한 까닭은 Warning으로 남는다.
- 화면 문구는 모두 `Loc(키, 영어 원문)`이다.

## 6. 데모의 명령

공중 항모 데모가 등록하는 일반 명령이다. 치트로 표시하지 않는다: 혼자 보는 데모이고, Release에서 치트는 사라지기 때문이다. 다른 게임에는 영향이 없다.

| 명령 | 동작 |
|---|---|
| `demo.help` | 아래 명령과 쓰는 법 |
| `demo.seek <초>` | 투어를 그 시각으로 옮긴다. 화면을 자른다 |
| `demo.pause` | 투어와 월드의 시간을 멈추거나 잇는다 |
| `demo.speed <배율>` | 월드 시간의 빠르기(0.1–4) |
| `demo.option <이름>=<값>` | 옵션창의 값 하나를 바꾼다 |

프레임 통계와 렌더 옵션은 이미 있는 CVar를 쓴다.

## 7. 시험

- Config: 출시 규칙에서 기본은 `Unsupported`, 켜면 일반 변수와 명령을 받음, `DevelopmentOnly`와 치트는 켜도 보이지 않음, `ConsoleInputPort`도 같음, 클라이언트의 `Replicated()` 쓰기 거부.
- 입력: 열린 동안 키, 마우스, 패드가 게임과 화면 라우터에 가지 않음, 누른 채 열고 닫을 때의 놓음, 열린 동안 바꾼 입력 모드가 닫은 뒤 적용됨, 포커스 되돌리기(요소가 사라진 경우 포함), 창 포커스 상실.
- 창: F9 반복, Esc 세 단계, 글자를 내는 키로 열 때 글자가 들어가지 않음, 한글 조합 중 Enter, 높이 저장, 셰이퍼 없음, 붙은 채 viewport가 떨어짐.
- 옮긴 부품의 기존 시험은 새 모듈에서 그대로 통과한다.
- 화면: 데모를 띄워 캡처로 본다. 글자가 나오는지, 로그 색, 제안 목록, 1280x720과 1920x1080의 크기. Release로도 한 번 본다.

## 8. 단계

| 단계 | 내용 |
|---|---|
| GC1 | 부품을 `ConsoleUi`로 옮김(내용 변경 없음), 에디터가 새 자리를 씀 |
| GC2 | `allowConsoleInRelease`, Config 문서 개정 |
| GC3 | `GameViewportUi`의 덮는 입력 층 |
| GC4 | `GameConsole` 창, 키, 설정, 기록 |
| GC5 | 데모 연결과 명령, 화면 확인, 비용 재기 |

## 9. UE와 다른 점

- UE의 게임 콘솔(`UConsole`)은 한 줄에서 시작해 전체로 커지고 거르기와 찾기가 없다. 여기서는 UE 에디터의 Output Log(`SOutputLog`) 모양을 게임에 띄운다(사용자 요청 2026-12-31: 로그를 보고 아래에서 입력).
- 여는 키의 기본이 `` ` ``가 아니라 F9다(사용자 요청).
- 게임 입력을 막는 층을 viewport가 갖는다. UE는 콘솔이 키를 먼저 가로챈다.

## 10. 개정

- 개정 1(2026-12-31): 설계.
