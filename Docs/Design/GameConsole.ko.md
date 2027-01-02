# 게임 안 콘솔

기준일: 2027-01-02, 개정 9(에디터가 이 모듈을 싣는다). 구현은 Showcase 세션이 맡는다.

실행 중인 게임에서 키 하나(기본 F9)로 여닫는 창이다. 위에는 로그가 흐르고, 맨 아래 줄에 콘솔 명령과 CVar를 입력한다. 출시(Release) 구성으로 만드는 데모에서도 쓴다.

## 1. 지금 있는 것과 없는 것

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| 로그 목록, 거르기, 찾기, 복사, 입력 줄을 가진 부품 `OutputLog`가 있다. 의존은 UiCore, UiFramework, Localization이다 | `Engine/Source/Developer/ToolElements/Private/Logs/OutputLog.cpp`의 include | 새로 만들지 않는다. Release 게임은 Developer 모듈을 링크하지 않으므로 Runtime 모듈로 옮긴다 |
| 에디터에는 실행기 `ShellConsole`, 기록 `ConsoleHistory`, 출력 `ConsoleLogSink`가 있다 | `Engine/Source/Editor/EditorFramework/Private/Console` | 함께 옮겨 에디터와 게임이 같은 것을 쓴다 |
| 최근 로그를 쥐는 `RingLogSink`는 Core에 있다 | `Core/Diagnostics/RingLogSink.h` | 그대로 쓴다 |
| 출시 규칙이면 `ExecuteConsoleLine`과 `ConsoleInputPort::Execute`가 `Unsupported`다 | `ConsoleInput.cpp:1215`, `1242` | 타깃이 켜는 선택을 더한다(3장) |
| Release 빌드에서 `Cheat()` 변수와 명령은 이름과 함수까지 컴파일할 때 사라진다 | [CVar 13.1절](CVarSystem/13-CheatsNetwork.ko.md) | 실행 중에 되살릴 수 없다. 데모 명령은 치트가 아닌 일반 명령으로 등록한다(6장) |
| 게임 화면에는 전체 화면 canvas가 있고, 엔진 글꼴 셰이퍼를 `GameViewportUiSubsystem::TextShaper`가 준다 | `UiWorld/GameViewportUi.h`, `GameViewportUiSubsystem.h` | 여기에 창을 붙인다 |
| 입력 상태는 viewport 하나의 것이고 마지막에 쓴 쪽이 이긴다 | `GameViewportUi::SetInputState` | 콘솔이 상태를 저장했다 되돌리면, 열린 동안 게임이 바꾼 값을 잃는다. 덮는 층을 따로 둔다(4.2절) |
| `GameInputFilter`는 맞는 LocalPlayer나 layer가 없는 사건을 viewport에 묻지 않고 게임에 준다 | `GameInputFilter.cpp`의 `RouteEvents` | 막는 자리는 viewport가 아니라 플레이어를 고르기 전이다(4.2절) |
| 게임이 받은 누름은 반복과 놓음이 끝까지 게임에 간다 | `GameInputFilter::FollowOwner` | 누른 채 콘솔을 열면 게임이 계속 걷는다. 열 때 놓음을 만들어 넣는다(4.2절) |
| 데모의 화면 `SkyCarrierViewport`는 텍스트 입력 서비스를 붙이지 않는다 | `SandboxGameHud::AttachTextInput`과 견줌 | 데모에 붙인다. 없으면 한글이 조합되지 않는다(5장) |

## 2. 모듈

| 모듈 | 내용 | 의존 |
|---|---|---|
| `ConsoleUi`(Runtime, ClientOnly) | 옮긴 `ui::OutputLog`와 줄 목록, `ConsoleHistory`, `ConsoleLogSink`, 실행기 `ConsoleSession`(`ShellConsole`의 새 이름) | UiFramework, Config, Localization |
| `GameConsole`(Runtime, ClientOnly) | 게임 화면에 붙는 창, 여닫기, 키, 설정 | 공개: UiFramework, Config, Input. 비공개: ConsoleUi, InputActions, PlatformBase, UiWorld |

- Engine 모듈에는 넣지 않는다. `GameplayDebugger`처럼 쓰는 타깃만 의존한다. 서버 타깃에는 들어가지 않는다.
- UiFramework에 두지 않는 까닭: 실행기가 Config를 쓰는데 UiFramework는 Config를 모른다.
- 옮기는 커밋은 동작을 바꾸지 않는다. 모듈이 달라져 API 매크로, 로그 분류(`LogToolElements`, `LogEditorFramework` → `LogConsoleUi`), 문구 키와 그 표는 함께 바뀐다. `wip/assistant` 위에서 따로 만들고, 셋째 묶음에 넣기 전에 그 브랜치의 끝을 한 번 합친다. 이름 바꾸기와 기능 추가는 그다음 커밋이다.
- 옛 경로에 이어 주는 헤더를 남기지 않는다. 쓰는 곳은 EditorFramework, UiDemo, ToolElements 시험, EditorAgent 플러그인(`AssistantAskMenus.cpp`)이고 모두 고친다.
- **문구**: 원문 테이블은 코드가 있는 모듈을 따라 정해지므로 옮기는 커밋에서 `en/ConsoleUi.json5`가 생긴다. 손으로 만들지 않고 `RocksCommandlet text-sync --root=. --date=<그날>`로 만들어 같은 커밋에 넣고 `--check`로 확인한다. 옮기는 커밋은 옛 키를 그대로 두고, 키를 `ConsoleUi.OutputLog.*`로 바꾸는 것은 그다음 커밋이다(`OutputLog.cpp`의 14개, `OutputLog.h`의 `CommandHint`, `OutputLogTests.cpp`의 `CodeKeyTextId`).
- **검사 목록**: 옮기는 커밋이 `Programs/Rocks.Tooling.Checks`의 `PolicyChecks.Localization.cs`(`LocalizationUiModules`), `PolicyChecks.UiElementCasts.cs`(`UiElementCastRoots`), `PolicyChecks.UiRenderBoundary.cs`(두 목록)에 `ConsoleUi`를 더한다. 첫째를 빠뜨리면 policy가 실패하지만, 나머지 둘은 빠뜨려도 실패 없이 검사만 사라진다. GC4에서 `GameConsole`도 같은 목록에 더한다.
- **화면에 보일 문자열을 `StringView`나 `String`으로 받는 공개 헤더**: 콘솔 줄과 로그는 번역하지 않는 자료이므로 `LocalizationAllowList.json5`의 `ui`에 까닭과 함께 적는다. 고정 문구는 `Text`로 받는다.
- 상태 표시줄 입력 `ConsoleInput`은 에디터의 모양이라 EditorFramework에 남는다.

## 3. 출시 빌드에서 켜기

기본은 바꾸지 않는다: 출시 규칙의 문맥은 콘솔 입력을 받지 않는다([Config 5.2절](ConfigSystem.ko.md)). 타깃이 원하면 켠다.

```cpp
struct ConfigContextOptions {
    // 출시 규칙에서도 콘솔 입력을 받는다(UE ALLOW_CONSOLE_IN_SHIPPING). 치트는 열리지 않는다.
    bool allowConsoleInRelease = false;
};
```

- `HostSettingsOptions`에도 같은 칸을 두고 그대로 넘긴다. 실행 파일이 자기 코드에서 정한다. 전역 define과 명령줄 인자는 두지 않는다. 받은 사람이 인자로 켤 수 있으면 기본을 닫아 두는 뜻이 없다.
- 거짓이면 지금과 같다. 참이면 두 입구가 줄을 받는다. `ConsoleInputPort`는 문맥이 아니라 쓰기 통로를 보므로 값을 통로에도 복사한다.
- 켜도 `UsesReleaseRules()`는 참이다. 그래서 서버는 여전히 원격 콘솔 줄(`net.server.exec`)을 거절하고, 치트 집합과 hot reload도 없다.
- `DevelopmentOnly` 값은 보이지 않고 쓸 수 없다. 읽기 전용과 부팅 봉인도 지금 판정 그대로다.
- **치트 명령**: 지금 `Cheat()` 핸들 명령은 Release 빌드에서만 등록에서 빠지고, 출시 규칙만 켠 Debug에서는 등록된다. 입구가 닫혀 있어 드러나지 않았을 뿐이다. `RegisterHandles`와 `BindCommandTarget`이 출시 규칙에서도 건너뛰게 고친다. 동적 명령은 이미 그렇다.
- UE와 같은 구분이다. UE도 `ALLOW_CONSOLE_IN_SHIPPING`(`Build.h:214`)을 켜는 것과 치트를 여는 것이 따로다.

켜기 전에 타깃이 확인할 것이다.

- **네트워크 게임에서는 켜지 않는다.** 접속 중의 `Replicated()` 쓰기는 `ReplicatedOnClient`로 거부한다. 하지만 접속 전에 쓴 콘솔 값은 접속한 뒤에도 남는다. 서버 층이 이기는 설계지만, 서버 값을 보내는 코드가 아직 없다(CVar 13.2절). 그 전송이 생기면 이 항목을 다시 본다. 자기 프로세스에만 걸리는 `net.*`, `physics.*`, `navigation.draw*`도 열린다.
- **파일을 쓰는 명령이 열린다**: `trace.file`, `trace.snapshot`, `net.dump_state`, `audio.modulation.savemixprofile`.
- **스크립트 모듈을 넣고 빼는 명령이 열린다**: `sparks.modules.load`, `sparks.modules.unload`. 타깃의 외부 모듈 정책(`externalModules`)이 거른다. 데모는 외부 모듈을 쓰지 않는다.

함께 고칠 문서: ConfigSystem 층 테이블과 5.2절과 시험 절, CVarSystem 19장, GameNetworking 08b장(출시 서버가 줄을 거절하는 근거는 `UsesReleaseRules()`다), `ExecuteConsoleLine`의 주석.

## 4. 창

### 4.1 모양과 조작

- 화면 위쪽에 붙고 너비는 화면 전체, 높이는 처음에 화면의 45%다. 아래 테두리를 끌어 20%에서 100%까지 바꾼다. 놓으면 높이를 사용자 설정(`heightRatio`)에 적는다.
- viewport의 맨 위 canvas(`GameViewportUi::OverlayLayer()`)에 붙는다. HUD, 메뉴, 옵션창보다 위이고, `SetPlayerUiHidden`으로 게임 UI를 모두 숨겨도 콘솔은 보인다. 전체 화면 canvas는 그때 함께 숨으므로 쓰지 않는다. 바탕은 거의 불투명한 단색(96%)이다.
- 위 줄은 찾기와 Filters, 가운데는 로그, 맨 아래는 입력 줄이다. 제안 목록은 입력 줄 위로 열린다(`SuggestionTextBox`의 `MenuPlacement::Above`).

| 조작 | 동작 |
|---|---|
| F9 | 열고 닫는다. 누르고 있는 반복은 무시한다 |
| Enter | 줄을 실행하고 입력 줄을 비운다. 포커스는 남는다 |
| Esc | 제안이 열려 있으면 닫고, 글자가 있으면 지우고, 비었으면 콘솔을 닫는다 |
| ↑, ↓, Tab | 기록과 제안을 고른다(`SuggestionTextBox` 그대로) |
| Ctrl+C, Ctrl+A, 행 메뉴 | 고른 줄 복사, 모두 고르기, 화면 비우기 |
| 휠, 스크롤 막대 | 위로 올리면 끝 따라가기를 멈추고, 끝에 오면 다시 따라간다 |

- Enter를 콘솔이 따로 가로채지 않는다. 조합 중의 키는 편집 칸이 다룬다. 한국어 IME가 "확정, 이어서 Enter"로 보내면 마지막 음절까지 든 줄이 한 번 실행된다.
- Esc의 세 단계는 편집 칸이 처리하지 않고 올려 보낸 누름에서만 센다. `revertTextOnEscape`는 끈 채로 둔다.
- 닫을 때는 포커스를 먼저 비우고 숨긴다. 조합하던 글자는 확정되어 입력 줄에 남고 실행되지 않는다.
- 여는 키는 설정 `keys`다(UE `ConsoleKeys`처럼 여럿, 비었으면 F9). 이름은 입력 액션과 같다. 모르는 이름은 Warning 한 번을 남기고 뺀다. 남은 것이 없으면 키로는 열리지 않는다. 바꾼 설정은 다음 프레임부터 통한다. 글자를 내는 키(예: `` ` ``)로 열거나 닫으면, 그 키의 놓음이나 다음 누름이 오기 전의 글자만 버린다. 글자가 오지 않는 자판에서 다음 글자를 잃지 않게 한다.

- 로그를 눌렀다가 입력 줄로 돌아와도 적던 줄을 모두 고르지 않는다. 고르면 다음 글자가 줄을 지운다.

설정은 struct `GameConsoleSettings`이고 branch는 `Game`, 섹션은 `GameConsole`이다.

```json5
// <Project>/Config/Game.json5
{ "GameConsole": { "keys": ["F9", "Tilde"], "heightRatio": 0.45 } }
```

`Engine` branch에 두지 않는다. 그 파일은 전용 서버도 읽는데, 서버는 이 모듈을 링크하지 않아 모르는 섹션이 설정 오류가 된다([전용 서버](BuildTargets/03-Design/03.07-DedicatedServer.ko.md)). 다른 UI 모듈의 설정도 `Game`에 있다.

### 4.2 입력과 포커스

콘솔이 열린 동안 게임과 다른 화면은 키보드, 마우스, 손가락, 패드를 받지 않는다. 게임은 멈추지 않는다(UE와 같다).

콘솔만의 길을 만들지 않는다. `GameViewportUi`가 누구나 쓸 수 있는 덮는 입력 층을 갖고, 사건은 지금처럼 `GameInputFilter` → `GameViewportUi::RouteInput` → `InputAdapter`로 간다.

```cpp
// 게임 UI를 모두 숨겨도 보이는 맨 위 canvas다.
const SharedPtr<ui::AnchorCanvas>& OverlayLayer() const noexcept;
// layer가 viewport의 입력을 모두 받게 하고 focus에 키보드 포커스를 준다.
Result<void> BeginOverlayInput(const SharedPtr<ui::Element>& layer, const SharedPtr<ui::Element>& focus) noexcept;
void EndOverlayInput() noexcept;
bool HasOverlayInput() const noexcept;
// Begin이 성공한 뒤 처음 부르면 참이다. GameInputFilter가 놓음을 만들 때를 안다.
bool TakeOverlayInputBegan() noexcept;
```

`BeginOverlayInput`의 오류: viewport를 만들기 전이면 `NotReady`, 빈 값이거나 `layer`가 viewport 밖이거나 `focus`가 `layer` 밖이면 `InvalidArgument`, 이미 열려 있거나 UI의 포커스 알림 안이면 `Busy`. `EndOverlayInput`을 그 알림 안에서 부르면 다음 프레임의 시작에 닫는다. 포커스를 받지 못하면 층과 텍스트 입력의 주인을 되돌리고 그 오류를 준다. 이미 닫은 팝업, 취소한 누름, 풀린 capture는 되돌리지 않는다. 요소는 약한 참조로 쥔다. 열린 채 요소가 사라지거나 viewport에서 떨어지면 Warning을 남기고 스스로 닫는다. 게임이 영영 막히지 않게 한다.

**열려 있을 때**

- `RouteInput`은 플레이어를 찾기 전에 층을 본다. 그래서 플레이어가 없는 월드 전환 중에도, 짝이 없는 패드에도 통한다. 결과는 늘 `ToUi`다. 화면 라우터와 월드 위젯에는 묻지 않는다.
- 창 사건(포커스 상실 등)만 층에 준 뒤 게임에도 준다. 게임의 입력 상태가 비워져야 한다.
- 층은 화면 전체를 덮는다. 콘솔 아래의 빈 자리는 투명하고 누름만 받는다. 덮지 않은 자리의 누름은 아래의 게임 UI로 가므로, 화면을 덮는 것은 여는 쪽이 지킬 계약이다.
- 팝업(Filters 메뉴, 행 메뉴, 제안 목록)은 콘솔의 자식이 아니라 viewport의 뿌리에 붙는다. 그래서 포인터는 평소처럼 라우팅한다. 키와 글자는 포커스가 층이나 층이 연 팝업 안에 없으면 `focus`로 되돌린 다음 보낸다. 포커스는 사건을 보낸 뒤와 창 포커스를 되찾을 때에도 확인한다. 한글의 첫 자모는 키가 오기 전에 입력 서비스로 가기 때문이다.
- 층은 플레이어와 다른 UI 사용자 번호를 쓴다. 게임이 그 사이 화면을 열거나 `SetInputMode`를 불러도 콘솔은 포커스를 잃지 않고, 플레이어의 포커스는 게임이 정한 최신 값으로 남는다. 그래서 포커스를 기억했다 되돌리는 일은 하지 않는다.
- `ViewportInputState`는 건드리지 않는다. 게임이 바꾸면 값만 저장된다. 커서는 보이고 가두지 않는다. `CaptureNow`와 창 포커스를 되찾을 때의 영구 capture는 걸지 않는다.
- `BlocksGameInput`은 참, `IsCursorOverWorld`는 거짓이다. 화면 터치 조작도 이 값을 보고 놓음을 보낸다.
- 패드는 UI로 라우팅하지 않는다. 다만 상태는 기억해, 닫은 뒤 누른 채인 단추가 새 누름으로 보이지 않게 한다.

**열 때**(차례대로)

1. 텍스트 입력의 주인을 층의 사용자로 바꾼다(아래). 플레이어의 편집 칸에서 조합하던 글자는 확정된다. 팝업이 닫히며 포커스를 받는 칸도 IME를 켜지 못하게 가장 먼저 한다.
2. 떠 있던 팝업을 닫는다. 플레이어마다 UI가 기억한 키 누름, hover, 포인터, 수정 키를 지운다. 수정 키를 남기면 Shift를 누른 채 콘솔을 열었을 때, 닫은 뒤에도 플레이어의 UI는 Shift가 눌린 것으로 안다.
3. capture를 풀고 월드 위젯의 포인터를 놓는다.
4. `focus`에 포커스를 준다.
5. `GameInputFilter`가 다음 사건 묶음이나 `SyncPlayers`에서 층이 새로 열린 것을 보고, 게임이 가진 키, 마우스 단추, 손가락, 패드 단추의 놓음을 만들어 게임에 보내고 주인을 UI로 바꾼다. 나중에 오는 진짜 놓음은 게임에 가지 않는다. 패드의 축은 0이다.
6. `SyncPlayers`가 플레이어마다 PlayerController의 입력 액션을 비운다(`PlayerActionInput::Flush`, UE `UConsole::FlushPlayerInput`). 5번의 놓음은 사람이 뗀 것이 아니므로 Released, Tap처럼 뗄 때 발동하는 트리거가 나가면 안 된다. 진행 중이던 액션은 그 프레임에 Canceled나 Completed로 끝난다. 게임이 누르던 것이 없어도 비운다. `Flush`는 마지막 평가에서 눌려 있던 것만 다루므로, 여는 프레임에 누른 키는 그 프레임의 평가를 거친 뒤에야 비울 수 있다. 그래서 열려 있는 동안 프레임마다, 그사이 닫혔어도 놓음을 보낸 다음 프레임까지 비운다. 축에 묶은 Released는 UE처럼 축이 0이 될 때 발동한다.

**닫을 때**

- 층의 사용자가 가진 포커스, 누름, hover, 수정 키를 지우고 텍스트 입력의 주인을 없앤다. 플레이어의 편집 칸이 포커스를 갖고 있었으면 다시 입력을 받는다.
- 그때의 `ViewportInputState`대로 커서, 가둠, 상대 이동을 다시 건다. 영구 capture면 창 포커스를 되찾을 때와 같은 규칙(viewport 가운데 기준)으로 건다.
- 콘솔에서 누른 채인 키와 단추는 한 번 놓아야 다시 게임에 간다. 밀고 있던 패드 축은 다음 패드 사건부터 게임에 간다.
- 여는 것과 닫는 것이 같은 프레임이어도 게임이 누르던 것은 놓인다.
- 커서를 가두지 않는 게임은 열린 동안 움직인 만큼이 닫은 뒤 첫 마우스 이동에 한 번에 들어온다. 메뉴를 닫을 때와 같은 기존 동작이고 여기서 바꾸지 않는다.

**텍스트 입력의 주인.** IME를 받는 편집 칸은 창마다 하나다. 지금은 마지막에 포커스를 받은 칸이 사용자와 상관없이 가져간다. 그대로 두면 콘솔이 열린 동안 게임이 다른 편집 칸에 포커스를 주었을 때 IME를 빼앗기고, 닫은 뒤에는 포커스를 가진 게임의 편집 칸에서 IME가 꺼진 채로 남는다. 그래서 UiCore에 일반 기능으로 주인을 둔다([UiToolkit 19.2절](UiToolkit/19-WindowInputContract.ko.md)).

- 주인이 없으면 지금과 같다. 주인이 있으면 그 사용자의 포커스로만 텍스트 입력을 켤 수 있다.
- 주인이 바뀌면 포커스를 가진 요소에 `OnTextInputOwnerChanged`로 알린다. 잃는 쪽은 조합을 확정하고 놓고, 얻는 쪽은 다시 켠다.
- 편집 칸, 코드 편집기, 웹 화면이 이를 따른다.
- 편집 칸의 문맥 메뉴가 열려 있으면 포커스는 메뉴에 있어 칸이 알림을 받지 못한다. 그래서 메뉴에서 포커스가 돌아올 때 주인을 다시 본다.

패드로 콘솔을 조작하는 기능은 없다.

### 4.3 비용

- 호스트가 시작할 때 `RingLogSink`(최근 2000건)를 로그에 단다. 엔진 시작 때의 경고도 콘솔에서 보인다.
- 닫혀 있으면 창을 만들지 않는다. 처음 열 때 만들고, 그 뒤에는 `Collapsed`로 숨긴다. 그동안 다시 읽기 타이머의 콜백은 돌지 않는다(투명하게만 하면 계속 돈다). 열 때 `Refresh`를 한 번 부른다.
- 로그가 쏟아져도 0.2초마다 한 번만 읽고 최대 2000건이다. 1초에 5000줄이 나올 때의 프레임 시간을 재서 이 문서에 적는다. 한 번 읽을 때 1 ms를 넘으면 나누어 읽는 방법을 정한다.

### 4.4 글자 크기

로그 글꼴 Mono 9는 배율 1에서 12픽셀이다. `GameViewportDpiScale`은 1280x720에서 약 0.667이라 8픽셀이 되어 읽기 어렵다. 콘솔의 뿌리에 `ui::ScaleLayer`를 두고 배율을 max(1, 1 / viewport 배율)로 준다. 어느 크기에서도 12픽셀보다 작아지지 않는다. 뿌리에 붙는 팝업이 이 배율을 따르는지는 화면에서 확인한다.

## 5. API

```cpp
// 게임 창 하나의 콘솔이다. 호스트가 만들고 GameViewportUi보다 먼저 지운다. 스레드: 게임 lane.
class GameConsole {
public:
    explicit GameConsole(Allocator& allocator) noexcept;
    Result<void> Attach(GameViewportUi& viewport, const GameConsoleDesc& desc) noexcept;
    // 여는 키를 본다. 참인 사건은 빼고 넘겨야 하므로 거르기 전에 부른다.
    bool HandleKey(const input::InputEvent& event) noexcept;
    // 글자 크기와 높이를 지금 화면과 설정에 맞추고, 바꾼 높이를 저장한다. 프레임마다 부른다.
    void Update() noexcept;
    Result<void> Open() noexcept;
    void Close() noexcept;
    bool IsOpen() const noexcept;
};
```

- `Attach`의 오류: 설정 문맥이나 로그가 없으면 `InvalidArgument`, 콘솔 입력을 받지 않는 문맥이면 `Unsupported`(출시 빌드의 기본), viewport를 만들기 전이거나 셰이퍼가 없으면 `NotReady`(글자 없는 콘솔은 띄우지 않는다), 이미 붙었으면 `AlreadyExists`.
- `Update`가 있는 까닭: 사용자 설정은 쓴 값이 다음 `Sync`에 들어가므로, 파일은 그 뒤의 프레임에 써야 한다. viewport 배율이 바뀌거나 층이 스스로 닫힌 것도 여기서 맞춘다.
- `GameConsoleDesc`는 설정 문맥, `RingLogSink`, 셰이퍼, 클립보드 함수(`ui::Platform`), 기록을 둘 폴더다. 폴더가 비면 기록은 이번 실행에만 남는다.
- 실행은 `ConsoleSession`이 한다. 입력한 줄은 `Cmd: <줄>`로 로그에 남고, 거부한 까닭은 Warning으로 남는다.
- 호스트는 viewport의 Application에 텍스트 입력 서비스를 붙여 둔다(`ui::WindowTextInput`). 없으면 Warning을 남기고, 콘솔은 조합 없이 글자를 받는다.
- 화면 문구는 모두 `Loc(키, 영어 원문)`이고 `GameConsole`과 `ConsoleUi`에 둔다. Runtime 모듈의 문구는 쿠킹에 들어가지만 `Programs` 아래의 것은 들어가지 않는다. 그래서 데모의 `demo.*` 출력과 옵션창의 `Custom`은 영어로만 나온다.
- 콘솔 설정에 표시 이름이나 Category가 있는 필드를 두면 에디터 메타 테이블(`en/Meta`)도 바뀐다. 이 테이블은 그 HEAD로 지은 RocksStrata로만 만들 수 있으므로, 묶음의 대표와 Localization에 알리고 묶음에서 만든다.
- 에디터는 게임 안 콘솔을 띄우지 않지만 `GameConsole` 모듈은 싣는다(`RocksStrata.Build.cs`의 `DynamicModules`, `StrataModules.cpp`의 `StrataRuntimeModules`). 그래야 콘솔 설정이 에디터의 설정 화면에 나오고, 그 표시 문구가 `en/Meta`에 들어간다. 빠지면 `text-sync`가 오류로 멈춘다([Strata 40.14절](RocksStrata/40-PeerRequests.ko.md) 7항).

## 6. 데모의 명령

공중 항모 데모가 등록하는 일반 명령이다. 치트로 표시하지 않는다: 혼자 보는 데모이고, Release에서 치트는 사라지기 때문이다. 다른 게임에는 영향이 없다.

| 명령 | 동작 |
|---|---|
| `demo.help` | 아래 명령과 쓰는 법 |
| `demo.seek <초>` | 투어를 그 시각으로 옮기고 화면을 자른다. 실행 중에 옮기는 함수를 `ShowcaseTourCamera`에 더한다 |
| `demo.pause` | `World::SetPaused`로 멈추거나 잇는다. 명령은 월드가 멈춰도 실행된다 |
| `demo.speed <배율>` | `World::SetTimeDilation`(0.1–4). 실제로 적용된 배율을 출력한다 |
| `demo.option <이름>=<값>` | 옵션창의 값 하나를 바꾼다. 창과 같은 길(`Select`)을 거친다. 인자 전체를 한 덩어리로 받으므로 이름에 공백이 있어도 된다 |

프레임 통계와 렌더 옵션은 이미 있는 CVar를 쓴다. 이름 영역 `demo`를 먼저 등록한다(`RegisterConsoleRegion`).

- `demo.seek`로 옮기는 것은 투어의 시각이다. 파티클과 구름처럼 자기 시간을 쌓는 것은 따라오지 않는다.
- 빠르기를 4로 하고 30 fps 아래로 내려가면 물리가 게임 시간보다 느려진다(고정 스텝의 상한).
- 멈춘 동안 재질의 시간, 구름, 물, 소리가 함께 멈추는지는 화면에서 확인한다.

**옵션창과 콘솔이 같은 값을 바꿀 때.** 둘 다 콘솔 층에 쓰고 태그만 다르다. 나중에 쓴 것이 이긴다. 옵션창은 적용할 때 자기 태그의 값을 모두 지우고 고른 줄을 처음부터 다시 쓴다. 지금대로면 콘솔에서 바꾼 뒤 옵션창에서 다른 줄을 적용해도 콘솔의 값이 덮인다. 그래서 변수마다 다음과 같이 정한다.

1. 옵션창은 자기 값을 지우기 **전에**, 지금 이기는 값이 콘솔 층의 다른 태그에서 온 변수를 모은다. 지금의 `ConfigContext::GetSources`는 설정 struct의 필드만 답하고 CVar는 답하지 않는다. CVar의 출처 스택(층과 태그)을 주는 `GetConsoleSettingSources(ConsoleSettingId, out)`를 GC2에서 더한다. 자료는 `cvar.explain`이 쓰는 것과 같다. 아직 Sync하지 않은 콘솔 줄은 스택에 없으므로, 같은 프레임에 콘솔 줄 다음에 적용한 옵션창의 값이 이긴다.
2. 다시 쓸 때 그 변수만 건너뛴다. 같은 줄의 나머지 변수는 그대로 쓴다. 품질 묶음은 한 줄이 변수 스무 개 남짓을 정하므로, 줄째로 건너뛰면 콘솔이 건드리지 않은 값까지 시작할 때로 돌아간다.
3. 사용자가 이번에 새로 고른 줄의 변수는 건너뛰지 않는다. 옵션창의 값이 이긴다.
4. 이 일은 적용(`Commit`) 안에서 한다. 옵션창이 열린 채 콘솔로 바꾼 값과, 창을 열지 않고 부른 `demo.option`에도 똑같이 걸린다.

`Custom`은 표시일 뿐이다. 콘솔이 바꾼 변수가 있는 줄에 보이고, 옵션창이 기억하는 선택은 그대로 둔다. 품질 묶음의 변수를 옵션창의 다른 줄이 덮은 것은 `Custom`이 아니다.

옵션창의 기본값 되돌리기는 옵션창이 쓴 값만 지운다. 콘솔에서 바꾼 값은 남고 그 줄은 `Custom`으로 보인다. 콘솔의 값은 모두 태그 하나에 들어 있어, 함께 지우면 옵션과 상관없는 콘솔 값까지 사라지기 때문이다.

## 7. 시험

- Config: 출시 규칙에서 기본은 `Unsupported`, 켜면 일반 변수와 명령을 받음, `DevelopmentOnly`는 켜도 보이지 않음, 치트 명령은 `Unknown`이고 자동 완성과 `cvar.find`와 `cvar.explain`에도 없음, `ConsoleInputPort`도 모두 같음, 접속 중인 클라이언트의 `Replicated()` 쓰기 거부, 켠 서버가 원격 줄을 거절함, hot reload는 켜도 `Unsupported`.
- `GetConsoleSettingSources`: 기본값뿐이면 빈 목록, 층과 태그가 다른 값이 약한 것부터 나옴, `Unset` 뒤에 빠짐, 무효 id와 다른 스레드의 오류, 출시 규칙에서 숨은 변수는 답하지 않음.
- 입력: 열린 동안 키, 마우스, 손가락, 패드가 게임과 화면 라우터에 가지 않음, 플레이어가 없을 때 열고 닫기, 짝이 없는 패드, W를 누른 채 열면 놓음이 바로 가고 진짜 놓음은 가지 않음, 그때 Released와 Tap 액션이 발동하지 않음(여는 프레임에 누른 키, 열자마자 닫기, 다음 프레임에 닫기도 같음), 미룬 닫기의 처리기가 플레이어를 지워도 안전함, 화면 단추와 키보드가 같은 키를 누른 채 열면 놓음이 한 번만 감, 열린 동안 게임이 화면을 열거나 입력 모드를 바꿔도 입력 줄이 포커스를 지키고 닫은 뒤 새 모드가 적용됨, 영구 capture, 창 포커스 상실과 되찾음, 게임 UI를 숨긴 동안에도 보임, 게임의 편집 칸이 조합하던 글자는 열 때 확정됨, 열린 동안 포커스를 받은 게임의 편집 칸이 IME를 가져가지 못하고 닫은 뒤에 켜짐, Shift를 누른 채 열고 콘솔에서 놓으면 닫은 뒤 플레이어의 UI에 Shift가 남지 않음, 팝업 안의 키, 층이 열린 채 사라지면 게임 입력이 풀림.
- 창: F9 반복, Esc 세 단계, 글자를 내는 키로 열고 닫을 때(글자가 오는 자판과 오지 않는 자판), [조합 중, 확정, Enter]에서 마지막 음절이 든 줄이 한 번만 실행됨, 조합 중에 닫기, Filters 메뉴와 제안 목록을 마우스로 고르기, 높이 저장, 셰이퍼 없음, 붙은 채 viewport가 떨어짐.
- 옮긴 부품의 기존 시험은 새 모듈에서 그대로 통과한다.
- 검사 목록: `ConsoleUi`에 일부러 어긋난 줄을 하나씩 넣어 세 검사가 모두 잡는지 한 번 본 뒤 지운다. 목록에서 빠진 것이 조용히 지나가지 않게 한다.
- 데모의 옵션창과 콘솔:
  - Low를 고르고 콘솔에서 `render.ssr.quality` 하나를 바꾼 뒤 다른 줄을 적용: 바꾼 값과 Low의 나머지가 모두 남음.
  - 옵션창이 열린 채 콘솔에서 바꾸고 적용: 콘솔의 값이 남음. 바꾼 그 줄을 다시 고르면 옵션창의 값이 이김.
  - 창을 열지 않고 콘솔 값을 바꾼 뒤 `demo.option`으로 다른 줄을 적용: 콘솔의 값이 남음.
  - 콘솔 없이 품질 묶음을 고르고 줄 하나를 바꿈: 묶음이 `Custom`으로 보이지 않음.
  - 기본값 되돌리기: 옵션창의 값만 사라지고 콘솔의 값은 남음.
- 화면: 데모를 띄워 캡처로 본다. 글자가 나오는지, 로그 색, 제안 목록과 메뉴의 크기, 1280x720과 1920x1080에서 45% 높이에 보이는 줄 수. Release로도 한 번 본다.

## 8. 단계

| 단계 | 내용 |
|---|---|
| GC1 | 부품을 `ConsoleUi`로 옮김(동작 변경 없음, 검사 목록과 문구 테이블 포함), 에디터가 새 자리를 씀. 다음 커밋에서 이름(`ConsoleSession`)과 문구 키를 바꿈. **코드 끝(2027-01-01, `feature/console-ui`), 빌드와 시험은 아직 돌리지 않음** |
| GC2 | `allowConsoleInRelease`, 출시 규칙의 치트 명령 등록 고침, `GetConsoleSettingSources`, 3장의 문서 개정. **코드 끝(2027-01-01, `feature/console-ui`), 빌드와 시험은 아직 돌리지 않음** |
| GC3 | `GameViewportUi`와 `GameInputFilter`의 덮는 입력 층, UiCore의 텍스트 입력 주인(UI가 코드 리뷰). **코드와 시험 작성 끝(2027-01-01, `feature/console-ui`), 빌드와 시험은 아직 돌리지 않음** |
| GC4 | `GameConsole` 창, 키, 설정, 기록. **코드와 시험 작성 끝(2027-01-01, `feature/console-ui`), 빌드와 시험은 아직 돌리지 않음** |
| GC5 | 데모 연결(텍스트 입력 서비스 포함)과 명령, 옵션창의 `Custom`, 화면 확인, 비용 재기 |

GC1에서 정한 것:

- 옮긴 타입의 네임스페이스는 모두 `rocks::ui`다(에디터의 `rocks::editor`에서 나왔다).
- `ConsoleSession`은 Tryout을 모른다. 지금 줄을 받을 설정 문맥은 생성자의 `ActiveSettings` delegate가 주고, 비었거나 null이면 만들 때 받은 문맥이 받는다.
- 시험이 함께 쓰는 설정 문맥은 `ConsoleUi/Tests/ConsoleTestScene.h`에 있고 `ConsoleInput` 시험은 EditorFramework의 `ConsoleInputTests.cpp`로 나뉘었다.
- 검사 목록 셋은 일부러 어긋난 줄을 넣어 모두 잡는 것을 확인하고 지웠다.

GC2에서 정한 것:

- 콘솔 입력을 받는 문맥인지 묻는 `ConfigContext::AcceptsConsoleInput()`을 더했다. 콘솔 화면이 입력 줄을 보이기 전에 본다.
- `GetConsoleSettingSources`는 CVar뿐 아니라 설정 struct 필드의 콘솔 이름에도 답한다. 무효 id는 `InvalidArgument`, 출시 규칙에서 숨긴 변수는 `NotFound`다.
- 서버가 원격 줄을 거절하는 시험은 `NetGameServerCommand_AReleaseServerRefusesLinesEvenWithItsConsoleOn`이다.

## 9. UE와 다른 점

- UE의 게임 콘솔(`UConsole`)은 한 줄에서 시작해 전체로 커지고 거르기와 찾기가 없다. 여기서는 UE 에디터의 Output Log(`SOutputLog`) 모양을 게임에 띄운다(사용자 요청 2026-12-31: 로그를 보고 아래에서 입력).
- 여는 키의 기본이 `` ` ``가 아니라 F9다(사용자 요청).
- 게임 입력을 막는 층을 viewport가 갖는다. UE는 콘솔이 키를 먼저 가로챈다.

## 10. 개정

- 개정 9(2027-01-02): 에디터가 싣는 모듈 목록에 `GameConsole`을 더했다. GC4가 리플렉션 타입 `GameConsoleSettings`를 만들면서 이 목록을 빠뜨려, 합친 뒤의 `text-sync`가 그 타입을 찾지 못하고 멈췄다.
- 개정 8(2027-01-01): 열 때 입력 액션을 비운다(Game Play 리뷰). 만든 놓음을 평가기가 사람이 뗀 것으로 보아 Released와 Tap이 발동했다. `Flush`가 액션에 단 트리거의 상태를 남기던 것도 고쳤다([InputActions 4.3절](InputActions/04-Evaluation.ko.md)).
- 개정 7(2027-01-01): GC4의 구현에서 정한 것. 설정을 CVar 대신 `Game` branch의 struct로 두었다. 키의 목록은 CVar로 적을 수 없고, `Engine` branch에 두면 전용 서버가 읽지 못한다. 프레임마다 부르는 `Update`를 더했다.
- 개정 6(2027-01-01): GC3의 상세 설계. 개정 5대로면 게임 UI를 숨길 때 콘솔도 숨고, IME를 게임의 편집 칸에 빼앗기거나 닫은 뒤 꺼진 채 남았다. 맨 위 canvas와 텍스트 입력의 주인을 더했다. 수정 키, 창 사건, 패드의 처리를 정했다.
- 개정 5(2027-01-01): 개정 4의 틀린 사실을 바로잡았다. `GetSources`로는 CVar의 출처를 알 수 없어 새 API를 GC2에 더했다.
- 개정 4(2027-01-01): 옵션창과 콘솔의 우선순위를 줄이 아니라 변수마다 정했다(Game Play 리뷰). 줄째로 건너뛰면 품질 묶음의 나머지 값이 되돌아가고, 창을 열 때만 다시 읽으면 콘솔 값이 덮이는 경우가 남았다.
- 개정 3(2027-01-01): Localization 리뷰 반영. 문구 테이블을 만드는 방법과 키를 바꾸는 커밋, 새 모듈을 더할 검사 목록, 번역할 문구를 둘 모듈을 정했다.
- 개정 2(2026-12-31): 리뷰 반영. 입력을 막는 자리를 플레이어 고르기 앞으로 옮기고 UI 사용자를 따로 두었다. 열 때 놓음을 만들어 보낸다. 한글 조합과 글자를 내는 키의 규칙을 고쳤다. 출시 규칙의 Debug에서 치트 명령이 등록되던 것을 고치기로 했다. "서버 값을 바꾸는 길이 생기지 않는다"는 틀린 문장을 바로잡았다. 옵션창과의 우선순위, 글자 크기를 정했다.
- 개정 1(2026-12-31): 설계.
