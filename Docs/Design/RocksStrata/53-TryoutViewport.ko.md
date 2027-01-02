# Rocks Strata — 53. Tryout 게임 화면(ST10e 상세 설계)

개정 16(2027-01-03 — 조종을 놓은 동안에도 월드 공간 위젯을 그림, 53.5a절). 개정 15(2027-01-02 — 월드 공간 위젯을 그림, 53.5a절). 개정 14(2026-12-31 — 게임 화면을 밖에 보임, 53.3절). 개정 13(2026-12-30 — 게임 글꼴 설정을 따름, 53.5a절). 개정 12(2026-12-28 — 플레이어가 보는 시점을 게임에 줌, 53.4절). 개정 11(2026-12-28 — 게임 입력란의 IME, 53.5절 5). 개정 10(2026-12-27 — 스크립트가 멈춘 동안의 마우스와 커서, 53.5절 12). 개정 9(2026-12-27 — ST10e4c 구현 반영, 53.5d절). 개정 8(2026-12-27 — ST10e4b 구현 반영, 53.5c절). 개정 7(2026-12-26 — ST10e4a 구현 반영, 53.5b절). 개정 6(2026-12-26 — ST10e3 리뷰 반영, 53.5a절). 개정 5(2026-12-26 — ST10e3 게임 UI 구현 반영, 53.5a절). 개정 4(2026-12-26 — ST10e2 리뷰 반영). 개정 3(2026-12-26 — ST10e2 입력 구현 반영, 53.5절). 개정 2(2026-12-26 — ST10e1 구현 반영, 53.4절). 개정 1(2026-12-26 — 설계). [35장](35-Tryout.ko.md)의 Tryout은 지금까지 화면 없이 돌았다. 이 장은 Tryout 동안 레벨 viewport에 게임 화면을 보이고 게임 입력을 주는 방법을 정한다.

## 53. Tryout 게임 화면

### 53.1 확인한 사실

UE 5.8(`Engine/Source/` 아래):

| 사실 | 근거 |
|---|---|
| 기본 Play는 지금 레벨 viewport 안에서 돈다. viewport 클라이언트를 게임 것으로 바꾸고, 편집 것은 끝날 때까지 쥐고 있다가 되돌린다 | `Editor/LevelEditor/Private/SLevelViewport.cpp` 4941–5021행 `StartPlayInEditorSession`, 5175–5262행 `EndPlayInEditorSession` |
| 시작할 때 키보드 초점을 비우고, 편집 viewport의 Realtime을 끈다 | 같은 파일 4985행, 5000행 |
| 편집 카메라를 적어 두었다가 끝날 때 되돌린다 | 같은 파일 4949행, `Editor/UnrealEd/Private/LevelEditorViewport.cpp` 2770–2792행 |
| `GameGetsMouseControl`이 꺼져 있으면(기본) 시작해도 초점과 마우스는 에디터에 남는다. 켜져 있으면 게임 viewport에 초점을 준다 | `Editor/UnrealEd/Private/PlayLevel.cpp` 1716–1725행 |
| Play 중 viewport가 받은 키는 PlayWorld 명령에 먼저 주고, 나머지도 처리한 것으로 본다(에디터 전용 요소로 올라가지 않는다) | `SLevelViewport.cpp` 795–818행 |
| Shift+F1은 키보드 초점을 비우고 입력 상태를 처음으로 돌린 뒤 툴바에 초점을 준다 | `Editor/UnrealEd/Private/Kismet2/DebuggerCommands.cpp` 361행, 1715–1728행 |
| 마우스 안내 글은 잡고 있으면 "Shift+F1 for Mouse Cursor", 아니면 "Click for Mouse Control"이다. 플레이어가 커서를 보이면 숨는다 | `SLevelViewport.cpp` 5023–5074행 |
| 시작과 끝에 테두리가 1.5초 동안 사라지며 바뀜을 알린다 | 같은 파일 2161–2229행, 5008–5011행, 5242–5245행 |
| 에디터에서는 마우스로 초점을 얻었을 때만 계속 잡기를 다시 건다 | `Runtime/Engine/Private/Slate/SceneViewport.cpp` 1418–1440행 |

Rocks에서 확인한 사실:

- 셸의 렌더 장면 연결(37.13절)은 World마다 packet을 따로 만든다. 편집 World와 미리보기 World가 이미 연결 하나를 나눠 쓴다. Tryout World도 `RenderSceneEngineSubsystem`에 그 연결이 있으면 같은 길로 등록된다.
- World가 연결을 찾는 때는 `RenderSceneSubsystem::Initialize`다. 기본 맵은 `EngineClient::OnEngineReady`에서 열리므로 그 전에 붙여야 한다(SP-RN7).
- 게임 입력의 끝은 LocalPlayer가 가리키는 `input::InputState`다(`GameInstance::SetLocalPlayerInput`). 세션마다 `InputState`를 하나 두면 세션끼리 입력이 섞이지 않는다. SP-IN1이 요구한 것은 이것으로 충족되고 `InputConsumerScope`라는 새 형식은 필요 없다.
- 게임 UI와 마우스 잡기 규칙은 `GameViewportUi`와 `GameInputFilter`가 이미 갖고 있다(UiToolkit 51.5절·51.6절). 창 기능은 `GameViewportHost`로 부른다.
- 요소가 잡은 포인터는 놓음 응답이 다시 잡기를 요청하면 계속 잡힌다(`ui::PointerReply::capture`). UE의 계속 잡기를 요소로 만들 수 있다.

### 53.2 결정

| 번호 | 결정 | 까닭 |
|---|---|---|
| STD379 | 게임 화면은 요소 하나(`TryoutGameView`)다. 셸 Tryout이 세션과 함께 만들고, 지금 레벨 viewport가 편집 화면 자리에 끼운다. 편집 화면 요소는 숨긴 채 그대로 둔다 | UE처럼 끝나면 카메라·보기 모드·Realtime이 그대로 돌아온다. 편집 화면에 게임 상태를 섞지 않는다 |
| STD380 | 셸은 레벨 viewport를 모른다. viewport 패널이 `TryoutViewports`에 자기를 자리(`TryoutViewportSlot`)로 등록하고, 셸은 지금 자리에 요소를 준다. 자리가 없으면 화면 없이 돈다(지금과 같다) | EditorFramework가 LevelEditor 모듈에 기대지 않는다. 자리가 없는 실행(명령줄·시험)도 그대로 돈다 |
| STD381 | 렌더 연결은 `EngineLoopHooks::OnSubsystemsReady`에서 붙인다. 엔진이 Subsystem을 모두 초기화한 뒤, client를 시작하기 전에 한 번 부른다 | 기본 맵을 열기 전에 붙일 수 있는 자리가 없었다(SP-RN7). 엔진 루프의 확장 지점 하나를 더하면 게임 호스트도 같은 자리를 쓸 수 있다 |
| STD354 | 게임 카메라 읽기(`FindPlayerCamera`)를 Sandbox에서 Gameplay 모듈로 옮겨 둘이 함께 쓴다 | 같은 규칙(화면용 시점, 카메라 fade, 카메라 후처리 층, 거리 배율)을 두 번 쓰지 않는다 |
| STD355 | 요소가 받은 입력은 그 자리에서 `GameInputFilter`로 판정하고, 게임 몫은 모아 두었다가 다음 `RunFrame` 앞에서 `InputState::BeginFrame`에 준다 | 마우스를 잡을지는 누른 그 응답에서 정해야 한다. 게임은 프레임마다 한 번 읽는다 |
| STD356 | 게임 입력은 게임 화면이 키보드 초점을 가졌을 때만 간다. 시작할 때 초점을 주지 않는다. 다만 게임이 `SetInputMode(GameOnly)`로 청하면 준다(53.5절 1). 설정 `Game Gets Mouse Control`(기본 꺼짐)이 켜져 있으면 준다 | UE 기본값과 같다 |
| STD357 | 게임 UI는 자기 텍스처에 그려 장면 위에 합성한다(`GameViewportUi::RecordToTexture`) | 게임 UI는 자기 `Application`을 가지므로 에디터 요소 트리에 넣지 않는다(UiToolkit 51.5절) |
| STD359 | 시작·끝 테두리는 한 가지 색의 선 4단위다 | UE는 `Old/Window/ViewportDebugBorder` 그림을 늘려 쓰는데 5.8 콘텐츠에 그 그림이 없고, Strata는 그라데이션을 쓰지 않는다 |
| STD360 | 마우스 안내 글은 셸의 게임 화면(`TryoutGameScreen`)이 만들어 `TryoutGameView` 위에 겹친다. 테두리는 레벨 viewport가 만든다 | 안내 글은 게임이 마우스를 쥐었는지와 커서를 숨겼는지를 따르므로 입력 쪽에 있어야 한다. 테두리는 viewport가 바뀐 것만 알면 된다 |
| STD361 | 안내 글과 시작 초점의 설정은 `TryoutPlaySettings`에 둔다 | UE `ULevelEditorPlaySettings`와 같은 자리다 |
| STD362 | 새 게임 창은 셸 Tryout이 쥔다(`TryoutGameWindow`). 그 창도 `TryoutViewports`의 자리이고, 레벨 viewport와 등록부를 나눈다 | 게임 화면은 자기가 어디에 서는지 모른 채 그대로 쓴다. 새 창에서 도는 동안 레벨 viewport는 편집 화면을 그대로 보인다 |
| STD363 | 새 게임 창을 닫으면 닫기를 취소하고 세션에 끝내기를 표시한다. 창은 세션이 끝날 때 닫는다 | 게임 화면이 창보다 먼저 닫혀야 렌더 타깃과 입력이 살아 있는 창에서 정리된다. UE도 창 닫기를 세션 끝내기로 바꾼다 |
| STD364 | 저장할 곳이 없는 실행(시험, 사람 없는 실행)은 마지막 Play 방식과 창 자리를 메모리에만 쥔다 | 자동 검사가 사용자의 설정 파일을 고치지 않는다(STD36) |
| STD365 | Tryout의 보기 모드와 표시 항목은 편집 viewport와 다른 값이다. 세션마다 처음 값에서 시작하고 저장하지 않는다 | UE도 Play 클라이언트의 값이라 끝나면 사라진다. 편집 화면의 Wireframe이 게임 화면에 남으면 게임이 다르게 보인다 |
| STD366 | 게임 view는 `TryoutViewportSlot::AdjustTryoutView`에서 자리가 고친다 | 보기 모드는 자리의 툴바가 정한다. 게임 화면은 자리가 무엇인지 모르고, 자리를 옮기면 새 자리의 값이 바로 든다 |
| STD367 | 세션 음량은 EditorAudio가 Settings 메뉴의 묶음으로 더한다 | LevelEditor가 오디오 모듈을 알 필요가 없다. 오디오 모듈이 없는 에디터에는 줄이 없다 |
| STD368 | 스크립트가 디버거에 멈추면 게임이 잡은 마우스와 커서를 에디터에 돌려주고, 이어 가면 다시 잡는다(53.5절 12) | 게임 프레임 가운데에서 멈추므로 게임이 스스로 놓을 수 없다. 마우스가 잠긴 채면 Resume을 누를 수 없다. UE도 `FSlateApplication::EnterDebuggingMode`에서 게임 viewport를 끄고, 끝나면 다시 등록한다 |
| STD395 | 게임의 입력란은 화면이 셸 초점을 가진 동안만 그 창의 IME와 잇는다(53.5절 5, UiToolkit 53.19절) | 게임은 화면이 초점을 갖기 전에도 입력란에 초점을 줄 수 있다. 그때 이으면 에디터에서 친 글자가 게임에 들어간다 |

### 53.3 구조

```
ShellTryout ── TryoutGameScreen(세션마다)
                 ├─ TryoutGameView(ui::Element, 장면 렌더 타깃)
                 ├─ SceneViewProvider → 지금 Tryout World
                 └─ TryoutGameInput                            (ST10e2)
                      ├─ input::InputState · GameInputFilter · 게임패드
                      └─ GameViewportUi(입력과 capture는 ST10e2, 그림은 ST10e3) · GameViewportHost
TryoutViewports ── TryoutViewportSlot(레벨 viewport 패널)
```

- `TryoutGameScreen`(EditorFramework private): 세션이 Running이 되면 요소를 만들어 지금 자리에 준다. 셸 프레임마다 `RunFrame` 뒤에 GameInstance의 지금 World를 보고, 바뀌었으면 view 등록을 새 World로 옮긴다(맵 이동). World는 주소와 문맥 id를 함께 비교한다.
- `TryoutViewports`(EditorFramework public, `PanelContext::tryoutViewports`): 자리의 등록부다. 지금 자리는 마지막으로 누름을 받은 viewport다. 세션 도중에 그 패널이 닫히면 남은 자리 가운데 지금 자리로 옮긴다. 자리가 하나도 없으면 다시 열릴 때까지 화면 없이 돈다.
- `TryoutGameInput`(EditorFramework private): 요소가 받은 포인터와 키를 게임 UI와 게임으로 나누고, 게임이 정한 마우스 잡기와 커서를 셸에 옮긴다. Subsystem이 준비되면 게임 화면 UI를 걸고(`OnSubsystemsReady`), 게임 프레임의 첫 단계에서 모은 입력을 주고(`PumpEvents`), World를 내리기 전에 뗀다(`BeginShutdown`).
- 게임 화면을 읽는 쪽(AI Assistant)에는 `ShellTryoutState::ShownView()`가 지금 화면의 장면 타깃, 게임 UI 타깃, 시점을 준다. 아직 그린 것이 없으면 비어 있다. 게임 UI는 따로 그리므로 받는 쪽이 장면 위에 겹친다.
- 끝: 세션 Engine을 끝내기 전에 view 등록을 풀고 자리에서 요소를 뗀다. 편집 화면은 한 번 다시 그린다.

### 53.4 게임 view

- 렌더러 설정은 `FillEditorViewSettings`, 카메라는 `FindPlayerCamera`다. 화각은 수평이다. 가까운 평면은 카메라의 `perspectiveNearClipPlane`이고, 정하지 않았으면 10cm다.
- `editorView`는 거짓, `realtimeUpdate`와 `motionBlur`는 참이다. 카메라 fade와 거리 배율을 싣는다. `cameraCut`이면 view도 cut이다. 버려진 장면 프레임이 cut을 잃지 않도록, 그릴 때까지 cut을 남긴다. 일시 정지한 World는 카메라를 갱신하지 않으므로 `CameraDirector::OutputView()`가 지난 프레임의 cut을 되풀이하지 않는다(EngineRuntime 37.6절).
- 카메라 후처리 층은 공급자가 등록부에 준다(`SceneViewProvider::CameraPostProcessLayers`). 등록부가 World 볼륨 뒤에 섞는다.
- 카메라가 없는 동안(플레이어가 아직 없음)에는 view를 내지 않고 검은 화면을 둔다.
- 첫 장면 프레임이 타깃을 그리기 전에는 검은 화면이다. 맵을 옮기면 다시 검은 화면에서 시작한다.
- 일시 정지 중에도 그린다. 게임 시간은 멈춰 있고 화면은 같다.
- 렌더러 CVar는 셸 문맥의 값이다. 장면 프레임 하나에 편집 World와 Tryout World가 함께 실리기 때문이다. Tryout에서 바꾼 `render.*` 값은 화면에 닿지 않는다(한계).
- 갱신마다 플레이어가 보는 시점(`PlayerSceneView`)을 게임에 준다([터치 입력](../TouchInput.ko.md) 5.5절). 게임은 다음 프레임에 마우스와 터치가 가리키는 Actor를 이 시점으로 찾는다. 배치 전이거나, 카메라가 없거나, 조종을 놓은 동안에는 비운다. 커서가 World 위에 있는지는 게임 UI가 답한다(`GameViewportUi::IsCursorOverWorld`).

### 53.5 입력

1. 게임 화면이 누름을 받으면 초점을 얻고 `SetWindowFocused(true, false)` 뒤에 그 누름을 보낸다. 누른 자리에서 바로 잡기 위해서다(UiToolkit 51.5절).
   - 그 누름 앞에 이미 눌린 수정키의 `KeyDown`과 마우스 자리(`MouseMove`)를 먼저 준다. 초점이 없던 동안의 키와 이동은 게임에 가지 않았기 때문이다(UE `FSceneViewport::ApplyModifierKeys`).
   - 게임 코드가 초점을 청했으나(`FocusViewport`) 화면을 열기 전이거나 셸 창이 활성이 아니면 적어 두었다가 `Sync`가 준다. 이때 영구 capture 모드면 마우스도 잡는다. `BeginPlay`는 화면을 열기 전에 돈다. 탭 뒤에 숨은 화면의 청은 버린다.
2. 포인터 좌표는 화면 왼쪽 위를 원점으로 하는 물리 픽셀이다. 잡은 동안의 이동은 이동량으로 준다.
3. `GameViewportHost`의 `LockPointer`·`UnlockPointer`는 누름과 놓음의 응답(`capture`·`lockCursor`·`releaseCapture`)이 된다. 게임 코드가 이벤트 없이 잡거나 놓으면 게임 프레임 뒤의 `Sync`가 `Application::CapturePointer`와 `ReleasePointerCaptures`로 옮긴다. 게임이 잡지 않았어도 누른 단추가 남아 있으면 셸이 마우스를 쥔다. 화면 밖에서 놓은 단추를 받기 위해서다. 셸이 마우스를 잃으면 눌린 단추를 놓고 게임의 capture도 푼다. 활성이 아닌 창에서는 잡지 않는다.
   - 터치는 손가락마다 마지막 자리를 적어 둔다. 닿은 채 셸이 capture를 잃으면 그 자리에서 취소하고, 이미 끝난 손가락의 알림은 버린다. `Sync`는 마우스 capture만 놓는다.
4. 키: PlayWorld 명령(Stop·Pause·Mouse Control)이 먼저다. 나머지는 게임에 주고, 게임이 쓰지 않아도 처리한 것으로 본다.
5. 글자와 IME는 게임 UI의 입력란이 초점을 가졌을 때만 뜻이 있다(ST10e3). `TryoutTextInput`이 게임의 입력란을 화면이 놓인 창의 IME에 잇는다(UiToolkit 53.19절, STD395). 화면이 셸 초점을 가진 동안만 잇고, 초점을 잃으면 만들던 글자를 확정한다. 확정의 처리기는 게임 코드라 세션 안에서 돌고, 세션이 바쁘면 다음 게임 프레임에 돈다.
6. 게임패드는 세션이 도는 동안 셸이 읽어 게임 화면이 초점을 가졌을 때만 준다. 초점을 잃으면 놓은 상태를 한 번 준다.
7. 초점이 없는 화면의 포인터 이동은 게임 UI의 hover에만 쓰인다. 게임에는 놓는 것(`FocusLost`, `PointerCaptureLost`, `MouseLeave`, 놓은 패드)만 간다. 초점을 잃으면 눌린 키와 단추를 모두 놓는다(`InputEvent::FocusLost`).
8. `Mouse Control` 명령(Shift+F1, `Strata.PlayWorld` 7번)은 게임 화면의 초점과 잡기를 모두 푼다. 세션을 멈춰도 같다. 이어 하면 게임 화면이 초점을 얻지만 마우스는 잡지 않는다(UE `TogglePlayPause_Clicked` — 에디터에서는 누름만 잡는다).
9. 커서 숨기기와 가두기는 셸 창의 `CursorService`에 건다(UiToolkit 23.5절). 숨기기는 커서가 화면 위에 있거나 화면이 마우스를 쥔 동안만, 가두기는 초점이 있는 동안만이다. 화면을 닫거나 다른 창으로 옮기면 되돌린다. 게임이 커서를 옮기는 청은 초점이 있을 때만 듣는다.
10. 이벤트는 세션 안에서 거른다(`TryoutGameRunner::RunInSession` — 게임 UI의 처리기가 게임 코드이기 때문이다). 세션이 바쁘면(게임 프레임이나 거르기 안) 미뤘다가 다음 게임 프레임이 온 차례대로 거른다. 거르지 못하면 그 이벤트를 버리고 눌린 것을 모두 놓는다.
    - 이벤트마다 `GameInputFilter::Route`만 부르고, `SyncPlayers`는 게임 프레임마다 한 번 부른다. 다음 프레임으로 미룬 일(`FlushPressedKeys`)이 앞당겨지지 않는다.
    - 미룬 `FocusLost`를 거르기 전에 초점을 되찾았으면, 거른 자리에서 게임 UI에 초점을 다시 알린다.
11. 게임 화면을 보이는 동안 레벨 viewport의 편집 툴바는 숨고, 편집 단축키는 듣지 않는다.
12. **스크립트 정지**(SparksDebugger 7절 DB-D18, STD368): 정지는 `RunFrame` 안에서 일어나므로 그 뒤의 `Sync`를 기다리지 않는다. `ShellSparksDebug::SetStopChanged`가 `TryoutGameInput::SetSuspended`를 바로 부른다.
    - 멈출 때: 셸의 마우스 잡기를 놓고, 커서를 보이고, 가두기를 풀고, 패드의 진동을 끈다. 게임이 청한 capture와 키보드 초점은 그대로다.
    - 멈춘 동안: 이동 이벤트를 모으지 않는다. 누름과 키는 셸 창이 막는다(`UiWindowSet::HoldFrames`).
    - 이어 갈 때: 누르고 있던 마우스 단추를 게임에서 놓는다. 셸 창이 활성 창이면 다음 `Sync`가 게임이 잡던 마우스를 다시 잡는다.

### 53.5a 게임 UI 그림

- `TryoutGameUi`(EditorFramework private)가 게임 화면 UI(`GameViewportUi`)를 화면 크기의 텍스처 하나에 그리고, `TryoutGameView`가 그것을 장면 위에 놓는다. 화면 위젯, 화면에 놓이는 월드 위젯, 디버그 글자가 함께 담긴다.
- 텍스처는 투명 바탕에 그리므로 알파가 이미 곱해져 있고(`UiTextureSampling::Premultiplied`), 창과 같은 감마 공간에서 섞는다(UiToolkit 53.8절).
- 그리는 때는 게임 화면이 든 창의 배치가 끝난 직후다(`UiWindowSetListener::OnWindowArranged`, UiToolkit 33.12절). 크기를 바꾼 프레임에도 그 크기로 그린다. 게임 UI의 pass는 그 창의 것보다 앞에 쌓인다.
- 게임 위젯의 그리기도 게임 코드이므로 세션 안에서 돈다(`RunInSession`). 세션이 바쁘면 앞 그림을 둔다. 멈춘 세션에서도 그린다.
- 배율은 게임 창과 같은 규칙이다(`GameViewportDpiScale` — 화면 크기로 정하고 모니터 배율은 보지 않는다).
- 글리프 그림은 셸과 나눠 쓰고, 셰이퍼는 세션마다 따로 만든다. 글꼴을 고르지 않은 글자와 디버그 글자는 게임의 엔진 글꼴 설정(`EngineFontSettings`)을 따르므로 출시 게임과 같은 글꼴로 보인다. 에셋을 읽는 연결이 서지 못했으면 셸의 셰이퍼를 쓴다. 글꼴 설정이 바뀌면 다시 셰이핑하고, 거리장으로 바뀐 글리프는 `UiWindowSet::FontContentRevision`으로 안다. 게임 글의 언어는 세션의 미리보기 언어다.
- 게임 위젯이 쓰는 텍스처와 머티리얼 에셋은 셸 장면 연결이 가진 해석기(`UiAssetBrushes`)가 푼다. 장면과 같은 GPU 텍스처를 쓰고, 저장하지 않은 편집과 다시 저장한 것도 함께 보인다(UiToolkit 41.16절 7항). 에셋 소스가 돌지 않으면 그 그림만 비어 있다.
- 게임 코드가 `AddWidget`으로 붙이는 위젯은 자기 트리에 글꼴 서비스가 없으면 셸의 것을 받는다(`GameViewportUiSubsystem::SetTextShaper`).
- 셸이 글리프를 올린 프레임에 게임 UI를 한 번 더 그리지 않도록 `UiWindowSetListener::OnTexturesUploaded`를 넘긴다(UiToolkit 53.10.8절 4항).
- 맵을 옮기면 새 World의 월드 위젯을 게임 화면에 단다. 달지 못하면 다음 그리기에서 다시 단다.
- 월드 공간 위젯은 위젯마다 자기 텍스처에 그리고, 장면과 같은 렌더 lane의 렌더러(`LaneUiRenderer`)를 달아 그 텍스처를 입힌 면을 장면에 넣는다(UiToolkit 53.11절). 게임 UI를 쌓는 같은 자리에서 그린다. World가 끝나기 직전(`OnWorldEnding`)에 렌더러를 떼고 텍스처를 놓는다.
- 조종을 놓은 동안(Eject, Simulate)에는 게임 UI를 그리지 않고 월드 공간 위젯만 이어 그린다. 편집 화면이 든 창의 배치 뒤에 그리며, 그 요소와 시점은 자리가 준다(`TryoutViewportSlot::EjectedView`). 화면 밖 위젯을 쉬게 하는 판단에 편집 카메라를 함께 쓴다(`WorldWidgetSubsystem::SetObserverView`). 플레이어의 시점은 게임 카메라 그대로라, 계속 도는 게임의 위젯 상호작용은 달라지지 않는다.
- 월드 위젯과 디버그 글자의 시점은 게임 view와 같은 카메라와 투영이다(53.4절). 카메라가 없으면 보이지 않는다.
- 장면이 아직 없는 검은 화면에서도 게임 UI는 보인다.
- World를 내리기 전에(`BeginShutdown`) 렌더러를 떼고 텍스처를 놓는다.

### 53.5b 시작과 끝의 표시, 마우스 안내

UE 5.8의 `SLevelViewport`(`OnGetViewportBorderBrush`, `ShowMouseCaptureLabel`, `BuildMouseCaptureWidget`)를 따른다.

1. 테두리(`LevelViewportTransition`): Tryout이 시작되면 초록, 끝나서 편집 화면으로 돌아오면 파란 테두리가 레벨 viewport 둘레에 나타나 1.5초에 걸쳐 사라진다. 색과 곡선은 UE와 같다(`0.1, 1, 0.1`과 `0.1, 0.1, 1`, CubicOut).
2. 안내 글(`TryoutMouseHint`): 게임이 마우스를 쥐지 않았으면 "Click for Mouse Control", 쥐었으면 "Shift+F1 for Mouse Cursor"처럼 `Mouse Control` 명령의 지금 단축키를 보인다.
   - 시작하면 1.5초에 나타나고 5초에 걸쳐 사라진다. 게임이 마우스를 놓으면 사라지는 순서를 처음부터 다시 한다.
   - 플레이어가 커서를 보이고 있으면(메뉴 화면 등) 숨는다. 누르지 않아도 마우스를 쓸 수 있기 때문이다.
   - 포인터는 글을 지나 게임 화면으로 간다.
3. 설정(Play 설정의 Game 분류):
   - `Game Gets Mouse Control`(기본 꺼짐): 시작할 때 게임 화면에 키보드 초점을 준다. 마우스는 잡지 않는다. UE도 에디터 안에서는 누를 때만 잡는다.
   - `Show Mouse Control Label`(기본 켜짐)과 `Mouse Control Label Position`(아홉 자리, 기본 왼쪽 위).
4. 애니메이션 시간은 `ElementAnimation`(UiToolkit 20.3절)이 센다.

### 53.5c 새 창에서 Play

UE 5.8의 `PlayLevel.cpp`(`GeneratePIEViewportWindow`, `TeardownPlaySession`)와 `DebuggerCommands.cpp`(`PlayInViewport`, `PlayInEditorFloating`, `RepeatLastPlay`)를 따른다.

1. Play 방식은 둘이다: `Selected Viewport`(지금 레벨 viewport 안)와 `New Editor Window`(새 창). 메뉴에는 그 아래에 Simulate가 있다([54.6절](54-TryoutWorldViews.ko.md)). 툴바 Play Options 메뉴와 단축키 설정에 명령으로 있다(기본 키 없음).
   - 고르면 그 방식을 `TryoutPlaySettings::lastPlayMode`에 기억하고 바로 시작한다. 이미 돌고 있으면 기억하고 세션을 끝낸다.
   - 툴바의 Play와 Alt+P는 마지막 방식으로 시작한다. 아이콘과 툴팁도 그 방식의 것이다(`CommandAction::icon`, UiToolkit 32장 개정 7).
   - 메뉴 끝의 `Advanced Settings...`는 Editor Preferences의 Tryout 절을 연다(SettingsEditor 모듈이 더한다).
2. 창 크기와 자리(`PlaceTryoutWindow`). 단위는 물리 픽셀이고 크기는 게임 화면의 크기다.
   - 크기 0은 작업 영역의 4분의 3이다. 기본은 1280×720이다.
   - 자리 (-1, -1)이거나 `Always Center Window to Screen`이 켜져 있으면 작업 영역 가운데다. 적힌 자리가 어느 모니터에도 없으면(모니터를 뗀 뒤) 가운데로 돌린다. 가운데에 열 때 작업 영역보다 큰 창은 줄인다.
   - 닫을 때의 크기와 자리를 설정에 적는다. 최소화하거나 최대화한 창과 `Always Center Window to Screen`일 때는 적지 않는다.
   - 차이: UE는 주 모니터의 작업 영역을 쓰고, Rocks는 에디터 주 창이 있는 모니터를 쓴다.
3. `Always On Top`을 켜면 창이 주 창 위에 있고 작업 표시줄 단추가 없다. 기본은 독립된 창이다.
4. 창은 숨긴 채 만든다. 제목 막대와 테두리의 크기를 어림해 만들고, 한 번 배치한 뒤 게임 화면이 청한 자리와 크기가 되도록 맞추고(`platform::Window::SetClientArea`, 물리 픽셀), 그린 다음에 보인다. 모니터마다 배율이 달라도 닫을 때 적는 값이 청한 값과 같다. 적힌 자리에서 제목 막대가 화면 위로 나가면 보이는 데까지 내린다.
5. 제목은 `{프로젝트} Preview [NetMode: Standalone] (64-bit/D3D12)`이다. 네트워크 방식과 여러 창의 번호는 ST10d가 채운다.
6. 새 창에는 마우스 안내 글이 없다(UE와 같다). PlayWorld 단축키(Esc, Pause, Shift+F1)는 이 창에서도 듣는다.

### 53.5d Tryout viewport 툴바

UE 5.8의 `SLevelViewport::BuildPIEViewportToolbar`(`SLevelViewport.cpp`)와 `CreatePIESettingsSubmenu`(`LevelEditorSubmenus.cpp`)를 따른다. Tryout 동안 레벨 viewport 맨 위에 `LevelViewportTryoutBar`가 편집 툴바 대신 선다. 새 게임 창에는 없다(UE와 같다).

1. 항목은 셋이다: `View Modes`, `Show`, `Settings`. 메뉴 이름은 `LevelEditor.TryoutViewportToolbar`와 `LevelEditor.TryoutViewportToolbar.Settings`이고 다른 모듈이 묶음을 더할 수 있다.
   - `View Modes`와 `Show`는 편집 viewport와 같은 부품이다(37.20절). `Show`에는 게임 화면에 뜻이 있는 것만 있다: `Use Defaults`와 `Post Processing`.
   - 단축키는 게임이 받으므로 메뉴에서만 고른다.
2. `Settings`에는 `Volume`과 `Play Settings...`가 있다.
   - `Volume`은 스피커 단추와 0–1 슬라이더다(UE `SVolumeControl`). 도는 세션의 임시 주 볼륨을 바꾼다([AudioSystem 3.60c.3절](../AudioSystem/03-Design/03.60c-Au10h5ModulationPreview.ko.md)). 음소거한 동안 슬라이더는 0에 있고, 올리면 음소거가 풀린다. 세션마다 음량 1에서 시작하고, `Enable Game Sound`가 꺼져 있으면 음소거로 시작한다.
   - `Play Settings...`는 Play Options의 `Advanced Settings...`와 같은 절을 연다.
3. 게임이 마우스를 쥔 동안 줄의 오른쪽 끝에 돌려받는 단축키를 보인다(`TryoutMouseLabel`). 53.5b절의 안내 글과 같은 부품이다.
4. 차이와 뒤로 미룬 것:
   - UE는 마우스 안내를 가운데에 둔다. Rocks의 공용 툴바는 항목을 왼쪽부터 채우므로 오른쪽 끝에 둔다.
   - `Performance and Scalability`는 넣지 않는다. 지금 그 콤보에는 Realtime 하나뿐이고 게임 화면은 늘 다시 그린다.
   - `Enable editor keyboard shortcuts`(게임 화면에서도 에디터 단축키를 듣기)는 후속이다.

### 53.6 단계

| 단계 | 내용 | 통과 기준 |
|---|---|---|
| ST10e1 | `OnSubsystemsReady`, 렌더 연결, 게임 카메라 공용 함수, `TryoutViewports`, `TryoutGameView`(보기만), 레벨 viewport 자리, 맵 이동 | EngineTests: hook 순서와 실패. EditorTests: 자리 고르기, 요소 끼움과 되돌림, World가 바뀌면 view를 옮김. self-test: Play 뒤 게임 화면을 갈무리 |
| ST10e2 | 입력: `InputState`, 거르기, 초점, 마우스 잡기, 커서, `Mouse Control` 명령, 게임패드 | EditorTests: 누름·이동·놓음·키가 게임 입력이 됨, 초점 없으면 가지 않음, 마지막 단추까지 쥠, Shift+F1과 닫기가 커서를 돌려줌, 게임 코드의 잡기가 셸에 옮겨짐, 바쁜 세션에서 차례를 지킴 |
| ST10e3 | 게임 UI: `GameViewportUiSubsystem`·`PlayerScreenUi`, 텍스처 합성, 배율, 글꼴, 디버그 글자, 게임용 번역 서비스 | UiWindowHost 시험: 배치 뒤 자리와 pass 차례. EditorTests: 화면 크기의 텍스처, 크기 바꿈, 접힌 화면, 렌더러 없음, 끝난 뒤 남는 텍스처 없음. self-test: 게임이 놓은 상자와 디버그 글자가 장면 위에 보임(`TryoutGameUi.png`) |
| ST10e4a | 시작·끝 테두리, 마우스 안내 글, Play 설정(`Game Gets Mouse Control`, 안내 글) | EditorTests: 테두리의 색과 사라짐, 안내 글의 글과 자리와 진하기, 초점만 주고 잡지 않음. self-test: 시작 화면과 안내 글을 갈무리(`TryoutStart.png`, `TryoutMouseHint.png`) |
| ST10e4b | 새 에디터 창에서 Play, 마지막 Play 방식 기억, 창 크기와 자리 설정 | EditorTests: 자리 셈, 숨긴 채 맞추고 보임, 닫기와 마지막 자리, 설정 저장, 툴바 아이콘. self-test: 새 창을 갈무리(`TryoutNewWindow.png`), 창을 닫으면 세션이 끝나고 창이 빠짐 |
| ST10e4c | Tryout 동안의 viewport 툴바: 보기 모드, 표시 항목, 음량, 마우스 안내 | EditorTests: 보기 모드와 표시 항목이 게임 view에만 닿음, 다음 세션은 처음 값, 음량과 음소거가 세션에 닿음, Settings 메뉴의 차례. self-test: 툴바의 메뉴 셋을 확인하고 갈무리 |

### 53.7 한계

- viewport 여러 개에 나눠 보이기(분할 화면, 여러 세션)는 ST10d다.
- 카메라의 직교 투영, 중심이 어긋난 투영, 화면비 고정(위아래 검은 띠)은 화면에 반영하지 않는다. Sandbox도 같다. 두 화면이 같은 함수를 쓰므로 함께 넣는다.
- Tryout이 도는 동안 다시 저장한 메시는 먼저 읽은 버전이 보인다. 세션의 에셋 관리자가 렌더 연결의 cache와 달라 메시를 에셋 id로 청하고, cache는 id마다 하나를 쥐기 때문이다. 세션을 다시 시작하면 새 버전이다.
- 화면 공간 월드 위젯은 첫 플레이어의 시점에만 놓는다(`SetPlayerView(0)`). 분할 화면과 함께 넓힌다.
- 한 프레임만 보이는 디버그 글자(지속 시간 0)는 게임 프레임 사이에 화면을 다시 그리면 그 그림에서 빠진다.
- 조종을 놓은 동안 월드 위젯이 화면에 보이는지는 놓은 화면의 카메라로만 본다. 게임 World를 보는 다른 레벨 viewport에만 보이는 위젯은 0.5초 뒤 그림이 멈춘다.
- 장면 프레임은 UI보다 먼저 렌더 lane에 간다. 월드 공간 위젯의 그림은 장면에 한 프레임 늦게 보인다.

### 53.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-26 | 설계(STD379–STD381, STD354–STD357, 단계 ST10e1–ST10e4) |
| 2 | 2026-12-26 | ST10e1 구현 반영: 가까운 평면, cut을 남기는 규칙, 검은 화면의 조건, 투영 한계 |
| 3 | 2026-12-26 | ST10e2 구현 반영: `TryoutGameInput`, 누른 단추가 남은 동안 쥐기, 커서 숨기기와 가두기, 바쁜 세션의 미루기, 안내 글을 ST10e4로 옮김, 다시 저장한 메시의 한계 |
| 4 | 2026-12-26 | ST10e2 리뷰 반영: 누름 앞의 수정키와 마우스 자리, 미룬 초점 청, 멈춤과 이어하기, 프레임마다 한 번 맞추기, 터치 취소 자리, 활성이 아닌 창 |
| 5 | 2026-12-26 | ST10e3 구현 반영: 53.5a절(게임 UI 그림), 월드 공간 위젯의 한계 |
| 6 | 2026-12-26 | ST10e3 리뷰 반영: 다시 저장한 에셋 따라가기, 붙는 위젯의 글꼴, 글리프를 올린 프레임, 월드 위젯 다시 달기, 한계 둘 |
| 7 | 2026-12-26 | ST10e4a 구현 반영: 53.5b절, STD359–STD361, ST10e4를 셋으로 나눔 |
| 8 | 2026-12-27 | ST10e4b 구현 반영: 53.5c절, STD362–STD364 |
| 9 | 2026-12-27 | ST10e4c 구현 반영: 53.5d절, STD365–STD367 |
| 10 | 2026-12-27 | 스크립트가 디버거에 멈춘 동안의 마우스와 커서: 53.5절 12, STD368. ST10e4 리뷰 반영: 새 창의 자리와 크기를 물리 픽셀로 맞춤(53.5c절 4) |
| 11 | 2026-12-28 | 게임 입력란의 IME: 53.5절 5, STD395 |
| 12 | 2026-12-28 | 플레이어가 보는 시점을 게임에 줌(53.4절) — Tryout에서도 마우스와 터치 이벤트가 Actor에 닿음 |
| 13 | 2026-12-30 | 게임 글자와 디버그 글자가 셸이 아니라 게임의 엔진 글꼴 설정을 따름: 53.5a절 |
| 14 | 2026-12-31 | `ShellTryoutState::ShownView()`가 게임 화면의 타깃과 시점을 줌: 53.3절 |
| 15 | 2027-01-02 | 월드 공간 위젯을 Tryout의 장면에 그림: 53.5a절, 53.7절 |
| 16 | 2027-01-03 | 조종을 놓은 동안에도 편집 카메라에 보이는 월드 공간 위젯을 그림: 53.5a절, 53.7절 |
