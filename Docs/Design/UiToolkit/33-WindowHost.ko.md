## 33. 창 호스트(UiWindowHost — 19장 후속)

- 상태: 개정 32(2027-01-02 — 메이저 탭도 문맥 메뉴를 열고, 메뉴에 닫기 넷을 더함 33.20·33.26절). 개정 31(2027-01-01 — 창 명령의 단축키가 메뉴 막대의 가속키를 이김 33.21절 3). 개정 30(2027-01-01 — 배치하는 중에 다시 생긴 측정 요청이 있으면 쉬지 않음 33.29절). 개정 29(2026-12-31 — 닫힌 자리를 영역 가장자리로도 선언함 33.19절 1). 개정 28(2026-12-29 — 실행 중에 없애는 탭과 배치에 저장하지 않는 탭 33.28절). 개정 27(2026-12-28 — 자식 창 33.27절). 개정 26(2026-12-28 — 물음 창이 막은 창은 닫지 않음 33.12절). 개정 25(2026-12-28 — 닫기는 그 차례의 프레임을 낸 뒤 다룸 33.12절). 개정 24(2026-12-27 — 메이저 탭 모양·이름 숨긴 탭·가려진 영역 33.26절). 개정 23(2026-12-26 — 떠난 창의 영역은 집 영역의 할당자를 씀 33.24절 1). 개정 22(2026-12-25 — 떠 있는 창 기록의 차례와 창을 여는 자리 33.25절, listener `OnStepBegin` 33.16절). 개정 21(2026-12-25 — 떠 있는 창의 자리·크기·배치를 기억하고 저장 33.25절). 개정 20(2026-12-25 — 코드가 탭을 보이는 `ShowInGroup`, 떠난 창을 닫을 때의 확정과 끝내기 33.24절). 개정 19(2026-12-25 — 여러 집의 떠 있는 탭 창 33.24절, 닫힌 자리를 배치에 저장 33.19절 1). 개정 18(2026-12-24 — 닫힌 묶음을 트리에 남겨 자리를 지킴 33.19절 1). 개정 17(2026-12-22 — 사람 없는 실행의 창 숨김 `SetWindowsHidden` 33.23절, Rocks Strata STD300). 개정 16(2026-12-18 — 그리기 앞 갱신 hook `SetPreDrawUpdate` 33.22절, Rocks Strata 37장 ST9b1 STD199). 개정 15(2026-12-17 — 33.21절 구현(ME1b1)과 공장 밖 소유물 수명 4). 개정 14(2026-12-17 — 독 영역 탭 줄 숨김 33.20절·창별 주 메뉴 33.21절, Rocks Strata MaterialEditor 5.3·5.7절 ME1a·ME1b). 개정 13(2026-12-12 — 모달 프레임 갱신 hook `SetModalFrameUpdate`·갱신 중인 모달 건너뜀 33.17절 3, Rocks Strata ST5f 리뷰). 개정 12(2026-12-12 — 33.19절 1: 같은 자리 합류는 지금도 그 자리에 있는 탭만, UI 세션 지적). 개정 11(2026-12-12 — 독 영역 닫힌 자리·새 창 열기 33.19절, Rocks Strata 20.12절 L4). 개정 10(2026-12-10 — 소멸 중인 창은 창 목록에 없음 33.18절 3, Rocks Strata ST5f6). 개정 9(2026-12-10 — 창 목록 33.18절, Rocks Strata ST5f5). 개정 8(2026-12-10 — 막는 작업의 모달 프레임 33.17절, Rocks Strata ST5f4). 개정 7(2026-12-10 — 프레임 갱신 hook 33.16절, Rocks Strata ST5f3). 개정 6(2026-12-09 — 주 창 제목 바꾸기·닫기 guard 33.15절, Rocks Strata ST9a2a). 개정 5(2026-12-08 — CJK 대체 글꼴 33.14절). 개정 4(2026-12-04 — WH1·WH2 구현 33.12절, http-web-image 병합 33.13절). 설계 개정 2(2026-12-02, rocks-e8 — 에디터 Rocks Strata 착수의 선행. UI 세션 rocks-51과 합의: 모듈 위치·범위·장 번호. 개정 2는 rocks-51 리뷰 10건 반영 — 33.11절).
- 목표: `ui::Application`을 PlatformWindow 창에 붙이는 일(입력 전달, 텍스트 입력·커서·화면 색·링크·클립보드 서비스, 창 영역 지도, DPI, 여러 창 프레임 루프, UI 렌더 제출)을 한 모듈로 모은다. 지금 이 일은 UiDemo 데모 코드(`Demo*`·`DockWindows`)에만 있다(19장 "서비스 구현은 창 호스트가 한다 — UiDemo `DemoTextInput`"). Strata·Rocks Lens·게임(채팅 입력·IME)이 같은 것을 쓰므로 복사하지 않고 모듈로 뺀다.
- 범위 밖: 게임 viewport 쪽 화면 layer(UiWorld), Widget 층 화면 스택(UiScreens), 장면 렌더(Strata EditorViewport — RocksStrata ST9b), 접근성 브리지(Element `AccessibleNode`·`AccessibleState` → OS UIA·NSAccessibility — PW8, 창 호스트 후속 단계), 창을 넘는 일반 끌어 놓기(33.5절 확장 지점).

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
| 공개 의존 | UiFramework, UiRender, PlatformWindow, TextLayout, RenderBase, ModuleLoader(공개 헤더 `StandaloneShaderHost`·`StandaloneUiLaneProcessor`가 쓴다) |
| 비공개 의존 | Localization |
| LoadingPhase | Default(PlatformWindow와 같다 — MD6). 이 모듈에 기대는 ToolElements도 Default다 |
| 금지 | 독·메뉴 막대 같은 도구 부품(ToolElements), Object·World·에셋 |

### 33.3 창 서비스(UiDemo `Demo*`에서 옮김)

| Rocks | 지금 | 계약 |
|---|---|---|
| `WindowTextInput` | `DemoTextInput`·`DemoTextInputClient` | `TextInputService` 구현. `ui::TextInputContext`를 `platform::TextInputClient`로 감싸 창에 건다(19.2절). 창보다 먼저 `Detach`. TSF(`Win64TextServices`)가 요구하는 UI 스레드 COM STA 초기화는 `UiWindowSet`이 첫 창을 만들 때 그 스레드에서 한 번 하고 마지막 창 뒤에 푼다(UW4f — 서비스는 초기화된 스레드에서만 만든다) |
| `WindowCursor` | `DemoCursor` | `CursorService` 구현(끄는 동안 잠금·되돌림 — 23.5절) |
| `DesktopScreenColor` | `DemoScreenColor` | `ScreenColorService` 구현(스포이드 — 25.8절) |
| `SystemLinkService` | `DemoLinkService` | `LinkService` 구현. `UrlPolicy`로 거른 뒤 PlatformBase `LaunchUrl`(27.10절) |
| 클립보드·명령 키 | UiDemo `Main.cpp`의 `ui::Platform` 채움 | `MakeDesktopPlatform()` — PlatformWindow 클립보드 함수와 OS 명령 키(macOS는 Super) |
| 팝업 허용 영역 | `DockWindows::Add` 안 람다 | `UiWindow`가 `UiHostServices::SetPopupWorkArea`를 창 모니터 작업 영역으로 채운다(9.1절 UW7d) |

### 33.4 글꼴 셰이퍼(UiDemo `DemoText`·`DemoTextShaper`에서 옮김)

- `FontText`(글리프 캐시·셰이핑 상태)와 `FontTextShaper`(`TextShaper` 구현 — `FontText`를 쓴다): 호출자가 만든 `text::TextBackend`와 조합 글꼴 설정(`text::CompositeFontSpec`)을 받아 셰이핑(`ShapeText`·`ShapeParagraphRuns`)·단어 경계·글리프 캐시·GPU 텍스처 게시(`GlyphCacheTextures`)를 한다.
- 어떤 글꼴 파일을 쓸지는 호출자가 정한다. 입력은 `CompositeFontSpec` 그대로다 — 기본 typeface 묶음, 코드 포인트 범위별 보조 typeface, 대체 typeface, 마지막 수단 글꼴을 받으므로 UI 작업 끝의 CJK 대체 글꼴(간체자 등)도 API를 바꾸지 않고 더한다. 엔진 기본 글꼴 에셋(글꼴 설계 FT3)이 생기기 전까지 UiDemo·Strata는 저장소 시험 글꼴(Roboto·나눔고딕·Noto Naskh Arabic·컬러 이모지)을 넘긴다. 파일 고르기·ICU 데이터 읽기·backend 만들기는 호출자 몫이라 이 모듈은 ClientOnly가 되지 않는다.
- 엔진 폴더 기준 파일 읽기(`DemoFiles::ReadEngineFile`)는 이미 있는 엔진 경로 API가 있으면 그것을 쓰고, 없으면 이 모듈에 `ReadEngineContentFile`로 둔다(구현 때 확인 — 중복 금지).

### 33.5 창과 프레임 루프

**`UiWindow`** — OS 창 하나와 그 UI 상태를 소유한다(지금 `DockWindows::Surface`).
- 소유: `platform::Window`, `ui::Application`, `InputAdapter`, 입력 큐, `DrawBatch`, `SurfaceRecorder`, UI 표면 ID, 33.3절 서비스, 선택적 `WindowChrome`(창이 `WindowFrame::Custom`이면 루트), 마지막으로 게시한 영역 지도, live resize 오류, 프레임 시간 통계.
- 생성: `UiWindowDesc{window, root, title, frame(Os·Custom), mainMenu 생성기, icons}`. 실패하면 만든 것을 거꾸로 풀고 원인을 돌려준다.
- 소멸 순서: 서비스 `Detach` → Application 루트 떼기·종료(미룬 해체 — 21.4절) → 창.

**`UiWindowSet`** — 여러 `UiWindow`의 프레임 루프다(지금 `DockWindows::Run`·`Update`·`Render`·`DrawFrame`·`IdleWaitMilliseconds`).
- 공유와 소유:
  - `UiRenderer&`(렌더 lane 위 `UiLaneRenderer`)와 벡터 이미지 atlas는 호출자 소유이고 창 집합보다 오래 산다.
  - 스타일: 등록부는 4.1절대로 `ui::Application`마다다. `UiWindowSet`은 `StyleSet` 객체(코어·도구·앱 집합)를 한 번 만들어 소유하고, 각 창의 Application 등록부가 그 집합을 참조로 등록한다. 집합은 마지막 창보다 오래 산다. 앱 스타일 이름은 호출자가 준다.
  - 테마·앱 배율: `UiWindowSet::SetTheme`·`SetApplicationScale`이 모든 창의 Application(`PaintList::SetTheme` 등)에 퍼뜨린다. `ColorThemeStore` 바뀜(UW4p4)도 이 지점으로 들어온다. 새 창은 지금 테마·배율로 시작한다.
  - 명령: 창 사이에 공유되는 것은 `BindingManager`(사용자 단축키 재지정 — 바뀜 알림·저장, 34.5절)다. `CommandList`는 창·패널마다다. 재지정 저장 파일 위치는 앱이 정한다(창 호스트는 경로를 모른다).
- 한 바퀴(`Step`): (1) 펌프 수준 메시지 처리 후 모든 창 `TakeEvents`(19장 계약 — 하나라도 빠지면 대기가 바로 돌아온다), (2) 창마다 입력 라우팅, (3) 창마다 크기 반영·배치·표면 기록, 다시 그릴 창 대상을 `UiDrawBuffer`에 쌓음, (4) atlas 업로드 → 한 번에 제출 → 프레임 진행, (5) 닫힌 창 정리, (6) 모든 Application의 다음 타이머 마감까지 대기(상한 있음 — 19.4절).
- `Run(primary)`: 주 창이 닫힐 때까지 `Step`을 돈다. 시험·self-test는 `Step`을 직접 돌린다(결정적 — 시간 대기 없이 명시 gate).
- **시계 주입:** `UiWindowSet`은 UW8a 주입 시계를 받아 모든 Application에 건다(`UiTimer`는 배치 단계에서 진행, `MaxFrameDeltaSeconds` 상한). 시험이 `Step`을 돌릴 때 지금 self-test의 1/60초 진행(`settle()`)이 그대로 된다. `Step` 안의 순서 — 입력 → 배치(타이머 진행) → 기록 — 는 지금 UiDemo와 같고 바꾸지 않는다.
- live resize: 크기 조절 modal 루프 안에서 그 창만 (3)·(4)를 바로 한다(9.1절 UW7a). 실패 원인은 다음 `Step`이 돌려준다.
- **확장 지점**(도구 부품이 루프를 고치지 않고 얹게): 창 추가·제거 통지, 창마다 프레임 hook(입력 뒤·그리기 전), 데스크톱 좌표의 창 찾기(`WindowAt`), 창 끌기 그림(`DragImage`) 갱신 hook. 독의 떠 있는 창(33.6절)이 이것을 쓴다. 이번 범위에서 창을 넘는 끌기는 독 탭 끌기(`DockWindowController`)뿐이다. 29장의 일반 끌어 놓기(Outliner 항목을 다른 창으로 등)는 지금처럼 한 Application 안에서만 되고, 창을 넘는 일반 drag는 후속 단계(WH4 — 창 사이 drag 세션 전달)다.

### 33.6 독 창 제어(ToolElements — DockWindows의 독 전용 부분)

`ToolElements/Docking/DockWindowController`가 `UiWindowSet` 확장 지점 위에서 탭을 창 밖으로 끌어 새 OS 창으로 띄우기(`FloatTab`), 다른 창의 독 영역 찾기(`FindArea`), 떠 있는 창이 닫힐 때 탭 되돌리기(`ReturnTabs`), 탭 끌기 미리보기 그림(`UpdateDragImage`)을 한다. 지금 `DockWindows`의 그 함수들을 옮긴다. 독(ToolElements)이 Developer라서 Runtime 모듈인 창 호스트에 둘 수 없기 때문이다.

### 33.7 엔진 없는 UI 렌더(StandaloneUiRendering)

엔진 렌더러 없이 UI만 그리는 프로그램(UiDemo, Rocks Lens, 장면이 붙기 전의 Strata)을 위한 묶음이다(지금 `DemoShaderHost`·`OpenDemoShaders`·`DemoLaneProcessor`).
- 엔진 셰이더 호스트 붙이기 → 엔진 모듈 묶음 시작 → Freeze, 장치마다 `EngineRenderResources`로 UI 셰이더 집합 열기, `RenderLaneProcessor` 구현(시작 때 `UiLaneRenderer` 준비, 정지 때 해제), lane 펌프.
- Release에는 개발 셰이더 공급자가 없어 셰이더 집합을 열 수 없다(지금 UiDemo와 같다 — 쿠킹된 셰이더 라이브러리를 읽는 경로는 쿠킹 단계 몫).
- 엔진 렌더러를 쓰는 프로그램(Sandbox, 장면이 붙은 Strata)은 이것 대신 엔진 lane에 `UiLaneRenderer`를 단다.

### 33.8 UiDemo 전환

- UiDemo는 `Demo*` 서비스·셰이퍼·렌더 묶음과 `DockWindows`를 지우고 `UiWindowSet` + `DockWindowController` + `FontTextShaper` + `StandaloneUiRendering`을 쓴다. 갤러리(`GalleryWindow`)·견본 탭은 그대로다.
- self-test 경로를 그대로 둔다: `Main.cpp`의 `SelfTestExitCode`(255 넘는 번호를 로그로 남기고 종료 코드를 255로 자름 — 31.2절)와 `VerifyGallery` 흐름, 16.8절 표의 갤러리 self-test 번호 전부(다른 장이 계속 예약한다 — 번호를 이 장에 베끼지 않는다).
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

UiDemo 편집 구간은 둘로 나눈다(rocks-51 합의): WH1 시작 ~ WH1 push, WH2 시작 ~ WH2 push. 각 구간의 시작·끝을 알리고, 그 사이에는 UI 세션이 UiDemo를 편집할 수 있다. 창 호스트 쪽이 `Gallery/*`에 하는 일은 include·형식 이름 치환뿐이므로, 그 치환 커밋이 들어간 뒤에는 구간 안에서도 UI 세션이 `Gallery/*`를 편집해도 된다.

### 33.11 개정 기록

| 개정 | 내용 |
|---|---|
| 1 | 초안 |
| 2 | rocks-51 리뷰 10건: self-test 번호는 16.8절 표 전체, 편집 구간 둘로 나눔과 `Gallery/*` 치환 뒤 편집 허용, 스타일 집합 소유(UiWindowSet)와 Application별 등록부 참조, 테마·앱 배율 전파 지점, 공유되는 것은 `BindingManager`이고 `CommandList`는 창·패널마다, 시계 주입과 `Step` 순서 고정, 창을 넘는 일반 drag는 후속(WH4), TSF COM STA 초기화 책임, CJK 대체 글꼴을 받는 입력 형식(`CompositeFontSpec`), 접근성 브리지는 범위 밖 |
| 3 | WH2 구현 기록(33.12절): listener 확장 지점, `Standalone*` 이름, 공개 의존·LoadingPhase, WH3로 넘긴 항목 |
| 4 | http-web-image 병합(33.13절): 백그라운드 갱신 hook, 창마다 OS 파일 드래그 처리기, 독 없는 독립 창(프로젝트 설정) |
| 5 | CJK 대체 글꼴(33.14절): DroidSansFallback 시험 글꼴, 대체 typeface 교체, 박스 그리기·블록·전각 보조 typeface, ToolFontSet 시험, 갤러리 행 |
| 6 | 창 제목 바꾸기·주 창 닫기 guard(33.15절 — Rocks Strata 24장 세부 9) |
| 7 | 프레임 갱신 hook `SetFrameUpdate`(33.16절 — Rocks Strata 28장 ST5f3 진행 창) |
| 8 | 막는 작업의 모달 프레임 `PumpModalFrame`(33.17절 — Rocks Strata 28장 ST5f4 UI 펌프) |
| 14 | 독 영역 탭 줄 숨김(33.20절)·창별 주 메뉴(33.21절) — Rocks Strata MaterialEditor 5.3·5.7절 |
| 15 | 33.21절 구현(Rocks Strata ME1b1): 상태 글, 4에 공장이 창 밖에 만든 것의 수명(Add 실패·창 빼기 때 부르는 쪽이 버림), 5에 시험 이름 |
| 16 | 그리기 앞 갱신 hook `SetPreDrawUpdate`(33.22절 — Rocks Strata 37장 ST9b1 STD199 레벨 viewport 장면 프레임) |
| 28 | 33.28절: 실행 중에 없애는 탭(`UnregisterTab`), 배치에 저장하지 않는 탭(`SetTabPersistent`), 등록한 이름 바꾸기(NodeGraph GD-V177) |
| 27 | 33.27절: 모달이 아닌 자식 창 서비스 `ChildWindowService`와 요소용 `ChildWindow`(RocksStrata 29.08e의 떨어진 곡선 창) |
| 26 | 33.12절: 같은 차례에 열린 모달이 막은 창의 닫기 요청은 묻지 않고 지운다. 닫기를 프레임 뒤로 옮긴 개정 25 때문에, 물음 창이 떠 있는데 뒤 창이 닫힐 수 있었다 |
| 25 | 33.12절: 닫기(`ShouldCloseWindow`·`OnWindowClosing`)를 그 차례의 프레임을 낸 뒤에 다룬다. 전에는 창을 기록하고 제출하기 전에 불러, 에셋 편집기 창을 닫으면 마지막 프레임이 놓은 UI 머티리얼을 가리켰다 |
| 24 | 33.26절: 탭 모양 `DockTabLook`, `SetTabNameHidden`, 창 명령 목록의 범위, 가려진 영역에는 탭을 놓지 않음(RocksStrata 43.4.4절) |
| 23 | 33.24절 1: 떠난 창의 독 영역을 집 영역의 할당자로 만든다. 편집기 모듈은 저마다 할당자가 있어, 제어의 할당자로 만들면 에셋 편집기 창의 탭이 하나도 떠나지 못했다(`WrongContext`) |
| 22 | 33.25절 리뷰 반영: 기록은 새것이 앞이라 저장한 문서에서도 탭이 마지막에 있던 창의 것이다. 열려 있던 탭을 모두 모르는 창도 부른 탭을 그 자리에 연다. 자리를 잃은 탭과 빈 창은 기록하지 않는다. 되살릴 창은 `Step` 맨 앞(`UiWindowSetListener::OnStepBegin`)에서 연다. `CloseFloatingWindows`는 기억한 창도 잊는다 |
| 21 | 떠 있는 창의 자리(33.25절 — UE `FTabManager`의 접힌 영역): 닫은 창을 그 자리에 다시 열고, 띄운 채 끝낸 창을 다음 실행에 되살린다. 배치 문서에 `floating`을 더한다 |
| 20 | 33.24절 리뷰 반영: `ShowInGroup`(창을 만들거나 앞으로 내지 않음), 떠난 창을 닫을 때 치던 값 확정, 끝내기 요청에는 떠난 창을 남김. 33.19절 1에 등록하지 않은 탭을 뺄 때의 순번. 6.2절에 닫힌 자리만 남는 배치 |
| 19 | 집(home)과 탭 묶음(33.24절 — MeshEditor 12.3절 MX4a, 에셋 편집기 창의 탭도 창 밖에 띄운다). 닫힌 자리를 배치에 저장한다(33.19절 1, 문서 형식 3) |

### 33.12 구현 기록(WH2)

- 파일: `UiWindowHost/Window/UiWindow.h`·`UiWindowSet.h`·`UiWindowSetListener.h`·`FrameStats.h`(UiDemo에서 이동), `UiWindowHost/Rendering/StandaloneShaderHost.h`·`StandaloneUiLaneProcessor.h`(33.7절 묶음 — UiDemo `DemoShaderHost`·`OpenDemoShaders`·`DemoLaneProcessor`), `UiWindowHost/WindowHostLog.h`(`LogUiWindowHost`), `ToolElements/Docking/DockWindowController.h`, `ToolElements/ToolElementsLog.h`(`LogToolElements`).
- 확장 지점은 `UiWindowSetListener`(`AddListener`)다: `OnStepBegin`(33.16절 3), `OnWindowAdded`, `OnWindowArranged(창, 버퍼)`(배치 뒤·표면 기록 전 — 창 안에 끼운 다른 화면이 자기 텍스처의 pass를 창의 것보다 앞에 쌓는다. 최소화한 창은 부르지 않는다. Strata의 게임 화면이 쓴다), `OnTexturesUploaded(올리기 전 값)`(글리프와 아이콘을 올린 직후 — 끼운 화면의 `SurfaceRecorder`가 이 올리기를 내용 변경으로 세지 않게 한다, 53.10.8절 4항), `OnWindowFrame(창, visible)`(영역 지도 게시 뒤·그리기 목록 갱신 전, 크기 조절 중 그리기 포함 — 끌기 그림 갱신이 쓴다), `ShouldCloseWindow`(독은 탭이 빈 떠 있는 창), `OnWindowClosing(창, closeRequested)`(둘 다 그 차례의 프레임을 렌더러에 낸 뒤 부른다 — 내용을 놓는 listener가 제출 전에 불리면 이미 기록한 batch가 놓은 머티리얼을 가리킨다, 개정 25. 그 차례에 열린 모달이 막은 창이면 OS의 닫기 요청은 지우고 묻지 않는다, 개정 26. 실패하면 Step은 닫기 요청을 지우고 참을 돌려주며 — 물음 창을 열었을 수 있어 Run이 바로 다시 돈다 — Run 끝은 오류), `OnWindowRemoved`. 데스크톱 좌표의 창 찾기는 독 컨트롤러가 자기 항목으로 한다(`WindowAt`는 두지 않았다 — 쓰는 곳이 생기면 더한다).
- `Step`은 기다리지 않는다. `Run`이 그린 것이 없을 때 다음 타이머 마감까지 기다린다. 주 창은 첫 `Add`다. 스포이드 커서 그림은 `SetWindowImages`로 받아 `Add`가 창마다 건다(UiDemo `ApplyEyeDropperCursor` 삭제).
- 탭 띄우기 실패는 이제 `LogToolElements` 경고로 남는다(전에는 조용히 원래 창에 남았다). 창 루프 오류는 UiDemo가 종료 코드 9와 함께 Error로 남긴다.
- WH2 리뷰(권장 2·참고 5) 반영: Step 시작에서 제출 버퍼 비움, listener·창 반복을 자리 index로, 남은 listener·주 창 Remove·빈 창 Add를 크게 알림, 탭 되돌릴 곳은 `IsPrimary` 창.
- 확인: UiDemo `--self-test` 0, `--snapshot` 12장이 전환 전 HEAD(79dbfa0e5) 빌드와 바이트 단위로 같다. 창 모드 기동·frame-stats 정상. 탭을 창 밖으로 끌어 띄우기·되돌리기는 사람 확인 항목이다.
- WH3로 넘긴 것: 테마·앱 배율 전파(`SetTheme`·`SetApplicationScale`), 공유 `BindingManager`, 주입 시계, 33.9절 CPU 시험, 정책 경로. 그리고 `Standalone*` 묶음을 별도 모듈로 나눌지(지금은 RenderBase·ModuleLoader가 공개 의존이라 창 호스트만 쓰는 게임 모듈에도 전파된다 — WH2 리뷰 참고 7). UiDemo는 지금 이것을 쓰지 않아 동작 차이가 없다.
- ST3a(Strata 뼈대 — RocksStrata 16장) 보강: `StandaloneShaderHost`를 두 단계로 나눴다(생성자 = 호스트 붙이기 + 엔진 모듈 묶음 시작, `Freeze()` = 등록 닫기 — 그 사이 동적으로 적재한 모듈이 셰이더 타입을 등록한다). 엔진 공용 UI 그림 등록 `RegisterEngineUiImages`(엔진 폴더 `Content/Ui/Icons` SVG + 계산 그림)를 `UiWindowHost/Rendering`에 두고 UiDemo `RegisterDemoIcons`·Strata 셸이 함께 쓴다(비공개 의존 HostConfig).

### 33.13 http-web-image 병합으로 더한 것(2026-12-04, 개정 4)

사용자 브랜치 `feature/http-web-image`가 옛 UiDemo `DockWindows`에 더한 기능을 WH2 구조로 옮긴다. 창 호스트에는 일반 기능만 두고, 갤러리 규칙(어느 독 영역이 파일을 받는지)은 UiDemo가 정한다.

- **백그라운드 갱신** `UiWindowSet::SetBackgroundUpdate(Delegate<bool()>)`: `Step` 맨 앞에서 부른다(원격 이미지 완료 반영 — `RemoteImagePresenter::Pump`). 참이면 아직 끝나지 않은 비동기 작업이 있다는 뜻이고, `Run`의 유휴 대기 상한을 `BackgroundUpdateMilliseconds`(16)로 줄인다(작업 스레드가 메시지 대기를 깨우는 통지는 원격 이미지 서비스에 없다 — 생기면 `platform::WakeMessageWait`로 바꾼다).
- **OS 파일 드래그** `UiWindowSet::SetOsFileDragEnabled(bool)`(36.10절 DT3 — 앞의 앱 처리기 `SetOsFileDragHandler`를 대신한다): 켜면 `Add`가 창마다 OS drop·drag 처리기를 건다(지원하지 않는 플랫폼의 Unsupported는 그대로 둔다 — 기능이 꺼진다, 다른 오류는 Add 실패). 단계는 그 창 Application의 외부 끌기로 간다 — Enter `BeginExternalDrag`, Over `UpdateExternalDrag`, Leave `LeaveExternalDrag`, Drop은 경로를 연산(`OsFileDragOperation::SetPaths`)에 넣고 `DropExternalDrag`(드롭만 오는 `WM_DROPFILES` 경로는 그때 세션을 연다). 받는 요소가 `OnDragOver`·`OnDrop`으로 판정하고, 받아들임이 OS 효과다(복사만). 끝 신호는 세션마다 한 번이다(PlatformWindow `OsFileDragSession` — 36.9절). OS 드래그는 모달 루프라 `Step`이 돌지 않으므로, 루트의 하위 그리기 revision이 바뀌었거나 세션이 시작·끝났거나 받아들임이 바뀌었을 때만 live resize와 같은 도우미로 그 창만 바로 그린다(이 도우미는 백그라운드 갱신도 부른다). 요소 콜백 안에서 그 창을 `Remove`하면 다음 `Step`으로 미룬다. 켬을 Add 뒤에 바꾸면 이미 있는 창에는 걸리지 않는다(창을 더하기 전에 부른다).
- **독립 창**: 독 연결(`DockWindowController::Attach`) 없이 `Add`한 창은 탭 띄우기·창 사이 탭 끌기 대상이 아니다(옛 `standalone` 표지 대신). UiDemo 프로젝트 설정 창이 이것이다 — 열려 있으면 다시 열기가 그 창을 앞으로 가져오고, 닫히면 `OnWindowRemoved`로 잊는다. OS 파일 드래그는 UiDemo 처리기가 독립 창을 받지 않는다(옛 동작).
- 확인: UiDemo `--self-test`, 스냅샷, 창 모드에서 파일 끌기 후보 표시는 사람 확인 항목이다.

### 33.14 CJK 대체 글꼴(UW 마지막 — 개정 5)

33.4절의 "UI 작업 끝의 CJK 대체 글꼴"이다. 지금 도구 글꼴의 대체 typeface는 NanumGothic이라 간체자 등 대부분의 중국어와 가나가 .notdef로 그려진다.

1. **UE 대응**: UE 기본 합성 글꼴의 대체 typeface는 DroidSansFallback이다(`LegacySlateFontInfoCache.cpp` 125–127행). "Roboto에 없는 글리프의 명시 대체" 보조 typeface가 박스 그리기·블록 요소·반각/전각 형태 구간에 같은 파일을 쓰고(129–136행), 에디터 전용 간체 중국어(`zh-Hans`) 보조도 같은 파일이다(189–216행). 4.2절 글꼴 항목과 같다.
2. **데이터**: `Engine/Source/ThirdParty/TestFontDroidSansFallback`(kind = data, 제품에 싣지 않음)이다. AOSP platform/frameworks/base 태그 android-4.4_r1의 `data/fonts/DroidSansFallback.ttf`와 `NOTICE`(Apache-2.0)를 gitiles `?format=TEXT`(base64)로 받아 풀었다 — `TestFontDroidSansMono`와 같은 출처·방법이다. 3,939,852 byte, SHA-256 `05d71b179ef97b82cf1bb91cef290c600a510f77f39b4964359e3ef88378c79d`. 덮는 범위(fontTools 4.63.0으로 cmap 측정): CJK 통합 한자 20902/20992, 히라가나 90/96, 가타카나 91/96, 한글 음절 11172/11184, 박스 그리기 113/128, 반각/전각 164/240.
3. **구성**(`ToolFontSet`):
   - 대체 typeface: NanumGothic → DroidSansFallback(UE와 같다).
   - 보조 typeface: 한글 NanumGothic(그대로 — culture 없이 늘 쓴다. UE는 에디터 `ko`에서만 쓰지만 도구는 문화권과 관계없이 나눔고딕으로 그린다. 게임 runtime 한국어 보조는 4.2절대로 엔진 기본 글꼴 에셋 때 정한다), 아랍어 Noto Naskh(그대로), 새로 박스 그리기 U+2500–257F·블록 요소 U+2580–259F·반각/전각 U+FF00–FFEF에 DroidSansFallback(UE 129–136행).
   - (UI 툴킷 49장 UO2c) 한글 보조는 UE 에디터 `ko` 보조와 같은 typeface 10개 배치로 NanumGothic Regular·Bold·ExtraBold를 쓰고, 보조 순서는 UE처럼 명시 대체 → 아랍 → 한글이다. 아랍 구간에 Arabic Mathematical Alphabetic Symbols를 더한다. 구성은 `ToolFontSet::Layout()`이 표로 낸다. UE는 우선 culture가 아닌 culture 보조를 빼므로(`FontCacheCompositeFont.cpp` 256행) 영어 UE 에디터는 한글을 대체 typeface(DroidSansFallback)로 그린다 — Rocks 도구는 culture와 관계없이 나눔고딕으로 그린다(의도한 차이). 같은 파일·hinting·거리장 설정의 face는 조합 글꼴이 하나만 열어 함께 쓴다(UE FFontData 같음 공유와 같다 — 한글 10개 entry가 face 셋을 쓴다).
   - CJK 한자·가나·CJK 기호는 대체 typeface가 받는다. UE `zh-Hans` 보조도 같은 파일이라 결과가 같으므로 따로 보조로 두지 않는다. 일본어 GenEiGothicPro(UE 에디터 `ja`)는 들이지 않는다 — 에디터 전용이고 원본이 크다. 엔진 기본 글꼴 에셋(글꼴 설계 FT3)에서 다시 정한다.
4. **시험**: UiDemo `--self-test`가 글꼴 준비 직후 `ToolFontSet::Spec()`을 새 backend로 풀어 고른 face의 family와 glyph를 본다(`ToolFontSelfTest.cpp`, 실패 294 — 16.8절). `ToolFontSet` 단위 시험으로 두지 않는 까닭: 텍스트 라이브러리 초기화(ICU 데이터)는 프로세스에 한 번이고 시험 실행기의 다른 글꼴 시험이 자기 버퍼로 먼저 초기화한다 — 이 객체의 버퍼로 초기화하면 수명이 맞지 않는다. '中'·'汉'·'あ'·'ア'은 DroidSansFallback(glyph ≠ 0), '─'·'Ａ'는 보조 DroidSansFallback(Roboto에 있어도 구간이 이긴다), '한'은 NanumGothic, 'A'는 Roboto다.
5. **갤러리**: Text 탭 Script 묶음에 "Chinese (DroidSansFallback)"·"Japanese kana (DroidSansFallback)"·"Box drawing, fullwidth (DroidSansFallback)" 행을 더한다. push 전에 `--snapshot` 화면을 직접 본다.
6. **영향**: Rocks Strata(`EditorFramework`)도 `ToolFontSet`을 쓰므로 대체 글꼴이 그쪽에도 바뀐다 — push 뒤 공지한다.

### 33.15 창 제목 바꾸기와 주 창 닫기 guard(개정 6)

Rocks Strata가 열린 레벨 이름과 저장 상태를 창 제목에 보이고(`Rocks Strata - Main*`) 저장하지 않은 레벨이 있으면 창 닫기 전에 묻는다(RocksStrata 24장 STD67·세부 9).

1. **`UiWindowSet::SetTitle(UiWindow& window, const Text& title)`**: 창이 쥔 제목을 바꾼다(복제). 직접 그린 테두리면 제목 막대 레이블을 `TitleFactory`로 새로 만들어 `WindowTitleBar::SetTitle`로 넣고, OS 제목은 다음 Step이 그 창의 언어로 풀어 넘긴다(풀린 revision을 지운다 — 같은 글자면 넘기지 않는 규칙은 그대로). 무효 Text면 막대 제목을 비우고 OS 제목은 건드리지 않는다. 오류: 이 집합의 창이 아님 NotFound, 레이블 만들기 오류(제목은 바뀐 채 — 막대만 옛 글자). UE `SWindow::SetTitle`.
2. **`UiWindowSet::SetCloseGuard(Delegate<bool()> guard)`**: `Run`이 주 창 닫기 요청을 보면 guard를 부른다. 참이면 루프를 끝내고(지금과 같다), 거짓이면 닫기 요청을 지우고 계속 돈다 — guard가 물음을 열고 답에 따라 `RequestClose`를 다시 부른다. 비우면 묻지 않는다. guard는 그 Step 밖에서 불리므로 창을 더해도 된다(모달 물음). `Step`만 부르는 호스트는 스스로 본다. UE `SWindow::SetRequestDestroyWindowOverride`(MainFrame `FMainFrameHandler::CloseRootWindowOverride` → `CanCloseEditor`).
3. **시험**: UiDemo 창 시험(가짜 창)에 제목 바꾸기(막대 레이블 글자·OS 제목이 다음 Step에 바뀜)와 guard(거짓이면 닫기 요청이 지워지고 Run이 계속, 참이면 끝남)를 더한다.

### 33.16 프레임 갱신 hook(개정 7)

Rocks Strata 진행 창(RocksStrata 28장 STD102 — ST5f3)은 hub 스냅샷을 보고 모달 창을 열고 닫는다. 스냅샷은 백그라운드 갱신(33.13절)이 당기지만 그 hook은 live resize·OS 파일 끌기의 바로 그리기(OS 모달 루프 안)에서도 불려 창을 더하거나 빼면 안 된다. 창 집합 변경이 안전한 한 지점을 따로 둔다.

1. **`UiWindowSet::SetFrameUpdate(Delegate<void()> update)`**: `Step` 맨 앞, 백그라운드 갱신 바로 뒤에 한 번 부른다(OS 메시지 처리·미룬 Remove·창 갱신 전). 바로 그리기(`RenderNow`)에서는 부르지 않는다. 안에서 창을 더하거나(`Add`·`AddModalWindow`) 모달을 닫아도(`CloseModalWindow`) 된다 — 더한 창은 같은 Step에서 갱신되고, 닫은 모달은 같은 Step의 미룬 Remove가 뺀다. 잡은 대상은 집합보다 오래 산다. 비우면 부르지 않는다. UE는 `FSlateApplication::Tick` 앞 게임 스레드 Tick(`FEngineLoop::Tick` → 에디터 `Tick`)에서 창을 여닫는다 — Rocks는 창 집합이 루프를 쥐므로 hook으로 그 자리를 준다.
2. **시험**: 모달 시험(가짜 창)에서 hook이 Step마다 한 번 불리고, 안에서 연 모달 창이 같은 Step에 더해져 내용 크기로 보이며, 안에서 닫은 모달이 같은 Step에 빠진다. OS 파일 끌기 시험에서 바로 그리기는 백그라운드 갱신만 부르고 프레임 갱신은 부르지 않는다.
3. **`UiWindowSetListener::OnStepBegin()`**(개정 22): 같은 자리의 listener판이다. 프레임 갱신 hook 바로 뒤에 등록한 차례로 부르고, 안에서 할 수 있는 일도 1과 같다. 독 창 제어가 되살릴 떠 있는 창을 여기서 연다(33.25절).

### 33.17 막는 작업의 모달 프레임(개정 8)

UI 스레드에서 도는 막는 작업(레벨 저장처럼 UI 상태를 만지는 명령 — RocksStrata 28장 STD103)은 Step으로 돌아오지 않는다. 진행 hub의 UI 펌프(ProgressReporting 6.3절 — 진행 보고가 0.2초마다 UI 스레드에서 부른다)가 그 사이 진행 창을 그리고 Cancel을 받게 한다. UE는 `FSlowTask` → `FFeedbackContextEditor::ProgressReported` → `FSlateApplication::Get().Tick()`(모달 창이 있으면 그 창만 입력)이다.

1. **`Result<bool> UiWindowSet::PumpModalFrame()`**: 모달 한 프레임을 돈다. 그린 창이 있으면 참이다.
   - 아무 일도 하지 않고 거짓: 주 창이 없음, 모달 프레임 안(재진입), 바로 그리기 안(live resize·OS 파일 끌기의 `RenderNow`), 시스템 모달 task 중.
   - 순서: 모달 프레임 갱신 hook(3 — 창을 여닫는 자리. 프레임 갱신 hook(33.16절)과 백그라운드 갱신은 부르지 않는다 — 부르는 쪽이 이미 상태를 당겼다) → 맨 위 모달이 없으면 거짓(입력을 막을 수 없어 그리지 않는다 — 막는 작업이 1초 안에 끝나면 화면을 건드리지 않는다) → `platform::PumpMessages` → 창마다: 맨 위 모달은 Step과 같이 갱신(입력·배치·그리기)하고 내용 크기 맞춤·보이기·닫기 요청을 처리한다. 다른 창(막힌 창)은 대기 입력만 가져와 사용자 입력은 버리고(누름이면 모달을 앞으로), 창 상태 이벤트(`FocusLost`·`PointerCaptureLost`·`MouseLeave`·`TextInputMethod`)는 그 창에 쥐어 두었다가 다음 Step 갱신 맨 앞에 넣는다 → 지역 버퍼로 한 번에 제출.
   - 막힌 창은 배치·그리기를 하지 않는다(UE와 다르다): 막는 작업은 보통 그 창의 입력 처리 안(Step의 창 갱신 → 명령)에서 돌아 그 창의 입력 상태·대기 큐·소비 표시가 바깥 호출 중이다. 다시 갱신하면 바깥이 쥔 배열이 바뀐다. OS 합성기가 마지막 그림을 유지하고, 크기 바꿈은 작업 뒤 Step이 반영한다.
   - 창 닫기·미룬 Remove·닫기 guard·listener 닫기 판정·시스템 모달 task는 돌지 않는다(다음 Step). 모달 프레임 갱신 hook이 닫은 모달은 그 창을 건너뛴다. 맨 위 모달이 지금 갱신 중이면 그 창도 건너뛴다(3).
   - 오류: 모달 창 갱신·제출 오류는 그 오류(호출자가 Warning — 막는 작업은 계속된다).
2. **시험**: 모달 시험(가짜 창)에서 모달이 없으면 거짓이고 주 창 입력이 남아 다음 Step에 간다. 모달이 있으면 모달 입력만 처리되고 주 창 누름은 버려진다(모달 프레임이 주 창 대기 입력을 비우고, 모달이 닫힌 뒤 Step에도 오지 않는다). 모달 단추 콜백 안에서 다시 부르면 거짓이다. 모달 프레임 갱신 hook이 모달 프레임 안에서 연 모달이 그 프레임에 갱신된다(프레임 갱신 hook은 불리지 않는다). 주 창 단추 콜백(Step 안)에서 모달을 열고 모달 프레임을 돌아도 바깥 Step이 이어진다.

3. **모달 프레임 갱신 hook과 갱신 중인 모달(개정 13, Rocks Strata ST5f 리뷰).**
   - `UiWindowSet::SetModalFrameUpdate(Delegate<void()>)`: 모달 프레임 맨 앞에서만 부른다(막는 작업 중 창을 여닫는 자리). 비우면 부르지 않는다. 프레임 갱신 hook(33.16절)은 모달 프레임에서 부르지 않는다 — 호스트는 그 hook에 창 Tick·원천 감시·자동 저장 같은 프레임 일을 두므로 막는 작업 안에서 다시 돌면 재진입이다. UE도 슬로 작업 중에는 `FSlateApplication::Tick`만 돌고 에디터 Tick은 돌지 않는다. 두 hook에 같은 일을 걸어도 된다(Strata는 `SyncWindow`를 둘 다에 건다).
   - 맨 위 모달이 지금 갱신 중이면(Step의 그 창 갱신 — 입력 콜백 안에서 막는 작업이 돎) 그 창은 이번 모달 프레임에 갱신하지 않는다. 막힌 창을 갱신하지 않는 것과 같은 까닭이다(바깥 호출이 그 창 입력 배열을 쥐고 있다). 창마다 `updating_` 표지를 Step 갱신이 켜고 끈다.
   - 시험: `UiWindowHost_ModalFrameOpensFromFrameUpdateInsideStep`(모달 프레임 갱신 hook만 불림), `UiWindowHost_ModalFrameSkipsTheModalBeingUpdated`(모달 단추 콜백 안의 모달 프레임이 그 모달을 갱신하지 않음).

### 33.18 창 목록(개정 9)

Rocks Strata Element Tree(RocksStrata 28장 STD105 — ST5f5)가 셸 창 하나를 골라 Element 트리를 본다. 창 집합은 창을 slot으로 쥐고 주 창만 내보여 바깥에서 창을 셀 수 없었다.

1. **`Result<void> UiWindowSet::CollectWindows(Array<UiWindow*>& out)`**: out을 비우고 집합의 창을 넣는다 — 주 창 먼저, 나머지는 집합 slot 순서(떠 있는 독 창·모달 창 포함, 닫기를 기다리는 창도 빠지기 전까지 든다). 포인터는 다음 창 빼기(Step의 미룬 Remove·`Remove`)까지만 유효하다 — 더 오래 쥐려면 다음에 다시 모은 목록과 주소로만 비교한다. 오류: 할당 실패(out은 그때까지 넣은 창). UE `FSlateApplication::GetTopLevelWindows`.
2. **시험**: 모달 시험(가짜 창)에서 주 창과 모달 창이 주 창 먼저 들고, 모달을 닫은 Step 뒤에는 주 창만 남는다.
3. **소멸 중인 창은 목록에 없다(개정 10, ST5f6).** 창 빼기(`RemoveAt` — `Remove`·미룬 Remove·집합 소멸)는 창을 slot에서 먼저 꺼내(slot 비움) 그 뒤에 부순다. 그래서 창 소멸 중(그 창 내용 Element 소멸자 — 예: Element Tree 본체가 강조를 지울 때) `CollectWindows`·`Primary`는 그 창을 내지 않는다(전에는 slot 안에서 부숴 소멸 중인 창이 목록에 들었다). 시험: 모달 창 내용 Element 소멸자가 `CollectWindows`를 불러 그 모달이 없고 주 창만 있음을 본다(모달을 닫은 Step).

### 33.19 닫힌 자리와 새 창 열기(개정 11)

Rocks Strata 20.12절(STD167–STD169)의 UE `FTabManager::InvokeTab` 규칙(열린 탭 앞으로 → 닫힌 자리 되살림 → 새 창)을 독 영역과 독 창 제어가 받친다.

1. **`DockManager` 닫힌 자리**(UE `ETabState::ClosedTab`): 닫힌 탭은 닫힌 묶음을 기억하고, 닫은 적이 없는 탭은 선언한 자리를 쓴다. 선언은 기준 탭 id·side·몫(`SetClosedPlace`)이거나 영역 가장자리·몫(`SetClosedEdge`)이다.
   - `CloseTab`은 묶음을 트리에서 빼지 않는다(개정 18 — UE와 같다). 묶음은 비어도 남아 자리와 몫을 지키고, 화면 자리는 옆 가지가 다 쓴다(탭을 모두 접은 묶음과 같은 배치 — RocksStrata 44.4.4절). 다시 열면 그 묶음의 원래 순번으로 돌아온다(접은 탭과 같은 순번 규칙). 그래서 어떤 순서로 닫고 열어도 배치가 그대로다. 개정 17까지는 묶음을 빼고 형제 가지의 첫 묶음만 기억해서, 옆에 묶음이 둘 이상이면 뷰포트를 닫았다 열 때 Inspector가 아래로 밀려났다.
   - 묶음은 열린 탭·접은 탭·닫힌 탭이 모두 떠나면 트리에서 빠진다. 닫힌 탭이 떠나는 때는 다시 열 때(다른 곳에 붙일 때 포함), 다른 영역으로 옮길 때, `SetClosedPlace`를 다시 부를 때, 배치를 되살릴 때다. 닫힌 탭마다 묶음이 많아야 하나라 트리는 등록한 탭 수를 넘어 자라지 않는다.
   - `Result<void> SetClosedPlace(StringView id, StringView relativeTo, DockSide side, float share)`: 기본 배치 선언이다(기준 탭은 아직 등록되지 않아도 된다). 오류: 탭 생성 중 Busy, 모르는 id NotFound, 빈 relativeTo·자기 자신·side 범위 밖·몫이 0.05–0.95 밖 InvalidArgument.
   - `Result<void> SetClosedEdge(StringView id, DockSide side, float share)`(개정 29): 기준 탭 없이 영역 가장자리를 닫힌 자리로 선언한다. 열면 `DockAtEdge`처럼 지금 트리 전체 옆에 붙는다. 같은 쪽 가장자리를 선언한 탭이 지금 그 가장자리에 있으면(그 묶음 위의 같은 방향 분할이 하나 이상이고 모두 그 쪽 가지다) 그 묶음에 함께 든다. 가장자리는 늘 있으므로 `CanRestoreTab`은 참이다. 한 탭의 선언은 하나라서 `SetClosedPlace`와 `SetClosedEdge` 가운데 나중에 부른 것이 남는다. 오류: 탭 생성 중 Busy, 모르는 id NotFound, Center·side 범위 밖·몫이 0.05–0.95 밖 InvalidArgument.
   - 보이는 탭이 하나뿐이면 그 탭을 자기 영역 안에 끌어 놓을 자리는 없다. 화면에 없는 묶음의 둘레로 옮겨 배치가 몰래 바뀌는 것을 막는다.
   - `bool CanRestoreTab(StringView id) const`: 닫힌 탭에 닫힌 묶음이 있거나, 선언한 자리의 다른 탭이나 기준 탭이 이 트리에 묶음을 가지면 참이다(그 탭이 닫혀 있어도 된다).
   - `OpenTab`: 닫힌 탭이면 (1) 닫힌 묶음에, (2) 없으면 같은 자리를 선언한 탭의 묶음에 Center로, (3) 아니면 기준 탭 묶음 옆 side(몫)나 선언한 가장자리에, (4) 모두 없으면 첫 묶음에 연다.
   - 같은 자리 합류(2)의 탭은 지금도 그 자리에 있는 탭만이다(개정 12): 그 탭 묶음의 부모 분할이 side 방향(Left·Right는 가로, Top·Bottom은 세로)이고, 그 묶음이 side 쪽 가지(Left·Top은 첫째, Right·Bottom은 둘째)이며, 다른 가지 안에 기준 탭 묶음이 있어야 한다. 사용자가 끌어 다른 곳으로 옮긴 탭은 빠지고, 배치 복원으로 그 자리에 놓인 탭은 든다(상태 표시가 아니라 지금 트리로 본다). UE는 닫힌 탭이 원래 묶음에 ClosedTab으로 남으므로, 같은 자리를 선언한 A를 열어 옮긴 뒤 B를 열면 B는 A를 따라가지 않고 원래 자리(기준 탭 옆)로 열린다.
   - `TransferTabTo`(다른 영역으로 옮김)는 그 탭의 자리를 지운다(다른 트리의 자리라 뜻이 없다). 배치 저장은 닫힌 탭의 묶음과 순번도 쓰고, 복원은 그 탭을 닫힌 채 그 자리에 둔다(개정 19 — UE도 배치에 ClosedTab을 저장한다). 문서에 없는 탭은 닫히고 자리를 잊는다. 등록하지 않아 뺀 탭이 앞에 있으면 접은 탭과 닫힌 탭의 순번을 그만큼 당긴다. 문서 형식은 3이고 1·2도 읽는다(그 문서의 닫힌 탭은 자리가 없다).
2. **`DockWindowController` 창 일**(UE 새 창 `GetAreaForTabId`·`DrawAttention` 대신 앞으로):
   - 아래 함수의 첫 인자는 개정 19부터 집 창이다(33.24절).
   - `Result<void> OpenTabInNewWindow(UiWindow& home, StringView id, Vec2 size)`: 집 창 영역에 등록된 닫힌 탭을 새 떠 있는 창에 연다. size는 독 영역 내용의 논리 크기다(창은 테두리·제목 막대만큼 크다 — `FloatTab`과 같은 셈). 창은 집 창 가운데 점이 놓인 모니터 작업 영역(`WorkAreaAt`) 가운데에 뜨고, 작업 영역보다 크면 그 축을 줄인다. 오류: 집 창이 붙지 않음·탭 모름 NotFound, 이미 열림 AlreadyExists, 크기가 0 이하·유한하지 않음 InvalidArgument, 창 만들기 오류.
   - 떠 있는 창(`FloatTab`·`OpenTabInNewWindow`)은 집 창을 OS owner로 둔다(UE 탭 창은 그 탭 관리자의 부모 창 native child — 집 창 위에 있고 작업 표시줄 단추가 없다).
   - `Result<bool> RevealTab(UiWindow& home, StringView id)`: 그 집의 영역 중 그 탭이 열린 곳에서 탭을 앞으로 하고 그 창을 앞으로(`ShowAndActivate`) 낸다. 열린 곳이 없으면 거짓이다.
   - `bool IsTabOpen(const UiWindow& home, StringView id) const`, `Result<bool> CloseTab(UiWindow& home, StringView id)`: 그 집의 영역 어디든 열린 탭을 보고 닫는다(닫을 것이 없으면 거짓 — 창이 비면 다음 Step에 닫힌다).
   - `Run` 끝(`OnWindowClosing(closeRequested = false)`)에도 떠 있는 창 탭을 닫은 뒤 주 창 영역으로 돌린다(전에는 열린 채 첫 묶음에 붙었다 — 종료 저장 배치에 떠 있던 패널이 주 창에 붙어 들어갔다).
3. **시험**: EngineTests `ToolElements_DockClosedPlace*`(Rocks Strata 20.12절 6 — 개정 12는 `ToolElements_DockClosedPlaceIgnoresAMovedSibling`, 개정 18은 `KeepsTheLayoutInAnyOrder`(네 탭을 닫는 순서 24 × 여는 순서 24)·`KeepsTheTabOrder`(한 묶음 세 탭)·`IsSaved`(개정 19)·`SkipsUnknownTabs`(개정 20)·`LayoutValidatesBeforeReplacing`(개정 19)·`JoinsAClosedSibling`·`IgnoresDragsOfTheOnlyVisibleTab`).

### 33.20 독 영역 탭 줄 숨김(개정 14)

Rocks Strata 머티리얼 에디터(MaterialEditor 5.3절 — ME1a)의 Viewport·Graph 탭처럼 탭 하나 묶음의 탭 줄을 숨긴다. UE 근거: `SDockingTabStack.cpp`(`CanHideTabWell`, `AddTabWidget` 323행), `TabManager.cpp`(JSON 키 `HideTabWell` 347·560행), `Docking.UnhideTabwellButton`.

1. **`Result<void> DockManager::SetHideTabWell(StringView id, bool hide)`**: 탭 `id`가 든 묶음의 숨김을 정한다(묶음 단위 상태 — UE `FTabManager::FStack::SetHideTabWell`). 숨김을 켤 수 없는 묶음이면 InvalidArgument다(아무것도 바꾸지 않는다). 오류: 모르는 id·닫힌 탭 NotFound.
   - `bool CanHideTabWell(StringView id) const`: 묶음의 탭이 하나이고, 떠 있는 창(owner가 있는 독 창)의 왼쪽 위 묶음이 아니다(UE 예외 — 창을 끌 손잡이가 사라진다). 영역이 떠 있는 창인지는 `SetFloatingWindow(bool)`로 독 창 제어가 알린다.
   - `bool IsTabWellHidden(StringView id) const`: 그 묶음이 지금 숨겨졌는지다.
2. **탭이 더해지면 숨김을 끈다**(UE `AddTabWidget` — 보기만이 아니라 상태를 끈다): 끌어 놓기·`Dock`·`OpenTab`·배치 복원으로 숨긴 묶음의 탭이 둘이 되면 그 묶음의 숨김은 거짓이 된다. 묶음이 합쳐지면 받는 쪽 묶음 값을 따른다(합쳐 둘 이상이면 위 규칙으로 꺼진다).
3. **그리기·배치**: 숨긴 묶음은 탭 줄 높이를 내용에 준다. 묶음 왼쪽 위에 작은 삼각형 단추(SVG 아이콘 `Docking/UnhideTabWell`, 툴팁 "Show Tabs")가 내용 위에 겹쳐 있고, 누르면 숨김을 끈다. 숨긴 묶음의 탭 머리는 트리에 노출하지 않는다(탭 끌기 시작 자리 없음 — UE와 같다). 애니메이션은 없다(UE 0.15초 접힘 — 바로 바뀐다).
4. **탭 문맥 메뉴**(새로 둠): 탭 머리를 오른쪽으로 누르면 메뉴를 연다. 항목은 "Hide Tabs"(UE `CollapseTabWell` — `CanHideTabWell`이 참일 때만 켜진다)와 닫기 넷(개정 32 — UE `SDockTab`의 CloseSection: 이 탭, 왼쪽 탭, 오른쪽 탭, 나머지 탭 닫기)이다. Fixed 영역에도 연다(숨김은 배치 변경이 아니다). 메뉴는 영역의 셰이퍼가 있을 때만 연다(없으면 아무것도 하지 않는다). 닫을 수 없는 탭은 건너뛴다.
5. **배치 저장**: 이 키로는 판(`DockLayoutJsonFormat`)을 올리지 않는다(판 2는 사이드바 탭 때문이고, 판 1도 읽는다 — RocksStrata 44.4.4절). 숨긴 묶음에만 선택 키 `"hideTabWell": true`를 쓴다. 읽을 때 키가 없거나 false면 보인다. 키가 있어도 숨김을 켤 수 없는 묶음(탭 둘 이상)이면 무시한다. 옛 배치 파일은 그대로 읽힌다.
6. **시험**: EngineTests `ToolElements_DockHideTabWell*` — 숨김·보임, 단추로 다시 보임, 탭이 더해지면 꺼짐, 탭 둘 묶음 InvalidArgument, 떠 있는 창 왼쪽 위 묶음 `CanHideTabWell` 거짓, 문맥 메뉴 항목 켜짐·꺼짐, 배치 왕복과 키 없는 옛 배치, 숨긴 묶음의 내용이 탭 줄 높이만큼 커짐.

### 33.21 창별 주 메뉴(개정 14)

Rocks Strata 에셋 편집기 창(MaterialEditor 5.7절 — ME1b)은 창마다 제목 막대 왼쪽에 자기 메뉴 막대가 있다(UE 에셋 편집기 창과 같음). 앞에는 주 메뉴가 주 창 전용(`SetMainMenu`)이었다. ME1b1에서 아래를 구현했다(개정 15).

1. **`UiWindowSet::Add(window, content, title, MainMenuFactory&& makeMenu)`**: 넷째 인자가 그 창의 주 메뉴 공장이다(비면 메뉴 없음). 기존 세 인자 `Add`는 빈 공장으로 부른 것과 같다. 주 창은 이 인자가 비면 지금처럼 `SetMainMenu`의 공장을 쓴다(인자가 있으면 그것을 쓴다).
2. **자리**: 직접 그린 테두리(Custom)는 제목 막대 왼쪽, System 테두리는 주 창처럼 내용 위 줄이다(UW7c R11). 메뉴 없는 창의 제목 막대는 그대로다. 두 테두리 모두 창 루트는 팝업 호스트(`Overlay` — Custom은 `WindowChrome`)라, 메뉴 없는 System 테두리 창(macOS의 떠 있는 패널·대화상자)에서도 콤보·문맥 메뉴가 열린다(앞에는 내용이 그대로 루트라 `NotFound`로 열리지 않았다).
3. **가속키**: 창마다 `MenuBar`가 자기 가속키(Alt+글자)를 그 창 명령 목록에 붙이고(`AddWindowAccelerators`) 창을 빼면 뗀다(UW7c R4). 그래서 창 사이 Alt+글자 충돌이 없다.
   - **같은 키면 명령이 이긴다.** 가속키는 붙인 차례와 상관없이 전역 목록과 창 명령 목록이 모두 본 뒤에 받는다. 에디터를 막 켰을 때 Alt+S가 Simulate 대신 Select 메뉴를 열고, 정적 메시 편집기에서 Alt+T가 Tangents 대신 Tools 메뉴를 열던 것을 고쳤다. UE에는 이 가속키가 없어 견줄 규칙이 없다.
   - **꺼진 명령도 가속키를 막는다.** 전역 목록이나 지금 듣는 창 명령 목록에 묶인 키면, 그 명령이 꺼져 있거나 되풀이 입력을 받지 않아도 메뉴를 열지 않는다. 키는 처리 안 됨으로 남는다. 같은 키가 상태에 따라 명령이 되었다가 메뉴가 되지 않게 하기 위해서다. 그래서 F10에 묶인 명령이 있으면 그 명령이 꺼져 있어도 F10으로 메뉴 막대에 가지 못한다.
   - 범위가 보이지 않는 목록과 초점 경로의 꺼진 명령은 막지 않는다.
4. **수명**: 공장은 창을 더할 때 한 번 부른다(주 창 공장 규칙과 같다). 실패하면 `Add`가 그 오류로 실패하고 만든 것을 거꾸로 푼다(listener 알림도 없다). 공장이 성공한 뒤 뒤 단계(제목 막대·표면·창 목록)가 실패해도 그 창의 Application은 함께 사라진다. 공장이 창 밖에 만든 것(Strata `ShellMenuBar`처럼 메뉴 막대를 지어 쥐는 소유자)은 부르는 쪽이 `Add` 실패나 창을 뺄 때 버린다(개정 15).
5. **시험**(EngineTests `UiWindowHost_*`): 두 창에 서로 다른 메뉴가 있을 때 각 창 Alt+F가 자기 메뉴만 연다(`WindowMainMenuAcceleratorsStayInTheirWindow`), 창을 빼면 그 창 가속키가 떨어진다(`RemovedWindowDropsItsMenuAccelerators`), 메뉴 없는 창 제목 막대는 그대로다(`WindowWithoutMenuKeepsItsFrame`), 공장 실패면 창이 없다(`WindowMenuFactoryFailureAddsNoWindow`).

### 33.22 그리기 앞 갱신 hook(개정 16)

Rocks Strata 레벨 viewport(RocksStrata 37장 STD199 — ST9b1)는 장면을 UI 렌더 타깃에 그리고 UI가 같은 프레임에 그 타깃을 읽는다. 장면 프레임은 배치가 viewport 크기를 정한 뒤, UI 프레임 제출 전에 렌더 lane에 가야 한다(lane FIFO — 렌더러 41.3절 VT3 지연 0). 프레임 갱신 hook(33.16절)은 창 갱신 앞이라 이번 배치 크기를 모른다.

1. **`UiWindowSet::SetPreDrawUpdate(Delegate<void()> update)`**: 창마다 갱신(입력·배치·그리기 목록)이 끝난 뒤, 그 프레임 제출(`DrawFrame`) 바로 앞에서 한 번 부른다. `Step`과 바로 그리기(`RenderNow` — live resize·OS 파일 끌기)에서 둘 다 부른다. 그래서 크기를 끄는 중에도 장면이 새 크기로 나온다. 모달 프레임(`PumpModalFrame`, 33.17절)과 창 캡처(`CaptureWindow`)에서는 부르지 않는다. 막는 작업 안에서 장면 프레임이 재진입하지 않게 하고, 캡처는 지난 프레임 그대로를 찍는다.
   - 안에서 창을 더하거나 빼지 않는다(그 일은 프레임 갱신 hook). 그리기 목록은 이미 쌓였다. 안에서 바꾼 요소 상태(무효화)는 다음 프레임에 그려진다.
   - 잡은 대상은 집합보다 오래 산다. 비우면 부르지 않는다. 그리기 목록이 비어도(그린 창이 없어도) 부른다. 장면을 낼지는 hook이 정한다.
   - UE는 `FSlateApplication::Tick` 앞 `FEngineLoop::Tick`이 viewport를 그리고(`UEditorEngine::Tick` → `FViewport::Draw`), 그다음 Slate가 그린다. Slate 배치 크기는 앞 프레임 것이다. Rocks는 같은 프레임 배치 크기를 쓰려고 그리기 앞에 둔다.
2. **시험**(EngineTests `UiWindowHost_*`): OS 파일 끌기 시험에서 `Step`은 프레임 갱신 뒤 그리기 앞 갱신을 한 번 부르고(순서 — 그리기 앞 갱신이 볼 때 프레임 갱신 수가 같다), 바로 그리기도 그리기 앞 갱신을 부른다(프레임 갱신은 부르지 않는다). 모달 시험에서 `PumpModalFrame`은 그리기 앞 갱신을 부르지 않는다.

### 33.23 창 숨김(사람 없는 실행)

`UiWindowSet::SetWindowsHidden(true)`는 self-test·캡처 실행이 창을 화면에 띄우지 않게 한다(Rocks Strata 16.6절).

1. 켜면 모달 창을 숨긴 채 만들고(`WindowDesc::visible = false`), 모달을 보이거나 owner·다음 모달을 앞으로 가져오는 `ShowAndActivate`를 부르지 않는다. 그 전에는 모달이 화면에 떴고, 닫을 때 숨긴 주 창까지 드러났다.
2. 배치·그리기·캡처·입력 막기·닫기 흐름은 그대로다. 이미 보이는 창은 숨기지 않는다 — 창을 더하기 전에 부른다.
3. 창을 직접 만드는 쪽도 숨긴 채 만든다. `DockWindowController`는 `AreWindowsHidden()`을 보고 새 창을 숨긴 채 만들며, `RevealTab`에서 앞으로 가져오지 않고, 창 밖으로 끄는 탭의 미리보기 창(`platform::DragImage`)도 만들지 않는다. Strata의 에셋 창과 Projects 창은 셸이 같은 값을 생성 인자로 넘긴다.
4. 시스템 모달(`PostSystemModal` — OS 파일 대화상자)은 답할 사람이 없어 끝나지 않으므로 Error 로그와 함께 `Unsupported`로 거절한다.
5. 시험(EngineTests): `UiWindowHost_HiddenWindowSetNeverShowsModalOrOwner` — 크기를 정한 모달과 내용에 맞춘 모달을 열고 닫거나 막힌 owner를 눌러도 어느 창도 활성화하지 않고, 시스템 모달은 거절하며, 입력 막기는 그대로다.

### 33.24 집과 탭 묶음(개정 19)

주 창의 패널만이 아니라 에셋 편집기 창의 탭도 창 밖에 띄운다(MeshEditor 12.3절 MX4a). 편집기 창이 둘이면 id가 같은 탭도 둘이므로, 떠 있는 창이 어느 창에서 왔는지를 제어가 안다. UE는 편집기마다 `FTabManager`가 따로 있다.

1. **집.** `DockWindowController::Attach(window, area, opened)`로 붙인 창이 집이다. 거기서 떠난 창(떠난 창에서 다시 떠난 창 포함)은 같은 집을 갖는다.
   - 떠난 창의 영역은 집 영역의 할당자로 만든다(개정 23). 탭은 할당자가 같은 영역 사이에서만 옮겨지는데, 집 영역은 편집기 모듈이 자기 할당자로 만들어 제어의 것과 다르다. 떠난 창은 집보다 먼저 빠지므로 할당자가 먼저 사라지지 않는다.
   - 떠난 창의 OS owner는 집 창이다. 탭은 같은 집의 영역에만 놓인다(UE `FDockingDragOperation::CanDockInNode`). 다른 집의 창 위에 놓으면 새 창이 된다.
   - 탭 id는 집 안에서만 하나다. 33.19절 2의 함수는 집 창을 첫 인자로 받는다. 그 집의 떠 있는 창을 주어도 된다.
   - 떠난 창이 닫히면 탭은 닫힌 채 집 영역의 등록으로 돌아간다. 집 창은 비어도 스스로 닫히지 않는다.
   - 떠난 창이 닫힐 때는 먼저 그 창의 초점을 비워 치던 칸을 확정한다. 닫기 단추와 Alt+F4는 초점을 옮기지 않기 때문이다.
   - 끝내기(`WM_QUIT`)는 모든 창에 닫기를 요청한다. 주 창에도 요청이 있으면 떠난 창은 닫지 않고 남는다. 주 창의 물음이 끝내기를 거둘 수 있고, 정말 끝나면 `Run`이 끝에서 닫는다.
2. **집이 사라질 때.** 집 창이 집합에서 빠지면 떠난 창이 먼저 빠진다. OS가 owner와 함께 owned 창을 부수기 때문이다. 집 창의 닫기 요청만으로는 닫지 않는다. 다른 listener가 닫기를 물을 수 있다.
   - 내용을 놓는 쪽은 `CloseFloatingWindows(home)`를 부른다. 탭은 바로 돌아오고 빈 창은 다음 Step에 빠진다. 창 갱신 밖이면 `Detach(home)`가 창까지 바로 뺀다.
3. **창 열림 알림.** `opened`는 그 집에서 창이 떠날 때마다, 집합에 더한 뒤 탭을 옮기기 전에 불린다. 새 창의 Application에 명령 목록을 단다. 실패하면 창을 만들지 않은 것으로 되돌리고 탭은 있던 자리에 남는다.
4. **탭 묶음**(`DockTabGroup`). 띄운 탭은 등록도 새 창의 영역으로 옮겨 가므로 집 영역의 `OpenTab`·`IsOpen`이 모른다. 제어는 집의 모든 영역에 묶음을 달고, 편집기 코드는 어느 영역에서나 아래를 부른다. 묶음이 없는 영역은 자기만 본다.
   - `InvokeTab(id)`: 열린 탭은 앞으로, 떠 있는 창에 닫힌 채 남은 탭은 그 창에, 닫은 창의 탭은 그 창을 되살려(33.25절), 집 영역에 닫힌 자리가 있으면 그 자리에, 아니면 새 창(1000×600 — UE `FallbackWindowSize`)에 연다. 떠 있는 창에 있으면 그 창도 앞으로 낸다. 집 창은 앞으로 내지 않는다. 사용자가 시킨 일(메뉴·단추)에 쓴다.
   - `ShowInGroup(id)`: 사용자가 다른 일을 하는 동안 코드가 탭을 보일 때 쓴다(머티리얼의 새 오류, 고른 노드의 세부). 탭이 등록된 창 안에서만 앞으로 내거나 닫힌 자리에 연다. 창을 만들거나 앞으로 내지 않고 서랍도 열지 않는다. 그래서 보이지 못하면 거짓이다. UE는 이때도 `TryInvokeTab`이라 새 창이 떠 그래프의 초점을 뺏을 수 있다.
   - `IsOpenInGroup`·`IsActiveInGroup`·`CloseInGroup`·`FlashInGroup`.
5. **시험**(EngineTests `ToolElements_DockWindow*`, 바탕화면 자리만 아는 가짜 창): `TabReturnsHome`, `HomesDoNotMix`, `DropsStayInsideTheHome`, `HomeTakesItsWindows`(owner가 먼저 부서지지 않음), `CloseFloatingWindows`, `FailureKeepsTheTab`(창 만들기·창 열림 알림 실패), `InvokeTabOrder`, `ShowInGroupKeepsWindows`, `ClosingCommitsAndWaitsForQuit`.

### 33.25 떠 있는 창의 자리(개정 21·22)

떠 있는 창을 닫았다가 다시 열거나 편집기를 다시 켜면 그 창이 있던 자리에 같은 크기와 같은 배치로 돌아온다. UE 근거는 `Slate/Private/Framework/Docking/TabManager.cpp`다: `OnDockAreaClosing`(접힌 영역 `CollapsedDockAreas`에 넣음), `AttemptToOpenTab`(접힌 영역을 먼저 찾아 `RestoreArea`), `PersistLayout`·`RestoreFrom`(열린 영역과 접힌 영역을 모두 저장하고, 열린 탭이 있는 영역만 창으로 연다).

1. **기억하는 것.** 창 하나마다 자리(바탕화면 물리 픽셀, 창 client 왼쪽 위), 크기(논리 크기), 최대화 여부, 그 창의 독 배치(열린 탭, 접은 탭, 닫힌 탭의 자리)와 탭 id다. 최대화·최소화·전체 화면인 창은 복원했을 때의 자리와 크기를 적는다(`Window::RestoredPlacement`). 자리를 모르는 플랫폼이면 크기만 적고 가운데에 연다. OS가 자리를 주지 못한 창도 같고 Warning을 남긴다.
2. **닫은 창.** 떠 있는 창이 닫히면(닫기 단추, 마지막 탭 닫기) 탭 등록은 전처럼 집으로 돌아가고, 창은 집의 기록으로 남는다. 탭은 모두 닫힌 채 적는다.
   - `InvokeTab`·`RestoreFloatingTab`이 그 탭을 찾으면 창을 그 자리에 다시 만들고 그 탭만 연다. 함께 있던 다른 탭은 그 창에 닫힌 채 자리를 지킨다. 집의 선언한 자리보다 앞선다(UE 순서).
   - 탭 하나는 기록 하나에만 있다. 새 기록이 생기면 옛 기록에서 뺀다. 탭이 없어진 기록은 지운다. 옛 기록의 배치 문서에는 뺀 탭이 남아 있으므로 새 기록을 앞에 두고 그 차례로 저장한다. 문서를 읽을 때 같은 탭이 둘이면 앞에 적힌 창의 것이다. 기록에 있어도 집 영역에 열려 있거나 묶음에 자리를 지키는 탭(`KeepsPlace`)은 그 기록의 탭이 아니다.
   - 열려 있던 탭을 모두 모르는 창(플러그인을 껐다)도 닫혀 있던 아는 탭을 부르면 그 자리에 연다. 배치를 되살리지 못하면(탭 내용을 만들지 못함) Warning을 남기고 부른 탭만 연다. 그때 자리를 잃은 탭은 그 창의 기록에 들지 않고, 자리가 있는 탭이 하나도 없는 창은 기록하지 않는다.
   - `ShowInGroup`은 창을 만들지 않으므로 기록을 되살리지 않는다.
3. **저장.** 집 영역의 `SaveLayout`이 묶음에 떠 있는 창들을 함께 쓰게 한다. 문서 맨 위의 `floating` 배열이고, 항목은 `x`·`y`(없으면 가운데)·`width`·`height`·`maximized`·`root`다. `root`는 문서의 `root`와 같은 모양이다. 열려 있는 창은 지금 모습대로, 닫은 창은 닫힌 채 쓴다. 떠 있는 창이 없으면 키를 쓰지 않는다. 떠 있는 창의 영역은 자기 배치만 쓴다.
   - 등록하지 않은 탭만 든 항목도 그대로 다시 쓴다(UE `InvalidDockAreas` — 플러그인을 껐다 켜도 창이 남는다).
   - `Run` 끝에는 떠 있는 창을 닫기 전 모습으로 기록한다. 그래서 그 뒤에 저장하는 셸 배치에 띄운 창이 열린 채 남는다.
4. **되살리기.** 집 영역의 `RestoreLayout`은 집 전체를 바꾼다.
   - 문서와 판을 확인한 뒤 떠 있는 창들을 지금 모습으로 기록하고 탭을 집으로 거둔다. 치던 값은 먼저 확정한다. 문서의 `floating`이 없으면 떠 있는 창은 없다(Reset Layout).
   - 실패하면 거둔 창을 다음 프레임에 다시 연다. 그래서 배치는 그대로다. `floating`의 모양이 틀리면 CorruptData이고 집 영역도 바꾸지 않는다.
   - 집 영역에 이미 자리가 있는 탭은 떠 있는 창에서 뺀다.
   - 열린 탭이 있는 창은 바로 만들지 않는다. 집 창이 화면에 보인 뒤 첫 `Step`의 맨 앞에서 연다(`Window::IsShown`, 33.16절 `OnStepBegin` — 창을 그리는 도중에는 탭 내용을 만들지 않는다). 시작 중에 떠 있는 창이 주 창보다 먼저 나오지 않는다. 창을 숨기는 실행(33.23절)은 기다리지 않는다. 모달이 떠 있으면 물음을 가리지 않게 닫힐 때까지 미룬다. 연 뒤 집 창을 앞으로 내 키보드 초점을 돌려준다.
   - 창을 만들지 못하면 Warning을 남기고 닫은 창으로 둔다. 그 창의 탭을 부르면 다시 시도한다.
5. **화면 밖.** 창 왼쪽 위가 모든 모니터를 감싼 사각형 밖이면(모니터를 뺀 경우) 집 창 가운데에 연다. 그 사각형보다 큰 창은 그 축을 줄인다(UE `SWindow` `SaneWindowPlacement`). `WindowDesc::requireOnScreen`이 한다.
6. **`CloseFloatingWindows`**는 기록하지 않고, 기억한 창도 잊는다(아직 열지 않은 창이 놓은 내용의 탭을 만들지 않게). 내용을 놓을 때 부르며, 배치는 그 앞에 저장한다.
7. **시험.** EngineTests `ToolElements_DockWindow*`: `ReopensWhereItClosed`(자리·크기·배치, 함께 있던 탭), `RecordsAreUnique`(다시 띄운 탭, 집에 연 탭), `LayoutKeepsFloatingWindows`(왕복, 첫 보이는 프레임까지 기다림, 최대화), `LayoutKeepsUnknownWindows`, `RestoreReplacesFloatingWindows`(Reset, 실패하면 되돌림, 손상된 항목), `ReopenFailureKeepsTheRecord`, `SavedTabBelongsToTheLatestWindow`(닫은 창, `Run` 끝까지 열려 있던 창, 다시 저장), `ReopensWithoutItsOpenTab`, `WithoutPlacesIsNotRecorded`, `RecordsStayInTheirHome`, `RestoreKeepsFoldedTabs`(접은 탭, 치던 값의 확정), `RestoreWaits`(모달, 창을 숨기는 실행, `CloseFloatingWindows`). PlatformWindow `RestoredPlacement`와 화면 밖 자리.

### 33.26 메이저 탭과 가려진 영역(개정 24)

창 맨 위에 문서 탭 줄을 두고, 그 탭 하나의 내용이 다시 독 영역인 창에 쓴다(RocksStrata 43.4.4절 — Strata 주 창). UE의 메이저 탭 줄과 같은 역할이다.

1. **탭 모양 `DockTabLook`.** `DockManager` 생성자 인자다. 만든 뒤에는 바뀌지 않는다.
   - `Panel`(기본)은 "Docking.Tab"이고 패널 탭이다.
   - `Major`는 "Docking.MajorTab"이고 창 맨 위 문서 탭이다. 앞 탭은 Panel 바탕에 위 모서리가 둥글고(반경 4), 줄 바탕은 Background다. 값은 UE `StarshipCoreStyle`에서 왔다.
   - 탭 머리·탭 줄 높이·간격·줄 바탕이 모두 고른 스타일을 따른다.
   - 메이저 탭도 오른쪽 누름 메뉴를 연다(개정 32). 탭 줄 숨김은 패널 탭의 것이라 닫기 항목만 있다(33.20절 4).
2. **이름 숨긴 탭 `SetTabNameHidden(id, hidden)`.** 아이콘만 보인다(UE `FTabSpawnerEntry::IsTabNameHidden`). 폭은 닫을 수 없으면 32, 닫을 수 있으면 53이다. 이름은 접근 이름으로 남고, 셰이퍼가 있으면 툴팁으로 보인다.
3. **창 명령 목록의 범위.** `Application::AddWindowCommands(목록, 범위)`의 목록은 범위 요소가 창의 트리에서 보이는 동안만 키를 받는다. 가려진 탭 안이거나 숨었거나 사라졌으면 받지 않는다. 범위를 주지 않으면 지금처럼 창 전체에서 듣는다.
4. **가려진 영역에는 놓지 않는다.** `DockWindowController`는 앞에 없는 탭 안이나 숨은 요소 안의 독 영역을 놓을 자리로 찾지 않는다. 떠 있는 창에서 끈 탭을 그 위에 놓으면 떠 있는 채로 남는다.
5. **시험.** `DockManagerTests`(탭 모양·이름 숨김), `CommandsTests`(범위), `ToolElements_DockWindowSkipsHiddenAreas`.

### 33.27 자식 창(개정 27)

요소가 자기 창 위에 모달이 아닌 창을 띄운다(UE `FSlateApplication::AddWindowAsNativeChild`). 연 창도 그대로 쓸 수 있다. 첫 쓰임은 Inspector의 떨어진 곡선 창이다(RocksStrata 29.08e).

1. **서비스 `ChildWindowService`(UiCore).** `OpenChild(요청, 내용)`, `CloseChild(번호)`, `RevealChild(번호)`다. `ModalWindowService`와 같은 길로 창마다 하나를 달고 `UiHostServices`에서 찾는다. 창이 빠지면 떼며 그 뒤의 호출은 NotFound다.
2. **요청 `ChildWindowRequest`.** 제목, 크기, 가장 작은 크기, 크기 조절과 최대화를 허용하는지, 놓을 자리 `beside`, 닫힘 알림 `onClosed`다. 최소화는 없다. 내용은 부모가 없고 다른 창의 루트가 아니어야 한다.
3. **자리.** `beside`는 연 창의 UI 좌표다(`PointerEvent::position`과 같은 client 픽셀). 창을 그 점의 오른쪽 아래에 둔다. 오른쪽이 모자라면 왼쪽에 두고, 그래도 넘치면 작업 영역 안으로 민다(UE `CalculatePopupWindowPosition`). `beside`가 없거나 플랫폼이 자리를 모르면 연 창 가운데다.
4. **주인.** OS owner 창이라 연 창 위에 늘 있고 함께 최소화된다. 연 창이 빠지면 자식이 먼저 빠진다. 자식 창도 자식을 열 수 있다.
5. **닫기.** 사용자가 닫으면 다른 창과 같은 길(33.12절)로 빠지고, 빠진 뒤 `onClosed`를 한 번 부른다. 닫기 단추와 Alt+F4는 초점을 옮기지 않으므로, 빼기 전에 열린 팝업을 닫고 초점을 비워 치던 값을 확정한다. 함께 빠지는 자식의 자식도 같다. 확정이 물음 모달을 열면 그 창은 남는다. 앱을 끝낼 때는 모든 창에 닫기가 오는데, 주 창의 물음이 끝내기를 거둘 수 있으므로 자식 창은 확정만 하고 남는다. 연 창이 빠져 함께 닫힐 때도 부른다. `CloseChild`로 닫거나 창을 부수는 동안 창을 쥔 객체가 사라지면 부르지 않는다. `CloseChild`는 입력 콜백 안에서 불러도 되게 다음 `Step` 앞에서 뺀다.
6. **모달.** 모달이 열리면 자식 창도 다른 창처럼 입력이 막힌다. 모달 위에서도 자식 창을 열 수 있지만, 그 모달이 떠 있는 동안에는 막혀 있다.
7. **숨긴 실행(33.23절)**에서는 숨긴 채 만들고 앞으로 가져오지 않는다.
8. **요소용 `ChildWindow`(UiFramework).** 창 하나를 쥐는 값이다. 부수면 닫는다. `Open(요소, 요청, 내용)`, `Close`, `Reveal`, `IsOpen`이다. `ForwardCommands(요소, 명령들)`은 연 창의 명령 목록 가운데 그 명령만 자식 창에서도 듣게 한다. 목록은 `요소`를 담은 범위의 것만 본다. 연 창이 목록을 떼면 자식의 키도 아무 일을 하지 않는다. 창 명령 전체를 잇지 않는 까닭은 자식 창에서 누른 Delete가 연 창의 선택을 지우기 때문이다.
9. **시험**(EngineTests `UiWindowHost_ChildWindow*`): 열기·닫기·앞으로 내기, 자리(오른쪽, 뒤집기, 밀기, 자리를 모르는 플랫폼), 닫힘 알림이 한 번, 닫기 전의 확정, 끝내기를 거둘 때, 내용이 쥔 창 객체, 연 창이 먼저 빠짐, 입력 콜백 안의 닫기, 모달이 막음, 숨긴 실행, 이미 쓰는 내용의 거절, 제목 언어. `UiFramework_ChildWindow*`: 서비스가 없을 때, 부수면 닫힘, 명령 잇기와 범위.

### 33.28 실행 중에 없애는 탭(개정 28)

그래프 편집기는 하위 그래프마다 탭을 열고 닫는다(NodeGraph GD-V177). 그런 탭은 문서에 딸린 것이라 다음 실행의 배치에 남으면 안 된다.

1. **`UnregisterTab(id)`.** 열린 탭, 사이드바에 접은 탭, 닫힌 탭의 등록을 없앤다. 머리, 내용, 생성기, 지키던 자리를 모두 놓고, 비게 된 묶음은 트리에서 뺀다. 이 영역의 끌기와 이 영역 위에서 하던 다른 창의 끌기는 그만둔다. 탭 내용이 받은 입력을 처리하는 동안에는 부르지 않는다.
2. **`UnregisterInGroup(id)`**는 탭이 어느 창에 있든 없앤다. 탭이 모두 빠진 떠 있는 창은 다음 차례에 닫힌다. `FindAreaInGroup(id)`는 탭이 등록된 영역을 준다.
3. **`SetTabPersistent(id, false)`.** 저장하지 않는 탭이다. `SaveLayout`의 문서와 떠 있는 창의 기록(33.25절)에 나오지 않는다.
   - 저장하지 않는 탭만 있는 쪽은 옆 가지가 분할 자리를 차지한 것으로 쓴다. 그런 탭만 있는 떠 있는 창은 쓰지 않는다.
   - 활성 탭이 저장하지 않는 것이면 그 앞의 가장 가까운 저장하는 탭을 활성으로 쓴다. 접거나 닫힌 탭의 순번은 저장하는 탭만 센다.
   - 배치를 되살리면 문서에 없는 탭이므로 닫힌다. 등록은 남고, 없애는 것은 등록한 쪽의 몫이다.
4. **숨긴 탭 줄(33.20절).** 저장하지 않는 탭이 더해지면 탭 줄이 나오지만 숨김을 잊지 않는다. 그 탭이 모두 빠지면 다시 숨는다. 그동안 저장한 배치에도 숨김을 쓴다. 저장하지 않는 탭을 창 사이로 옮겨도 같다. 저장하는 탭이 더해지거나 코드가 숨김을 끄면 잊는다.
5. **`SetTabDisplayName(id, name)`**은 등록한 이름을 바꾼다. 사이드바 단추와 이름을 숨긴 머리의 툴팁이 따라간다. 보이는 머리의 글은 그 머리를 만든 쪽이 바꾼다. 이미 떠 있는 창의 제목은 그대로다.
6. **시험.** EngineTests `ToolElements_DockUnregister*`, `ToolElements_DockTransient*`, `ToolElements_DockTabDisplayNameChanges`, `ToolElements_DockWindowTransientTabs`.

### 33.29 배치하는 중에 다시 생긴 측정 요청

배치는 측정을 다시 부르지 않는다. 그래서 `Arrange` 안에서 `InvalidateLayout`이 불리면 그 결과는 다음 프레임에 나온다. 스크롤 막대 칸이 생기거나 없어질 때, 글이 놓인 폭에서 줄 수가 달라졌을 때, 배치가 자식을 `Collapsed`에서 `Visible`로 바꿀 때가 그렇다. 그런데 유휴 대기는 이 요청을 보지 않았다. 입력이 없으면 창은 최대 1초(`MaxIdleWaitMilliseconds`)를 쉬었고, 그동안 틀린 배치가 화면에 남았다.

1. **고침.** 그리는 창의 `Application::HasPendingLayout()`이 참이면 유휴 대기를 한 프레임(`BackgroundUpdateMilliseconds`)으로 줄인다. 이 함수는 루트에 아직 처리하지 않은 측정 요청이 있는지를 준다.
2. **그리지 않는 창은 보지 않는다.** 최소화한 창은 배치하지 않아 요청이 남아 있다. 복원하면 그때 배치한다.
3. **대기를 0으로 두지 않는 까닭.** 배치할 때마다 다시 측정을 요청하는 요소가 있어도 CPU를 다 쓰지 않는다. UE는 창이 쉬지 않으면 늘 다음 Tick에 다시 배치한다.
4. **같은 프레임에 맞아야 하는 자식**은 `Collapsed` 대신 `Hidden`을 쓴다. 숨긴 자식은 늘 재 두므로 배치 안에서 보이게 해도 그 프레임에 제자리에 놓인다.
5. **시험.** EngineTests `UiFramework_LayoutRequestedWhileArrangingIsPending`(다음 배치에서 제자리), `UiFramework_PendingLayoutSettlesForTextMeasuredWiderThanItsSlot`(칸보다 넓은 폭으로 재는 글도 요청이 멎음), `UiWindowHost_LayoutRequestedWhileArrangingWakesTheLoop`(대기 시간, 그리지 않는 창).
