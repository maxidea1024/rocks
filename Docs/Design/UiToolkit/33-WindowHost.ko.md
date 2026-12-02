## 33. 창 호스트(UiWindowHost — 19장 후속)

- 상태: 설계 개정 1(2026-12-02, rocks-e8 — 에디터 Rocks Strata 착수의 선행. UI 세션 rocks-51과 합의: 모듈 위치·범위·장 번호).
- 목표: `ui::Application`을 PlatformWindow 창에 붙이는 일(입력 전달, 텍스트 입력·커서·화면 색·링크·클립보드 서비스, 창 영역 지도, DPI, 여러 창 프레임 루프, UI 렌더 제출)을 한 모듈로 모은다. 지금 이 일은 UiDemo 데모 코드(`Demo*`·`DockWindows`)에만 있다(19장 "서비스 구현은 창 호스트가 한다 — UiDemo `DemoTextInput`"). Strata·Rocks Lens·게임(채팅 입력·IME)이 같은 것을 쓰므로 복사하지 않고 모듈로 뺀다.
- 범위 밖: 게임 viewport 쪽 화면 layer(UiWorld), Widget 층 화면 스택(UiScreens), 장면 렌더(Strata EditorViewport — RocksStrata ST9b).

### 33.1 UE 대응

| Rocks | UE 5.8 | 비고 |
|---|---|---|
| `UiWindowSet`(여러 창 프레임 루프) | `FSlateApplication::Tick`·`PumpMessages`·`PrivateDrawWindows`(`Runtime/Slate/Private/Framework/Application/SlateApplication.cpp`) | UE는 Application 하나가 모든 창을 갖는다. Rocks는 창마다 `ui::Application`이다(18·19장 — 지금 구조 유지) |
| `UiWindow` | `SWindow` + 그 `FGenericWindow` 연결 | 창 하나 = Application 하나 + 입력 어댑터 + 표면 |
| 입력 전달 | `FSlateApplication`의 `FGenericApplicationMessageHandler` 구현 | 지금 `InputAdapter`(UiFramework)가 한다. 호스트는 큐를 넘긴다 |
| `WindowTextInput` | `FWindowsTextInputMethodSystem`·`FTextStoreACP`(`Runtime/ApplicationCore/Private/Windows`) | 19.2절 pull형 문맥 |
| `WindowCursor` | `ICursor`·`FSlateApplication::SetCursorPos`·잠금 | 23.5절 |
| `DesktopScreenColor` | `FPlatformApplicationMisc::GetScreenPixelColor` | 25.8절 |
| `SystemLinkService` | `FPlatformProcess::LaunchURL` | 27.10절, Core `UrlPolicy` |
| 클립보드 `ui::Platform` | `FPlatformApplicationMisc::ClipboardCopy`·`ClipboardPaste` | |
| `FontTextShaper` | `FSlateFontServices`·`FSlateFontCache` | 글리프 캐시 텍스처는 UiRender `GlyphCacheTextures` |
| `StandaloneUiRendering` | `FSlateRHIRenderer` 초기화(엔진 없이 Slate만 쓰는 프로그램 — `Programs/SlateViewer`) | 엔진 렌더러가 없는 프로그램의 UI 렌더 lane |

### 33.2 모듈

| 항목 | 값 |
|---|---|
| 이름·위치 | `UiWindowHost` · `Engine/Source/Runtime/UiWindowHost` |
| type | Runtime(기본). TextLayoutBackend(ClientOnly)에 의존하지 않는다 — 글꼴 backend는 호출자가 만들어 넘긴다(33.4절). 그래서 Developer 모듈(`ToolElements`)이 이 모듈에 의존할 수 있다 |
| 공개 의존 | UiFramework, UiRender, PlatformWindow |
| 비공개 의존 | TextLayout, RenderBase, ModuleLoader, PlatformBase |
| 금지 | 독·메뉴 막대 같은 도구 부품(ToolElements), Object·World·에셋 |

### 33.3 창 서비스(UiDemo `Demo*`에서 옮김)

| Rocks | 지금 | 계약 |
|---|---|---|
| `WindowTextInput` | `DemoTextInput`·`DemoTextInputClient` | `TextInputService` 구현. `ui::TextInputContext`를 `platform::TextInputClient`로 감싸 창에 건다(19.2절). 창보다 먼저 `Detach` |
| `WindowCursor` | `DemoCursor` | `CursorService` 구현(끄는 동안 잠금·되돌림 — 23.5절) |
| `DesktopScreenColor` | `DemoScreenColor` | `ScreenColorService` 구현(스포이드 — 25.8절) |
| `SystemLinkService` | `DemoLinkService` | `LinkService` 구현. `UrlPolicy`로 거른 뒤 PlatformBase `LaunchUrl`(27.10절) |
| 클립보드·명령 키 | UiDemo `Main.cpp`의 `ui::Platform` 채움 | `MakeDesktopPlatform()` — PlatformWindow 클립보드 함수와 OS 명령 키(macOS는 Super) |
| 팝업 허용 영역 | `DockWindows::Add` 안 람다 | `UiWindow`가 `UiHostServices::SetPopupWorkArea`를 창 모니터 작업 영역으로 채운다(9.1절 UW7d) |

### 33.4 글꼴 셰이퍼(UiDemo `DemoText`·`DemoTextShaper`에서 옮김)

- `FontTextShaper`: `TextShaper` 구현. 호출자가 만든 `text::TextBackend`와 조합 글꼴 설정을 받아 셰이핑(`ShapeText`·`ShapeParagraphRuns`)·단어 경계·글리프 캐시·GPU 텍스처 게시(`GlyphCacheTextures`)를 한다.
- 어떤 글꼴 파일을 쓸지는 호출자가 정한다(`FontFaceSource{typeface, bytes}` 목록). 엔진 기본 글꼴 에셋(글꼴 설계 FT3)이 생기기 전까지 UiDemo·Strata는 저장소 시험 글꼴(Roboto·나눔고딕·Noto Naskh Arabic·컬러 이모지)을 넘긴다. 파일 고르기·ICU 데이터 읽기·backend 만들기는 호출자 몫이라 이 모듈은 ClientOnly가 되지 않는다.
- 엔진 폴더 기준 파일 읽기(`DemoFiles::ReadEngineFile`)는 이미 있는 엔진 경로 API가 있으면 그것을 쓰고, 없으면 이 모듈에 `ReadEngineContentFile`로 둔다(구현 때 확인 — 중복 금지).

### 33.5 창과 프레임 루프

**`UiWindow`** — OS 창 하나와 그 UI 상태를 소유한다(지금 `DockWindows::Surface`).
- 소유: `platform::Window`, `ui::Application`, `InputAdapter`, 입력 큐, `DrawBatch`, `SurfaceRecorder`, UI 표면 ID, 33.3절 서비스, 선택적 `WindowChrome`(창이 `WindowFrame::Custom`이면 루트), 마지막으로 게시한 영역 지도, live resize 오류, 프레임 시간 통계.
- 생성: `UiWindowDesc{window, root, title, frame(Os·Custom), mainMenu 생성기, icons}`. 실패하면 만든 것을 거꾸로 풀고 원인을 돌려준다.
- 소멸 순서: 서비스 `Detach` → Application 루트 떼기·종료(미룬 해체 — 21.4절) → 창.

**`UiWindowSet`** — 여러 `UiWindow`의 프레임 루프다(지금 `DockWindows::Run`·`Update`·`Render`·`DrawFrame`·`IdleWaitMilliseconds`).
- 공유: `UiRenderer&`(렌더 lane 위 `UiLaneRenderer`), 벡터 이미지 atlas, 스타일 등록부(첫 창을 만들 때 — 앱 스타일 이름은 호출자가 준다), 명령 목록.
- 한 바퀴(`Step`): (1) 펌프 수준 메시지 처리 후 모든 창 `TakeEvents`(19장 계약 — 하나라도 빠지면 대기가 바로 돌아온다), (2) 창마다 입력 라우팅, (3) 창마다 크기 반영·배치·표면 기록, 다시 그릴 창 대상을 `UiDrawBuffer`에 쌓음, (4) atlas 업로드 → 한 번에 제출 → 프레임 진행, (5) 닫힌 창 정리, (6) 모든 Application의 다음 타이머 마감까지 대기(상한 있음 — 19.4절).
- `Run(primary)`: 주 창이 닫힐 때까지 `Step`을 돈다. 시험·self-test는 `Step`을 직접 돌린다(결정적 — 시간 대기 없이 명시 gate).
- live resize: 크기 조절 modal 루프 안에서 그 창만 (3)·(4)를 바로 한다(9.1절 UW7a). 실패 원인은 다음 `Step`이 돌려준다.
- **확장 지점**(도구 부품이 루프를 고치지 않고 얹게): 창 추가·제거 통지, 창마다 프레임 hook(입력 뒤·그리기 전), 데스크톱 좌표의 창 찾기(`WindowAt`), 창 끌기 그림(`DragImage`) 갱신 hook. 독의 떠 있는 창(33.6절)이 이것을 쓴다.

### 33.6 독 창 제어(ToolElements — DockWindows의 독 전용 부분)

`ToolElements/Docking/DockWindowController`가 `UiWindowSet` 확장 지점 위에서 탭을 창 밖으로 끌어 새 OS 창으로 띄우기(`FloatTab`), 다른 창의 독 영역 찾기(`FindArea`), 떠 있는 창이 닫힐 때 탭 되돌리기(`ReturnTabs`), 탭 끌기 미리보기 그림(`UpdateDragImage`)을 한다. 지금 `DockWindows`의 그 함수들을 옮긴다. 독(ToolElements)이 Developer라서 Runtime 모듈인 창 호스트에 둘 수 없기 때문이다.

### 33.7 엔진 없는 UI 렌더(StandaloneUiRendering)

엔진 렌더러 없이 UI만 그리는 프로그램(UiDemo, Rocks Lens, 장면이 붙기 전의 Strata)을 위한 묶음이다(지금 `DemoShaderHost`·`OpenDemoShaders`·`DemoLaneProcessor`).
- 엔진 셰이더 호스트 붙이기 → 엔진 모듈 묶음 시작 → Freeze, 장치마다 `EngineRenderResources`로 UI 셰이더 집합 열기, `RenderLaneProcessor` 구현(시작 때 `UiLaneRenderer` 준비, 정지 때 해제), lane 펌프.
- Release에는 개발 셰이더 공급자가 없어 셰이더 집합을 열 수 없다(지금 UiDemo와 같다 — 쿠킹된 셰이더 라이브러리를 읽는 경로는 쿠킹 단계 몫).
- 엔진 렌더러를 쓰는 프로그램(Sandbox, 장면이 붙은 Strata)은 이것 대신 엔진 lane에 `UiLaneRenderer`를 단다.

### 33.8 UiDemo 전환

- UiDemo는 `Demo*` 서비스·셰이퍼·렌더 묶음과 `DockWindows`를 지우고 `UiWindowSet` + `DockWindowController` + `FontTextShaper` + `StandaloneUiRendering`을 쓴다. 갤러리(`GalleryWindow`)·견본 탭은 그대로다.
- self-test 경로를 그대로 둔다: `Main.cpp`의 `SelfTestExitCode`(255 넘는 번호를 로그로 남기고 종료 코드를 255로 자름 — 31.2절)와 `VerifyGallery` 흐름, 갤러리 self-test 번호(248, 250–257, UW4d1 몫 258–262).
- 완료 기준: UiDemo `--self-test`·`--snapshot` 결과가 전환 전과 같다(캡처 비교).

### 33.9 시험

- CPU 시험(EngineTests, 창 없이): 대기 시간 계산(타이머 마감 최솟값·상한), 영역 지도 게시(바뀐 때만), 서비스의 Detach 뒤 호출 안전, 글꼴 셰이퍼의 run 셰이핑·단어 경계(시험 글꼴 — 지금 `DemoText`를 쓰는 갤러리 시험이 이것으로 옮겨 온다).
- 창이 필요한 확인: UiDemo `--self-test`(갤러리 전체), 떠 있는 독 창 시험(UiDemo의 기존 시험), Strata `--self-test`(RocksStrata ST3).

### 33.10 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| WH1 | 모듈 신설, 33.3절 서비스·33.4절 셰이퍼 이동, UiDemo가 그것을 쓰게 | UiDemo self-test 같음 |
| WH2 | `UiWindow`·`UiWindowSet`(33.5절)·`StandaloneUiRendering`(33.7절), `DockWindowController`(33.6절, ToolElements), UiDemo `DockWindows` 삭제 | UiDemo self-test·snapshot 같음, 떠 있는 독 창 동작 |
| WH3 | CPU 시험(33.9절), 정책 경로(UI 정책 루트에 `UiWindowHost`) | 시험 통과, policy |

UiDemo 파일을 고치는 동안(WH1 시작 ~ WH2 끝)은 UI 세션이 UiDemo를 편집하지 않는다(rocks-51 합의). 시작·끝을 알린다.
