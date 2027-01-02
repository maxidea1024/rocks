## 37. 레벨 viewport(ST9b 상세 설계)

상태: 개정 34(2026-12-31 — `LevelSelectionFocusBox`를 EditorBackend로 옮김, 37.12절 8). 개정 33(2026-12-28 — Realtime이 꺼진 viewport를 가상 텍스처가 자리 잡을 때까지 다시 그림, 37.13절 4). 개정 32(2026-12-28 — 편집 viewport가 자기 World의 효과에 시점을 알림, 37.21절 STD414). 개정 31(2026-12-27 — 보기 모드와 표시 항목을 화면마다 쥐는 공용 부품, Show 메뉴의 Use Defaults와 Post Processing, 37.20절). 개정 30(2026-12-26 — 디버그 글자와 Show 메뉴의 Navigation, 37.19절). 개정 29(2026-12-26 — Realtime이 꺼진 viewport도 후처리와 설정이 바뀌면 다시 그림, 37.13절 4 STD358). 개정 28(2026-12-26 — lane 시작을 되풀이해 기다리던 셸 코드를 지움, 37.10절 1). 개정 27(2026-12-24 — 셰이더 캐시가 빈 첫 실행에서 렌더 lane 시작을 상한 없이 기다림, 37.10절 1). 개정 26(2026-12-22 — 툴바 항목과 보기 명령 묶기를 `EditorViewport` 공용으로 옮김, 37.12절 6). 개정 25(2026-12-22 — Inspector 컴포넌트 트리의 키 전달과 맞추기 요청, viewport Delete, 37.17절 5). 개정 24(2026-12-22 — 레벨을 닫으면 viewport가 옛 그림 대신 배경만 그림, 37.13절 4 STD299). 개정 23(2026-12-22 — 종료 때 기본 머티리얼까지 렌더러에서 빼고 lane을 기다림, 37.13절 5). 개정 21(2026-12-19 — 편집 World 시계가 프레임마다 실제 시간만큼 흐른다(UE `LEVELTICK_TimeOnly`의 시간 진행), 자동 노출 적응이 아주 느리던 것을 고침, 37.18절 STD278). 개정 20(2026-12-19 — Outliner에 키보드 초점이 있어도 선택에 쓰는 viewport 키(F·Q·W·E·R·Space·Ctrl+`)가 지금 viewport로 간다, 입력 상자는 글자 키를 삼킨다, 37.17절 STD276). 개정 19(2026-12-19 — 레벨을 연 직후 Cube가 하얗게 날아가던 것을 고침: 레벨 내용이 처음 준비된 프레임에 cut, 37.16절 STD236. 37.15절 2 읽는 때·4 시험 이름을 구현에 맞춤). 개정 18(2026-12-19 — 가운데 끌기 반전 설정·Outliner 더블클릭 포커스·원근 Frame Selected 여백, 37.15절 STD233–STD235). 개정 17(2026-12-19 — orbit pitch 부호를 UE대로 바로잡음: 위로 끌면 올려다본다, 37.11절). 개정 16(2026-12-19 — 배치한 Cube가 보이지 않던 것을 고침: 편집 World 프레임 끝 갱신, 37.14절 4b STD232. 격자 jitter 결정 번호를 STD231로 바로잡음 — STD227은 36장 기본 도형 원본). 개정 15(2026-12-19 — Lit에서 격자가 일렁이는 것을 고침: 합성 선 jitter 제거·깊이 de-jitter, 37.14절 4a STD231). 개정 14(2026-12-18 — 바닥 격자·축 표시·Show 메뉴를 앞당김, 37.14절). 개정 13(2026-12-18 — 그려진 장면 프레임이 타깃 내용 바뀜을 알려 창이 다시 제출, UI 툴킷 41.18절). 개정 12(2026-12-18 — 첫 배치에서 지은 툴바를 배치 전에 잼, 37.12절 6). 개정 11(2026-12-18 — ST9b4 세부 37.13절: 셸 viewport 장면 재료·STD214 마무리·loader 바깥 계약 키·프레임·바뀜 마커·다시 그리기·종료 순서·서비스 API·의존·시험, ST9b3 리뷰 반영). 개정 10(2026-12-18 — ST9b3 구현 세부 37.12절 11: 의존·셸 자리 패널 제거·툴바 공개·패널 재료·툴바 짓는 때·아이콘·배치 위치 거부·파괴 대기 제외). 개정 9(2026-12-18 — ST9b2 리뷰 반영 37.11절: 직교 끌기 확대 식·Ctrl 끌기·orbit 수정키·pitch 한계·직교 휠 칸마다·키 놓기·Tick 깨우기·커서 잠금 시점·유한 값 거부·의존). 개정 8(2026-12-18 — ST9b3 세부 37.12절: 서비스 view 등록부·공급자, 레벨 viewport 패널·툴바·명령 셋 "EditorViewport"·보기 모드 여섯·Realtime 저장 map·배치 위치·Frame Selected bounds. 편집 World subsystem은 ST9b4로, World·카메라 소스 추상은 view 등록 API로 대신). 개정 7(2026-12-18 — ST9b1 리뷰 반영(lane 시작 확인·한계 둘), ST9b2 세부 37.11절: 카메라·조작·view 채우기·요소, Realtime 저장과 World·카메라 소스 추상은 ST9b3으로). 개정 6(2026-12-18 — ST9b1 세부 37.10절: 처리기 재료·서비스 API·시험 입구·view 설정 함수·셸 링크·self-test). 개정 5(2026-12-16 — 37.2절 편집 World 사실에 40장 WS1 표시). 개정 4(2026-12-15 — 소스 호스트는 39장 ES로). 개정 3(2026-12-15 — SP-AS5 설계 확정에 맞춤). 개정 2(2026-12-14 — 설계 리뷰 반영). 개정 1(2026-12-14 — 첫 설계). 렌더 RS14(Renderer 41장 — `ViewDesc::outputTarget`, World당 view 목록, `SceneLaneRenderer`·`LaneSceneRenderer`)가 끝나 시작한다.

이 장은 셸 가운데의 레벨 viewport 자리("The level viewport will appear here.", 20장 STD157)를 실제 장면 화면으로 바꾼다. 범위는 다음과 같다.

- 에디터 렌더 lane이 UI와 장면을 함께 그린다.
- viewport가 자기 렌더 타깃에 편집 World를 그린다.
- 편집 카메라를 UE처럼 움직인다.
- viewport 툴바(Camera·View Modes·Show·Performance and Scalability)를 둔다.

picking·gizmo·선택 외곽선·끌어서 배치는 ST9c(SP-RN2)다 — [42장](42-LevelViewportEditing.ko.md). 격자 표시는 37.14절에서 앞당겼다.

### 37.1 확인한 사실(UE 5.8)

경로 약어: **UE/** = `Engine/Source`(로컬 클론).

1. **viewport는 자기 렌더 타깃을 갖는다.** `FSceneViewport`가 별도 렌더 타깃을 쓰고 크기가 바뀌면 다시 만든다(UE/Runtime/Engine/Private/Slate/SceneViewport.cpp:76, :1946). Slate는 그 텍스처를 그린다(:1595). 렌더 쪽 경로는 Renderer 41장 41.1절에 정리돼 있다.
2. **모듈 나눔.** 재사용 viewport(`SEditorViewport`)와 카메라·입력(`FEditorViewportClient`)은 UnrealEd에 있다. 레벨 viewport(`SLevelViewport`·`FLevelEditorViewportClient`)는 LevelEditor 모듈에 있다. 에셋 편집기 미리보기도 같은 `SEditorViewport`·`FEditorViewportClient`를 쓴다.
3. **툴바**(UE/Editor/LevelEditor/Private/SLevelViewport.cpp:2314–2481 — 메뉴 `LevelEditor.ViewportToolbar`, `SlimHorizontalToolBar`).
   - 왼쪽 묶음 `Left`: Transform, Snapping.
   - 오른쪽 묶음 `Right`(맨 뒤 정렬): Camera, View Modes, Dynamic Channels, Show, Performance and Scalability, Settings.
   - 그 뒤 옛 툴바 묶음(Transform…CameraSpeed, Fallback — :2424–2479)이 있고, 맨 끝 묶음 `ViewportSizing`은 viewport 크기·배치(최대화·분할)다.
   - **Realtime 토글은 Performance and Scalability 하위 메뉴에 있다**(UE/Editor/LevelEditor/Private/LevelEditorSubmenus.cpp:2120–2132 `CreateToggleRealtimeEntry`). 단축키는 Ctrl+R이다(UE/Editor/UnrealEd/Private/EditorViewportCommands.cpp:142).
   - Settings 하위 메뉴는 Mouse Sensitivity, Mouse Scroll Camera Speed, 반전 옵션, 제스처 방향, Advanced Settings다(LevelEditorSubmenus.cpp:2441–).
   - Path Tracing 보기 모드는 `bPathTracingSupported`이고 `r.PathTracing`이 켜졌을 때만 보인다(UE/Editor/UnrealEd/Private/UnrealEdViewportToolbar.cpp:1896–1902 부근).
   - Camera 메뉴에는 보기 종류·Field of View·Camera Speed 말고 Frame and Clip, near·far 평면이 있다. 보기 종류 단축키는 Alt+G(원근)·Alt+H·J·K(직교)다.
4. **Realtime.**
   - 기본 한 칸 배치의 원근 viewport는 원격 세션이 아니면 Realtime으로 시작하고, 직교 viewport는 아니다(UE/Editor/UnrealEd/Private/EditorViewportLayoutOnePane.cpp:35, 2×2 배치는 EditorViewportLayout2x2.cpp:60–79 — `bRealtime = !FPlatformMisc::IsRemoteSession()`).
   - 값은 viewport마다 프로젝트별 ini의 `<ConfigKey>.bIsRealtime` 키에 저장된다(SLevelViewport.cpp:3129, :3223).
   - PIE 동안은 편집 viewport의 Realtime을 끄는 override가 걸린다(SLevelViewport.cpp:5000). 원격 세션 override도 있다(:685–698).
   - 에셋이 적재되면 viewport를 무효화해 다시 그린다(Realtime이 꺼져 있어도).
5. **카메라 속도.**
   - `FEditorViewportCameraSpeedSettings`(UE/Editor/UnrealEd/Public/Settings/EditorViewportSettings.h — `CurrentSpeed` 기본 1, 절대 범위·UI 범위)가 비행 속도 규칙이다. 비행 중 휠은 속도를 ±10% 바꾼다(EditorViewportClient.cpp:3773–3778 `OnChangeCameraSpeed`).
   - 옛 1–8 단계 테이블(`{0.033, 0.1, 0.33, 1, 3, 8, 16, 32}` — EditorViewportClient.cpp:440)와 `CameraSpeedScalar`(:455–462)는 아직 쓰인다. 원근 휠 앞뒤 이동은 `GetCameraSpeed(MouseScrollCameraSpeed) × 32`다(:4444–4466). 기본 `MouseScrollCameraSpeed = 5`(BaseEditorPerProjectUserSettings.ini:355)이라 휠 한 칸이 96 cm다.
6. **조작**(`FEditorViewportClient` — EditorViewportClient.cpp).
   - 비행(`IsFlightCameraInputModeActive` :5772–5796): 아무 단추나 누른 동안 켜진다. 왼쪽은 `bLockFlightCamera`가 아닐 때, 가운데는 Alt가 없을 때다. Ctrl·Alt가 눌리면 꺼지고, Shift도 실험용 내비게이션 설정이 아니면 끈다.
   - 비행 키: W·A·S·D = 앞뒤·좌우, Q·E = 세계 아래·위, R·F = 로컬 위·아래, Z·C = 화각(:7570–7581). 비행 중 F는 Frame Selected와 겹친다(비행 키가 먼저다).
   - 원근 끌기: 오른쪽 = 둘러보기. 왼쪽 = 앞뒤 + 좌우 회전. 왼쪽+오른쪽 = 위아래·좌우 이동. 가운데 = 평행 이동(`bWorldSpaceVerticalPan`이 꺼져 있으면 카메라 기준 — :5612–5626). 휠 = 앞뒤(5절).
   - Alt + 왼쪽 = 중심 회전(orbit), Alt + 오른쪽 = 당기기(dolly), Alt + 가운데 = 평행 이동. orbit은 비행 중이거나 직교면 쓰지 않는다(`ShouldOrbitCamera` :5748–5767). 중심은 `GetPivotForOrbit`(Frame Selected가 정한 LookAt)이다.
   - 직교: 왼쪽 끌기 = marquee 선택(`ShouldPanOrDollyCamera`), 오른쪽 끌기 = 평행 이동, 왼쪽+오른쪽 = 확대(:5576–5590), 휠 = 확대·축소.
   - F = Frame Selected(EditorViewportCommands.cpp:205 — 고른 것의 bounds에 맞춘다).

### 37.2 Rocks 지금 상태

- 셸 렌더 lane 처리기는 UI 전용 `ui::StandaloneUiLaneProcessor`이고 lane 모드는 Thread다(EditorFrameworkModule.cpp — `RunShell`).
- 셸 프레임은 `UiWindowSet::Step`이다: BackgroundUpdate·FrameUpdate → PumpMessages → 창마다 Update(배치·그리기) → DrawFrame. live resize 바로 그리기 `RenderNow`는 BackgroundUpdate만 부른다. 그린 창이 없으면 DrawFrame은 present 없이 돌아간다. `NeedsFrames`(BackgroundUpdate 반환)는 유휴 대기를 16 ms로 줄일 뿐이다.
- 편집 World(`EditorLevelSession` — `WorldKind::Editor`)는 World Subsystem 없이 만들어진다(설계 때 사실 — 40장 WS1부터 호스트 catalog의 subsystem·셸 설정 문맥으로 만든다, 40.5절). 컴포넌트는 `OpenLevel` 안에서 Render 상태를 만들고, 관찰자 통지는 그 뒤다.
- `RenderSceneSubsystem::AttachConnection`은 늦게 붙여도 이미 있는 프리미티브를 다시 넣지 않는다. `WorldDesc::outerSubsystems`에 `RenderSceneEngineSubsystem`이 있으면 Initialize가 자동으로 붙인다(Engine 밖 World도 이 길을 쓸 수 있다).
- 렌더 장면 연결(`RenderSceneConnection`)은 `Start`에서 `/Engine` 기본 머티리얼을 요청하고 Ready 전에는 packet을 만들지 않는다. 자원 캐시(`RenderSceneCaches`)는 `AssetManager&`와 호스트 `TextureRenderCache`를 받는다.
- 에디터에는 에디터 패키지를 읽는 `AssetManager`가 없다(SP-AS5 — 런타임 세션, PF8a 시험 → PF8b → PF8c → SP-GM1 뒤, 2026-12-14 회신). 그래서 **SP-AS5 전에는 편집 World의 어떤 장면도 렌더러에 가지 않는다**(하늘도 없음).
- 렌더러 view에는 편집 보기 모드(Unlit·Wireframe·Lighting Only 등)가 없다. `renderMode`(Raster·PathTracing)와 `renderPath`(Forward+·Deferred), `editorView` 마커만 있다. PathTracing view는 광선을 추적할 수 있는 장치와 쿠킹에서만 그리고, 아니면 Error만 낸다(RayScene 10.1절).
- RS14c 시험은 Inline lane, lane이 직접 만든 텍스처, UI 프레임 없음이었다. 셸의 Thread lane + UI 렌더 타깃 + 같은 프레임 UI 읽기는 ST9b1이 처음 시험한다.
- Renderer·RendererShaders·WorldIntegration은 RocksStrata 호스트 폐포 밖이라 onRequest 행으로 `Load(EditorFramework)` 때 시작한다(16장 테이블). Freeze 전이라 셰이더 타입 등록은 된다.

### 37.3 결정

| ID | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD189 | **모듈은 둘이다.** 새 `EditorViewport`(`Engine/Source/Editor/EditorViewport` — 재사용 viewport 요소·편집 카메라·조작·view 채우기)와 기존 `LevelEditor`(레벨 viewport 패널·툴바 메뉴·편집 World 연결). UE `SEditorViewport`(UnrealEd)·`SLevelViewport`(LevelEditor) 나눔이다. 머티리얼·메시 편집기 미리보기가 `EditorViewport`를 다시 쓴다 | LevelEditor 하나에 모두 — 미리보기가 레벨 편집기에 의존한다 | 확정(권장안) |
| STD190 | **에디터 렌더 lane 처리기는 EditorFramework의 `EditorLaneProcessor`다.** 엔진 렌더 자원 하나(`EngineRenderResources`)를 UI 렌더러(`UiLaneRenderer`)와 장면 lane 렌더러(`SceneLaneRenderer`)가 함께 쓴다. `StandaloneUiLaneProcessor`를 바꾼다. 렌더 41.6c절 처리기 순서이고, UI와 장면이 한 lane·한 handle 테이블에 있어야 view 출력 대상(UI 렌더 타깃)을 함께 쓴다 | UI lane과 장면 lane을 따로 — handle 테이블이 갈려 출력 대상을 넘길 수 없다 | 확정(권장안) |
| STD191 | **장면 렌더는 셸 공개 서비스 `ShellSceneRendering`(`PanelContext::scenes`)이 소유한다.** 게임 lane `LaneSceneRenderer`, `RenderSceneConnection`, `RenderSceneCaches`, view 공급자 테이블, viewport 렌더 타깃(만들기·리사이즈·handle 조회 — UI 렌더러의 `HandleOf`를 감싼다)을 갖는다. 연결은 프로세스에 하나이고 World 여럿(편집 World·Tryout World·미리보기 World)이 붙는다 | viewport마다 연결 — 캐시가 겹치고 Tryout이 다시 만든다 | 확정(권장안) |
| STD199 | **장면 프레임은 배치 뒤·그리기 앞에 보낸다.** `UiWindowSet`에 새 hook `SetPreDrawUpdate`(창마다 Update 뒤, DrawFrame 앞)를 둔다. `Step`과 `RenderNow` 둘 다 부른다(live resize 중에도 장면이 새 크기로 나온다). 그 안에서 `ShellSceneRendering::Frame()`이 돈다. 배치가 정한 크기로 렌더 타깃을 리사이즈하고 같은 프레임에 그 크기로 그리므로 UI는 늘 이번 프레임 장면을 그린다(렌더 41.3절 VT3 지연 0). UI 툴킷 33장(WindowHost)에 hook을 먼저 적는다 | FrameUpdate에서 보냄 — 장면이 지난 배치 크기로 그려지고, 리사이즈한 프레임엔 그리지 않은 새 handle이 보인다 | 확정(권장안) |
| STD192 | **view는 viewport가 등록하고 토큰으로 뗀다.** `ShellSceneRendering::AddView(world, provider)`가 RAII 토큰(`SceneViewRegistration`)을 준다. 토큰이 사라지면 공급자가 빠진다. 셸 view 공급 함수(`RenderSceneViewSource`)는 그 World에 걸린 공급자 순서대로 `ViewDesc`를 채운다(World당 `RenderSceneMaxViewsPerWorld` 8 — 넘는 공급자는 Error 한 번 뒤 빠진다). `ViewId`는 공급자 슬롯이고, 다시 쓰는 슬롯은 generation을 올려 새 viewport가 옛 history를 물려받지 않게 한다 | 등록만 있고 제거 없음 — 닫힌 패널의 공급자가 Retire된 handle을 낸다 | 확정(권장안) |
| STD200 | **handle과 World 수명.** 공급자는 view를 채울 때마다 출력 handle을 서비스에서 다시 읽는다(리사이즈는 렌더 타깃 id를 두고 handle을 바꾼다). 패널을 닫으면 view 토큰을 먼저 놓고 그다음 렌더 타깃을 놓는다(`ReleaseTexture`). World가 사라질 때(레벨 Close·Tryout Stop) 그 World 공급자는 World 파괴 전에 빠진다(다음 BuildFrame에 사라진 World가 없다) | 등록 때 handle을 기억 — 리사이즈 뒤 옛 handle을 그린다 | 확정(권장안) |
| STD201 | **종료 순서.** `ShellSceneRendering`은 ShellLevels·ShellTryout·패널보다 먼저 만들고 나중에 부순다. 순서: 패널(view 토큰·렌더 타깃 놓음) → World 파괴(Deinitialize → 연결 `RemoveWorld`) → 연결 파괴 → `RenderSceneCaches::Shutdown`(텍스처 캐시 Shutdown·AssetManager 전) → `lane.Shutdown` → `OnLaneStop`(장면 → UI → 자원 Retire). BuildFrame과 Commit 사이에 자원을 놓으면 Fatal이다(렌더 계약) — 서비스는 Frame() 밖에서만 놓는다 | 순서 미정 — 종료 때 Retire된 자원을 연결이 쥔다 | 확정(권장안) |
| STD193 | **SP-AS5 전에는 연결을 만들지 않는다.** 서비스는 소스가 없음을 알고 viewport는 가운데에 "Scene rendering needs the editor asset source"를 그린다. 셸 시작 때 Warning 한 줄("The level viewport cannot draw the scene: no editor asset source")이다. 쿠킹 `/Engine`으로 대신 열지 않는다(조용한 대체 금지 — 편집 중 바뀐 에셋을 못 본다) | 쿠킹 `/Engine`으로 임시 연결 | 확정(권장안) |
| STD194 | **편집 World는 만들 때 연결에 붙는다.** 셸이 `EditorLevelSessionConfig`로 World subsystem 목록(`RenderSceneSubsystem`)과 `outerSubsystems`(셸이 가진 `RenderSceneEngineSubsystem` 대응 — 서비스 연결)를 준다. EditorBackend는 WorldIntegration에 의존하지 않는다(셸이 넣는다). 그러면 World Initialize가 연결을 붙이고 `OpenLevel`이 만드는 Render 상태가 바로 장면에 들어간다. 연결이 나중에 생기면(ST9b4 — 소스가 생김) 열린 레벨의 Render 상태를 다시 등록한다(컴포넌트 Render 상태 재생성 — UE `FGlobalComponentReregisterContext`) | 레벨이 열린 뒤 `AttachConnection` — 이미 있는 프리미티브가 들어가지 않아 장면이 빈다 | 확정(권장안) |
| STD202 | **장면 프레임 건너뛰기.** 연결이 없거나 붙은 World가 0이면 `BeginFrame`을 부르지 않는다(GPU 완료를 기다리지 않는다). packet도 0이고 제거 장면도 0이면 `Abandon`과 `Commit(false)`다. view가 0이어도 packet이 있으면 보낸다(변경 적용·Release 마커는 `Commit(true)`에서만 움직인다) | 늘 BeginFrame — 그릴 것 없이 GPU를 기다린다 | 확정(권장안) |
| STD195 | **카메라와 조작은 UE 규칙이다**(37.1절 5·6). 비행 속도는 `CurrentSpeed`(기본 1, 비행 중 휠 ±10%)다. 원근 휠 앞뒤는 옛 테이블 `MouseScrollCameraSpeed`(기본 5 — 한 칸 96 cm)다. 끌기 중에는 포인터를 잡고(capture) 둘러보기 중에는 커서를 숨긴다. orbit 중심은 Frame Selected가 정한 LookAt이다(없으면 카메라 앞 일정 거리) | 자체 속도 규칙 | 확정(권장안) |
| STD196 | **툴바는 UE 묶음 이름·순서다**(`LevelEditor.ViewportToolbar` — Left·Right·ViewportSizing). 첫 판 항목: Camera(Perspective·Top·Bottom·Left·Right·Front·Back과 Alt+G/H/J/K, Field of View, Camera Speed), View Modes(Lit·Unlit·Wireframe·Detail Lighting·Lighting Only·Reflections — 렌더러 `RenderViewMode` 여섯, 개정 8), Performance and Scalability(Realtime, Ctrl+R), Settings(Mouse Scroll Camera Speed). Show는 첫 항목과 함께 넣는다(빈 하위 메뉴는 두지 않는다 — 개정 8). 개정 14에서 Grid로 넣었다(STD225 — 37.14절 5). Transform·Snapping은 ST9c, ViewportSizing은 배치 분할 때, Dynamic Channels는 대응 기능이 생길 때다. Path Tracing은 렌더러가 PathTracing view를 그리게 될 때 UE처럼 그 지원이 있을 때만 보인다 | Path Tracing을 지금 넣음 — 렌더러가 그리지 않아 옛 이미지가 남는다 | 확정(권장안) |
| STD197 | **Realtime은 UE 기본이다.** 원근은 켜짐(원격 세션이면 꺼짐), 직교는 꺼짐이다. 장면 프레임을 낸 viewport 요소는 그때마다 `InvalidatePaint`를 부른다(그린 창이 있어야 present가 있다). Realtime이면 `NeedsFrames`도 낸다. Realtime이 꺼지면 카메라·문서·크기 변화와 연결 변경(메시·머티리얼 Ready, 장면 제거 — 서비스가 World마다 바뀜 마커를 준다)에 다시 그린다. Tryout 동안 편집 viewport의 Realtime은 꺼진다(UE PIE override). 창이 앞에 없으면 셸 throttle 규칙을 따른다 | `NeedsFrames`만 — 대기만 줄고 새 이미지가 보이지 않는다 | 확정(권장안) |
| STD203 | **Realtime 저장.** 편집기 설정(31장 — Branch="Editor", Section="LevelViewport")의 map `viewports[<ViewportKey>].realtime`(UE `<ConfigKey>.bIsRealtime`·`PerInstanceSettings` 대응 — 레벨 viewport 첫 판은 `LevelViewport0`, 개정 8에서 map 모양 — 설정은 반사 struct만 받는다)이다. 프로젝트가 없어 쓰기가 Unsupported면 메모리에만 두고 Info 한 줄이다. self-test는 쓰지 않으므로 저장 시험은 EditorTests다. 저장은 레벨 viewport의 몫이라 LevelEditor가 한다(ST9b3 — UE도 `SLevelViewport`가 저장한다). `EditorViewport` 요소는 Realtime 값과 바뀜 통지만 갖는다(개정 7) | 고정 struct 필드 — viewport 수가 정해진다 | 확정(권장안) |
| STD198 | **렌더 타깃 크기는 viewport 물리 픽셀 크기다.** 배치 크기 × DPI 배율을 반올림(0.5 올림)한다. 배치나 모니터 DPI가 바뀐 프레임에 `ResizeRenderTarget`과 view `renderSize`·`bufferSize`·`outputTargetSize`를 같은 프레임(STD199)에 바꾼다. 이미지는 1:1로 그린다(확대 필터 없음). 크기 0(접힌 패널)이면 view를 내지 않는다 | 논리 픽셀 크기 — 고DPI에서 흐리다 | 확정(권장안) |

### 37.4 구조

1. **EditorFramework(셸).**
   - `EditorLaneProcessor`(비공개):
     - 재료: `EngineRenderResources`, `RendererDesc`(`WorkerScheduler` — 셸 작업 스케줄러), `SharedConstantSlots`(서비스에서 찾는 엔진 셰이더 호스트 — `StandaloneShaderHost`는 `EngineShaderHost`를 내주지 않는다), lane pump(지금 `StandaloneUiLaneProcessor::Pump` 몫).
     - `OnLaneStart`: 엔진 셰이더 집합 열기 → `UiLaneRenderer::Open` → `SceneLaneRenderer::Open(context, *resources.Shaders(), resources.ProjectShaders(), host.SharedConstantSlots(), hooks)`. `RendererGpuDesc::builtinResources = &resources.Builtins()`.
     - `OnLaneStop`: 장면 → UI → 자원 Retire(STD201).
   - `ShellSceneRendering`(공개 서비스):
     - `LaneSceneRenderer`, 연결·캐시(SP-AS5 뒤), view 공급자 테이블(STD192), viewport 렌더 타깃(STD191 — 만들기·리사이즈·handle 조회).
     - `Frame()`은 `UiWindowSet` pre-draw hook에서 돈다(STD199): 건너뛰기 판정(STD202) → `BeginFrame` → `connection.Update()`·`BuildFrame` → `Submit` → `Commit`(실패면 `Abandon`).
     - lane 통지(`lane.Notices().TakeAll` — 큐 하나)를 장면 캐시와 텍스처 캐시에 나눠 준다(ST9b4).
     - 시험 입구: 연결 없이 손으로 만든 packet을 한 장면 id로 보내는 `SubmitTestFrame`(self-test 전용 — ST9b1).
   - view 채우기 공용 함수 `FillEditorViewSettings`(Renderer 설정 `render.*` — subsurface·translucency·`renderPath`와 `SceneFrameSettings`): 레벨 viewport·Tryout·미리보기가 같이 쓴다(Sandbox ScreenHost가 손으로 채우던 것의 공용판).
   - 셰이더: Renderer·RendererShaders·WorldIntegration은 onRequest로 `Load(EditorFramework)` 때 시작하고 Freeze 전에 셰이더 타입을 등록한다. **Freeze 뒤 적재하는 모듈은 셰이더 타입을 등록할 수 없다.** `StandaloneShaderHost.h` 주석("엔진 렌더러를 쓰는 프로그램은 이것 대신 …")을 이 구성에 맞게 고친다. Renderer 설정(`render.*`)이 호스트 설정 읽기 전에 등록되는지(`RendererSettings.h` 규칙) onRequest 적재에서 확인한다.
2. **EditorViewport(새 모듈).**
   - `EditorViewportView`(UI 요소): 서비스에서 렌더 타깃을 받아 이미지로 그린다. 배치 크기로 리사이즈를 요청한다. 포인터·키 입력을 조작으로 넘긴다. 장면 프레임이 나올 때 `InvalidatePaint`(STD197).
   - `EditorViewportCamera`(값): 위치·회전·화각·직교 폭·보기 종류(원근·여섯 직교)·orbit LookAt.
   - `EditorViewportNavigation`: 입력 이벤트 → 카메라 변화(순수 함수 + 상태 — 시험이 이벤트 열로 돌린다).
   - `EditorViewportViewDesc`: 카메라·크기·대상 → `ViewDesc`. view마다 늘리는 `frameIndex`, 보기 종류 전환·Frame Selected 순간 이동의 `cut`, `editorView`(호출자가 정한다 — Tryout 게임 view는 거짓)를 채운다.
   - World 소스와 카메라 소스는 서비스 view 등록 API가 맡는다(개정 8 — 따로 추상을 두지 않는다): `AddView(World&, SceneViewProvider&)`의 World가 World 소스, 공급자가 카메라 소스다. 레벨 viewport는 편집 World와 패널 공급자, Tryout(ST10e)은 Tryout World와 게임 카메라 공급자를 건다(37.12절 2).
3. **LevelEditor.**
   - `LevelViewportPanel`(패널 ID `LevelViewport` — 셸 자리 패널을 뺀다): 툴바 + `EditorViewportView`. 편집 레벨 세션 관찰자로 World가 바뀌면 view 토큰을 다시 건다(STD200).
   - 툴바 메뉴 등록(`LevelEditor.ViewportToolbar`)과 명령(보기 종류·Realtime·Frame Selected).

### 37.5 시험

- **셸 self-test(ST9b1):**
  - Thread lane에서 장면 렌더러가 열린다.
  - 시험 입구로 기하 없는 안개 장면 packet(렌더 41.6c절 시험 장면)을 UI 렌더 타깃에 그린다. 프레임마다 안개 색을 바꾸고, 창 캡처(`LaneUiRenderer::RequestCapture`·`WaitCapture`·`TakeCapture`)가 그 프레임 색인지 단언한다(지연 0을 명시 gate로 — `SceneLaneRendererStats`는 Thread lane에서 읽지 않는다).
  - 리사이즈한 프레임의 캡처도 새 크기·이번 색이다.
  - 기존 self-test는 그대로 PASS다.
- **EditorTests(ST9b2):**
  - 조작 이벤트 열 → 카메라: 원근 비행(아무 단추, Ctrl·Alt면 꺼짐), 비행 키 W·A·S·D·Q·E·R·F·Z·C, 둘러보기, 가운데 평행 이동, 휠 앞뒤 96 cm, 비행 중 휠 속도 ±10%, orbit·dolly, 직교 오른쪽 평행 이동·왼쪽+오른쪽 확대·휠 확대.
  - Frame Selected 틀(순수 함수 — bounds를 주면 카메라·LookAt. 실제 메시 bounds는 SP-AS5 뒤).
  - view 채우기: 크기·대상·투영·`frameIndex` 증가·`cut`.
  - 크기 규칙: DPI 1.5에서 물리 픽셀 반올림, 크기 0이면 view 없음.
  - Realtime 값·바뀜 통지(저장 왕복은 ST9b3 — STD203).
- **EditorTests(ST9b3 — 서비스):** 37.12절 8이 자세하다.
  - Realtime 저장 왕복(STD203)과 프로젝트 없을 때 메모리 + Info.
  - view 토큰: 9개째 공급자 Error 한 번, 토큰을 놓으면 빠짐, 슬롯 재사용 generation.
  - 레벨 Close·Open 뒤 view 다시 걸기(패널 관찰자).
  - 패널을 닫고 다시 연 뒤 남은 UI 텍스처 0과 종료 뒤 연결 `WorldCount` 0·남은 handle 0은 실제 서비스가 있어야 하므로 ST9b4 self-test다(개정 8).
- **셸 self-check(ST9b3):** 패널이 자리 패널을 대신함, 툴바 묶음 순서(Camera·View Modes·Performance and Scalability·Settings), 보기 종류 전환, 보기 모드 전환, Realtime 토글. snapshot에 툴바와 안내 글, 레벨이 열린 검사에서는 툴바 콤보 메뉴를 하나씩 연 캡처(`LevelViewportMenu1.ppm`부터, 개정 27).
- **ST9b4:** snapshot — Cube 하나 든 레벨이 보인다. 카메라를 움직이면 바뀐다. Realtime 끔에서 메시가 Ready가 되면 다시 그린다.

### 37.6 단계

| 단계 | 내용 | 막힘 |
|---|---|---|
| ST9b1 | UI 툴킷 33장에 pre-draw hook을 먼저 적는다. `UiWindowSet` pre-draw hook(`Step`·`RenderNow`), `EditorLaneProcessor`, `ShellSceneRendering` 뼈대(연결 없음·렌더 타깃·시험 입구), `FillEditorViewSettings`, 셸 링크에 Renderer, `StandaloneShaderHost.h` 주석 | 없음 |
| ST9b2 | `EditorViewport` 모듈: 요소·렌더 타깃 리사이즈·카메라·조작·view 채우기·Frame Selected 틀·Realtime 값(37.11절) | 없음 |
| ST9b3 | `LevelViewportPanel`·툴바·명령 셋 "EditorViewport"·보기 모드·셸 view 등록부·view 토큰·Realtime 저장(STD203)·Frame Selected bounds. 배치 위치를 viewport 카메라 앞 일정 거리로(36.6절 3·STD186 — picking 없이). 세부 37.12절(개정 8), 리뷰 반영 개정 11 | 없음(장면은 연결이 생기는 ST9b4 전 안내 글) |
| ST9b4 | 편집 World subsystem(STD194 — 개정 8에서 ST9b3에서 옮김: 연결과 함께 붙인다). SP-AS5 소스로 연결·캐시를 만들고(소스를 만들어 서비스로 올리고 셸 프레임마다 `Tick`하는 일은 39장 ES4 `ShellAssetSource`가 먼저 한다. ST9b4는 호스트 `Start`를 장면 렌더러 셰이더 타입 등록부 Freeze 뒤로 옮겨 머티리얼 구독자를 붙인다 — 39장 STD214. 소스는 셸 viewport·Tryout의 모든 `AssetManager` 뒤 파괴)(연결이 생기면 열린 레벨 Render 상태 재등록 — STD194) 편집 World를 그린다. 호스트 `TextureRenderCache`와 lane 통지 나눔. 세부 37.13절(개정 11) | SP-AS5, 렌더용 파생 데이터(37.8절) |

ST9b와 함께 정리할 다른 장 항목: 36장 STD187 (3) viewport로 끌어 놓기(ST9c), 29장 STD116 구성 요소 트리(ST9b와 함께), 20장 모드 콤보, 07장 viewport 합성 서술(이제 UI 렌더 타깃 — 렌더 41장 VT4).

### 37.7 UE와 다른 점

1. 보기 모드는 렌더러 `RenderViewMode` 여섯(Lit·Unlit·Wireframe·Detail Lighting·Lighting Only·Reflections — SP-RN6, 개정 8)이다. UE의 최적화·버퍼 시각화 보기 모드와 Lit Wireframe은 렌더러에 대응이 생길 때 넣는다. Path Tracing은 렌더러가 그리게 될 때 넣는다. Dynamic Channels는 대응 기능이 생길 때 넣는다. Performance and Scalability에는 Realtime만 있다. Show 하위 메뉴는 첫 항목과 함께 넣는다(ST9c).
2. 편집 World 시계는 프레임마다 실제 프레임 시간만큼 흐른다(개정 21, 37.18절 STD278 — UE `LEVELTICK_TimeOnly`의 시간 진행). UE가 Realtime viewport에서 하는 `LEVELTICK_ViewportsOnly`의 Actor Tick(`ShouldTickIfViewportsOnly`)은 아직 없다 — viewport 전용 Tick이 생기면 맞춘다. 화면을 맞추는 World subsystem만 `TickInEditor`로 돈다([엔진 런타임 16.9절](../EngineRuntime/16-Subsystems.ko.md) ERD202). 프레임 끝 갱신(미룬 편집 효과·시스템 상태 다시 보내기·파괴 정리)은 Tick 없이 매 프레임 한다(37.14절 4b STD232). `EditorLevelSessionConfig::timeStep` 주석("편집 World는 viewport가 Tick한다, ST9b")을 이 결정에 맞게 고친다(ST9b3).
3. SP-AS5 전에는 장면이 없다(STD193).
4. Realtime 설정은 ini 대신 편집기 설정(Settings)에 남는다(31장 규칙).
5. 첫 판에서 뺀 것: Camera 메뉴의 Frame and Clip·near·far 평면, Settings의 Mouse Sensitivity·반전·제스처·Advanced Settings, viewport 카메라 위치의 레벨별 저장(UE는 viewport·레벨마다 저장한다), Realtime 밖의 viewport별 저장(UE `FLevelEditorViewportInstanceSettings`의 보기 종류·원근·직교 보기 모드·화각·카메라 속도 — 개정 8). 배치 분할(ST9c 이후)과 함께 다시 본다.
10. 배치 위치는 화면 가운데 광선이 아무것도 맞지 않은 갈래만 있다(picking이 없다 — ST9c). UE는 마지막 커서 자리 광선이 맞는 곳(`GEditor->ClickLocation`)이고, 맞는 곳이 없으면 카메라 앞이다. 격자 맞춤(`SnapPointToGrid`)도 격자와 함께 ST9c다(개정 8).
11. Actor 배치 거리의 원기둥 반경은 늘 50 cm다(UE는 Actor 기본 객체의 컴포넌트 경계 원기둥이고 0이면 50 — 배치 목록의 타입은 메시가 없어 0이다. 에셋에서 끌어 놓기가 생기면 실제 반경을 쓴다 — ST9c, 개정 8).
6. 단순 요소 크기 배율은 첫 view 기준이다(렌더 41.6b절). viewport 여럿은 ST9c 때 다시 본다.
7. Frame Selected는 바로 옮긴다(`cut`). UE는 `TransitionToLocation`으로 짧게 움직인다 — 카메라 이동 애니메이션은 뒤에 넣는다(37.11절 3).
8. 직교 view 깊이 범위는 카메라 앞뒤 ±1048576 cm다. UE는 ±2097152 cm(near −`UE_OLD_WORLD_MAX`)다. Rocks 렌더러는 음수 near를 받지 않아 카메라를 뒤로 물려 같은 꼴을 만든다(37.11절 4).
9. 숫자 키패드 카메라 조작(UE `bUseNumpadCameraControl`)과 trackpad 제스처, 실험 내비게이션(Shift 비행), 비행 회전 키는 아직 없다.

### 37.8 선행 요청

| ID | 내용 | 맡는 쪽 | 쓰는 단계 |
|---|---|---|---|
| SP-AS5 | 에디터 에셋 소스 `EditorAssetSource`(35장 STD177 — AssetSystem 22장 개정 4: 셸은 소스 하나를 공유하고 `AssetManager`는 Engine마다 따로다. 셸 viewport의 `AssetManager`는 `CreateEngineAssetManager`로 만든다). 소스는 프로세스 안 cook-on-the-fly라 텍스처 mip·메시 버퍼가 온다 | 런타임 세션(AS5a–AS5f) | ST9b4 |
| SP-AS6 | 개발 머티리얼 셰이더 공급(SP-AS5 소스가 주지 않음 — 그 전에는 렌더러가 머티리얼마다 엔진 기본 머티리얼로 그린다, Renderer RS0b) | 머티리얼 세션 | ST9b4 머티리얼 |
| SP-RN6 | 편집 보기 모드(Unlit·Wireframe·Detail Lighting·Lighting Only·Reflections — UE `EViewModeIndex`)를 `ViewDesc`에 — 끝(`ViewDesc::viewMode`·`RenderViewMode`) | 렌더 세션 | ST9b3 View Modes |
| SP-RN7 | 끝(`EngineLoopHooks::OnSubsystemsReady` — [53장](53-TryoutViewport.ko.md) STD381). Tryout Engine의 `RenderSceneEngineSubsystem`에 셸 공유 연결을 붙이는 hook(기본 맵 열기 전 — `Engine::Initialize` 안 `OnEngineReady` 전) | 런타임 세션 | ST10e |

### 37.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 32 | 2026-12-28 | 편집 viewport가 World 프레임마다 자기 시점을 World의 효과에 알림(37.21절 STD414 — Plume 요청 PUO33). 레벨 viewport, 조종을 놓은 화면, 에셋 미리보기에 적용 |
| 22 | 2026-12-22 | 노출 덮어쓰기(렌더러 51.4.6절 PP1f5): Camera 메뉴 Exposure 묶음, 저장 값 둘, `LevelViewportPreferences`가 viewport 값 전부를 읽고 씀 |
| 14 | 2026-12-18 | 바닥 격자·축 표시(37.14절 — 사용자 보고 "격자도 축 표시도 없다"): 공급자 view별 편집 단순 요소(STD222), 단계·거리 흐려짐 선 격자(STD223), 편집 합성 알파 블렌드(STD224 — 렌더 경계), Show 메뉴 Grid(STD225 — STD196 갱신), 축 표시(STD226). 격자 맞춤·Snapping은 ST9c 그대로 |
| 15 | 2026-12-19 | 격자 일렁임(37.14절 4a STD231 — 사용자 보고 "Lit에서 가만히 있어도 격자가 일렁인다, Unlit은 괜찮다"): 편집 합성 선을 TAA jitter 없는 행렬로 만들고, 합성 PS가 장면 깊이를 jitter만큼 옮긴 자리에서 겹선형으로 읽어 부드러운 깊이 여유로 판정(렌더러 39.5b절 개정 484) |
| 16 | 2026-12-19 | 편집 World 프레임 끝 갱신(37.14절 4b STD232 — 사용자 보고 "큐브 같은 오브젝트를 배치해도 안 보인다"): 편집 World는 Tick하지 않아 미룬 편집 효과·시스템 상태 다시 보내기가 돌지 않았다. `World::UpdateEditorFrame`·`HasPendingFrameUpdates`, `EditorLevelSession::UpdateWorldFrame`, 셸 장면 프레임 hook 맨 앞에서 부름. 37.7절 2 갱신. 격자 jitter 번호 STD227 → STD231(36장 기본 도형과 겹침) |
| 17 | 2026-12-19 | orbit(Alt + 왼쪽) pitch 부호를 UE `ComputeOrbitMatrix` 기준으로 바로잡음(pitch += dy × S — 위로 끌면 올려다본다, 사용자 보고) |
| 18 | 2026-12-19 | 37.15절: 가운데 끌기 반전 설정 `LevelViewportControlSettings`(STD233 — UE `bInvertMiddleMousePan`, 기본 끔, 사용자 결정 "UE 기본 유지 + 설정 추가"), Outliner Actor 줄 더블클릭 = 모든 레벨 viewport Frame Selected(STD234 — UE `OnItemDoubleClick`, 사용자 보고), 원근 Frame Selected 거리 × 1.5(STD235 — UE보다 여유, 사용자 보고 "너무 가까이 포커싱") |
| 19 | 2026-12-19 | 37.16절: view가 World에 걸린 뒤 렌더 캐시 로드·업로드가 처음 다 끝난 프레임의 view에 cut(STD236 — UE는 맵을 동기로 읽어 첫 프레임에 내용이 있다, 사용자 보고 "큐브가 맨처음에 매우 밝게 빛나"). 37.15절 2 설정 읽는 때(시작·Sync 알림)·없을 때 Warning 한 번, 4 시험 이름을 구현에 맞춤 |
| 20 | 2026-12-19 | 37.17절: Outliner가 처리하지 않은 키 중 선택에 쓰는 viewport 명령(Frame Selected — UE 레벨 에디터 범위, 선택·변환 모드(Q·W·E·R)·순환·좌표계 — 사용자 요청으로 UE보다 넓힘)을 지금 viewport가 받는다(STD276 — 사용자 보고 "더블클릭으로 포커스한 뒤 W·E·R이 viewport를 눌러야만 된다"). `EditableText`가 글자를 만드는 누름을 삼킨다(UE `HandleKeyDown` — 입력 상자에서 치는 글자가 명령을 부르지 않게) |
| 21 | 2026-12-19 | 37.18절: 편집 World 시계를 프레임마다 실제 프레임 시간만큼 진행한다(STD278 — 사용자 보고 "뷰를 조작하지 않아도 어두워지는데 매우 느리게 어두워진다"). 원인: 편집 World가 Tick하지 않아 `LastStep` delta가 0이고, view delta가 최소 프레임 시간(0.0005초)으로 올라가 노출 적응이 실제의 약 1/33로 흘렀다. `World::UpdateEditorFrame(realDeltaSeconds)`, `EditorLevelSession::UpdateWorldFrame(realDeltaSeconds)`, 셸 장면 hook이 단조 시계로 잰다. 37.7절 2 갱신 |
| 32 | 2026-12-28 | 37.13절 4 STD358: Realtime이 꺼진 viewport를 가상 텍스처가 자리 잡을 때까지 다시 그림 |
| 31 | 2026-12-27 | 37.20절: 보기 모드와 표시 항목을 화면마다 쥐는 공용 부품 `EditorViewportDisplay`, Show 메뉴의 Use Defaults와 Post Processing. Tryout 게임 화면의 툴바도 같은 부품을 쓴다(53.5절) |
| 30 | 2026-12-26 | 37.19절: 편집 World의 디버그 글자(STD377), Show 메뉴의 Navigation(STD378). 공급자에 `OnWorldFrameStarting`, viewport에 `SetOnCameraChanged`, 투영에 `ViewProjection()`, 툴바 대상에 추가 표시 명령 |
| 29 | 2026-12-26 | 37.13절 4 STD358: 후처리 볼륨이나 설정이 바뀌면 Realtime이 꺼진 viewport도 다시 그림(원격 접속에서 머티리얼 미리보기의 후처리 끄기가 보이지 않아 찾음) |
| 28 | 2026-12-24 | 37.10절 1: 셰이더 묶음 교체를 장면 프레임도 받음 — UI 프레임만 받아, 창이 바뀌지 않는 동안 숨은 타깃만 그리는 썸네일이 새로 컴파일한 머티리얼 묶음을 끝내 받지 못했다 |
| 28 | 2026-12-26 | 37.10절 1: lane이 시작 대기를 실패로 보지 않으므로 셸의 되풀이 대기를 지움 |
| 27 | 2026-12-24 | 37.10절 1: 셰이더 캐시가 빈 첫 실행에서 렌더 lane 시작이 대기 진단 상한(120초)을 넘겨도 셸이 닫히지 않고 끝날 때까지 기다림 |
| 25 | 2026-12-22 | 37.17절 2·5: Inspector 컴포넌트 트리의 키 전달(`LevelViewportKeys`), viewport Delete, 맞추기 요청 알림(47장 CT3) |
| 24 | 2026-12-22 | 37.13절 4 STD299: 레벨을 닫거나 바꾸면 새 World의 첫 장면 프레임까지 viewport가 배경만 그린다(닫은 레벨의 마지막 그림이 "Open a level to view it here." 아래 남던 결함 — self-test 녹화에서 찾음) |
| 23 | 2026-12-22 | 37.13절 5: 셸 종료 때 연결을 멈춰 엔진 기본 머티리얼까지 렌더러에서 빼고 lane이 끝낼 때까지 기다린다(닫을 때 "has no artifact" 오류 — 렌더러가 해제된 쿠킹 데이터를 읽던 결함). 개정 22는 렌더 PP1f5(노출 고정) 몫이다 |
| 13 | 2026-12-18 | 실행 고침: 카메라를 움직이거나 크기를 바꿔도 viewport 화면이 그대로였음 — 장면은 매 프레임 그렸으나 창은 그리기 목록이 같아 제출하지 않음. 그려진 장면 프레임이 타깃 내용 바뀜을 UI 렌더러에 알리고 그 텍스처를 그리는 창이 다시 제출(UI 툴킷 41.18절, `ShellSceneRendering::NoteTargetDrawn`) |
| 12 | 2026-12-18 | 묶음 빌드 뒤 실행 고침(37.12절 6): 첫 배치에서 지은 툴바를 배치 전에 잼(셸 첫 프레임 InvalidArgument), 시험 `LevelViewportPanel_ToolBarArrangesOnFirstFrame` |
| 11 | 2026-12-18 | ST9b4 세부(37.13절): 셸 viewport 장면 재료 `ShellSceneConnection`(바깥 표 뒤·레벨 재료 앞, `Start`는 원천 뒤·열린 레벨이면 Error — 재등록 길 없음), STD214 마무리(원천 `shaderTypes`), `ComponentAssetLoader` 바깥 계약 키 `AssetManager`, 프레임(에셋 Pump·GC, lane 통지·캐시·연결, 준비 전·실을 것 없음은 slot을 놓음, World가 0이 된 프레임 한 번 더), 바뀜 마커(`render::HasSceneChanges`·`NotifySceneChanged`), viewport 다시 그리기(`EditorViewportRedraw`), 종료 순서, 서비스 API, 의존, 시험. ST9b3 리뷰 반영: 원근에서만 FOV, 창 바뀌면 툴바 다시 짓기, FOV 범위 공용 상수, Frame Selected는 파괴 대기 컴포넌트 제외·목록 실패 Warning, Tryout 키 양보 공용 함수, 모듈 종료는 패널 먼저, 지금 viewport는 누름만(37.12절 5), 저장 값 헤더 분리, 키 F 시험은 패널 키 경로. ST9b4 리뷰 반영: lane 통지는 연결이 없어도 늘 거둠, 실을 것 없는 프레임은 `Commit(true)`(텍스처 Release 표지), 반복 오류 한 번만(통지·BuildFrame·프레임), BuildFrame 실패에도 시험 일은 보냄, 바뀜 마커는 이번 프레임에 그린 공급자 건너뜀·빈 장면 id 안 적음, 유휴 대기에 viewport 에셋 일, GC 재시도는 단조 초, 준비 서비스 없음은 Error, 종료 첫 단계 `FlushConnection`, self-test는 Realtime 꺼짐도 Step 두 번 안에, 시험 보강(칸 모두·배선·ViewSource), STD202 한계 기록 |
| 10 | 2026-12-18 | ST9b3 구현 세부(37.12절 11): EditorViewport 의존·RocksStrata 동적 모듈·화각 설정·휠 속도 하한, 셸 자리 패널 제거(닫힌 자리 선언은 그대로)·`ShellMenuToolBar` 공개, 패널 재료·Realtime 저장 참조 수, 툴바는 첫 배치에서 짓기·모듈 객체 등록, 콤보 SVG 아이콘(Performance and Scalability·Settings는 아이콘만), 지금 viewport는 누름 미리 보기, 배치 위치 유한 값 거부·원점이면 루트 위치 쓰기 없음, Frame Selected bounds는 파괴 대기 제외 |
| 9 | 2026-12-18 | ST9b2 리뷰 반영(37.11절 1·3·5·6·7): 직교 왼쪽+오른쪽 확대는 픽셀 그대로 1 + 절댓값(dy) ÷ 200·위로 끌면 멀어짐(UE `TranslateDelta`·`MoveViewportCamera` 확인), Ctrl 끌기 멈춤·orbit은 Alt만(`ShouldPanOrDollyCamera`·`ShouldOrbitCamera`), pitch 90 − 0.0001, 직교 휠 칸마다 곱, 키 누름 기억·놓기는 쓴 키만·`NeedsTick` 비행 키는 단추 있을 때만, `Tick`은 Alt만일 때 쉼, 커서 잠금은 첫 이동, 마지막 단추 놓기의 capture 상실은 키를 지킴, 타이머 실패 로그 한 번, `SetCamera`·`FrameEditorViewportBox` 유한 값 거부(`Result`), 의존 목록 바로잡음 |
| 8 | 2026-12-18 | ST9b3 세부(37.12절 — 서비스 view 등록부·공급자, 레벨 viewport 패널(셸 자리 패널 대신)·툴바·명령 셋 "EditorViewport"·보기 모드 여섯·Realtime 저장 map·원격 세션 판정·배치 위치·Frame Selected bounds·시험). 편집 World subsystem(STD194)은 ST9b4로, World·카메라 소스 추상은 view 등록 API로 대신(37.4절 2). STD196 보기 모드 여섯·Show는 ST9c, STD203 map 모양. 37.5절 패널 닫기·종료 handle 시험은 ST9b4 self-test로. 37.7절 1·5 고침, 10·11 더함. SP-RN6 끝 표시. 37.11절 1 모듈 객체가 명령 셋을 등록 |
| 7 | 2026-12-18 | ST9b1 리뷰 반영(37.10절 1 — lane 시작을 마커로 확인, 한계 둘: 엔진 셰이더 감시 교체·프레임 slot), ST9b2 세부(37.11절 — 모듈·카메라 값·UE 조작 식·view 채우기·Frame Selected 틀·요소·시험). Realtime 저장(STD203)과 World·카메라 소스 추상은 ST9b3으로. 37.7절 7–9(Frame Selected 바로 옮김·직교 깊이 범위·빠진 조작). 용어 원천→소스·표→테이블·표지→마커 |
| 6 | 2026-12-18 | ST9b1 세부(37.10절): `EditorLaneProcessor` 재료(호스트 서비스의 공유 slot 테이블·자기 scheduler)와 자원 판 장면 렌더러 Open, `ShellSceneRendering` 렌더 타깃·`Frame`·시험 입구(`SubmitTestFrame`·`RemoveTestScene`, 시험 세션 id), `FillEditorViewSettings`·`EditorSceneFrameSettings`, Renderer 공개 의존, self-test 우세 채널 단언 |
| 5 | 2026-12-16 | 37.2절 "편집 World는 World Subsystem 없이" 사실을 설계 때 사실로 표시(40장 WS1이 catalog subsystem·셸 설정 문맥으로 바꿈). STD194의 subsystem 목록은 catalog 경로, `outerSubsystems`는 ST9b3이 더한다 |
| 4 | 2026-12-15 | 소스 호스트(만들기·서비스·`Tick`·파괴 순서)는 39장 ES4가 먼저 한다. ST9b4는 호스트 `Start`를 셰이더 타입 등록부 Freeze 뒤로 옮기는 일이 남음 |
| 3 | 2026-12-15 | SP-AS5 설계 확정(AssetSystem 22장 개정 4)에 맞춤: 37.8절 SP-AS5 — 소스 하나 공유·`AssetManager`는 Engine마다(`CreateEngineAssetManager`), SP-AS6 행(머티리얼 셰이더), ST9b4에 소스 Tick·파괴 순서 |
| 2 | 2026-12-14 | 설계 리뷰 반영. 장면 프레임은 배치 뒤·그리기 앞 hook(STD199 — `Step`·`RenderNow`). Realtime은 `InvalidatePaint`와 연결 변경 다시 그리기, Tryout 중 꺼짐(STD197), Realtime 자리는 Performance and Scalability·Ctrl+R, 저장 키·EditorTests(STD203). 편집 World는 `outerSubsystems`로 만들 때 연결(STD194). view 토큰·handle 다시 읽기·World 수명(STD192·STD200), 종료 순서(STD201), 건너뛰기(STD202). Path Tracing 항목 뺌. 렌더 타깃은 서비스가 소유. view 채우기에 `frameIndex`·`cut`·`editorView` 호출자 결정, 공용 `FillEditorViewSettings`. 처리기 재료·셰이더 등록 시점 바로잡음. UE 조작·속도 사실 바로잡음(아무 단추 비행, R·F·Z·C, 휠 96 cm, 직교 marquee, Frame Selected). 시험 절(37.5) 새로 둠, ST9b1 시험은 Thread lane·캡처·프레임마다 색. 선행 SP-RN7, SP-AS5 파생 데이터 확인 |
| 1 | 2026-12-14 | 첫 설계: UE 확인 사실(렌더 타깃·모듈·툴바·Realtime·속도·조작), STD189–STD198, 구조, 단계 ST9b1–ST9b4, UE와 다른 점, 선행 SP-AS5·SP-RN6 |

### 37.10 ST9b1 세부(개정 6)

1. **처리기 `EditorLaneProcessor`**(EditorFramework 비공개 `Rendering/EditorLaneProcessor.h`).
   - 생성자는 allocator와 공유 상수 slot 테이블(`render::SharedConstantSlotTable`)을 받는다. 셸은 테이블을 호스트 서비스의 `render::EngineShaderHost`(`StandaloneShaderHost`가 붙인 호스트)에서 찾는다. 없으면 Error와 `ShellExit::LaneFailed`다.
   - 자기 `WorkerScheduler`(가시성 ParallelFor — 장면 렌더러보다 오래 산다)를 갖는다. 장면 렌더러 desc는 `RendererDesc{&scheduler, DefaultFrameSlots}`와 `RendererGpuDesc::builtinResources = &resources.Builtins()`다(Sandbox `ScreenRenderer`와 같다).
   - `OnLaneStart`: `StandaloneShaderHost::OpenShaders` → `UiLaneRenderer::Open(device, resources, RGBA8UnormSrgb)` → `SceneLaneRenderer::Open(context, resources, slots)`(자원 판 — 감시 재컴파일 교체는 UI 프레임과 장면 프레임이 각자 맨 앞에서 `ApplyShaderUpdates`로 적용하고 장면 렌더러는 Project 집합 epoch를 따른다. UI 프레임만 적용하면 창이 바뀌지 않는 동안 숨은 타깃만 그리는 썸네일이 새 묶음을 끝내 받지 못한다). 하나라도 실패하면 원인 Error와 lane 시작 실패다(셸 종료 `LaneFailed` — 장면 없이 UI만으로 열지 않는다). Thread lane `Start`는 `OnLaneStart`를 기다리지 않으므로 셸은 UI 렌더러를 만든 뒤 마커 하나(`LaneUiRenderer::Flush`)를 기다리고 `RenderLane::IsReady`를 본다(lane 작업은 차례대로 돌아 마커 앞에 시작 작업이 끝난다 — 개정 7). 셰이더 캐시가 빈 첫 실행은 엔진 셰이더를 모두 컴파일하느라 오래 걸린다. 렌더 lane은 시작 작업이 끝나기 전의 대기를 실패로 보지 않으므로(RenderBase 5.2절) 셸은 한 번만 기다린다(그동안 시작 화면이 남은 셰이더 수를 보인다). 처리기의 시작 실패만 `LaneFailed`다(개정 28).
   - 한계(개정 7): 장면 렌더러는 Project 집합 epoch만 따른다. 엔진 셰이더 집합의 감시 재컴파일 교체는 따르지 않는다(lease가 옛 집합을 쥐어 안전하지만 엔진 셰이더를 고친 뒤 장면은 옛 셰이더로 그린다). 렌더 세션에 알린다(묶음 끝).
   - 한계(개정 7): 셸 프레임 하나가 lane 프레임 slot 둘(장면·UI)을 쓴다. `DefaultFrameSlots` 2면 CPU와 GPU가 겹치지 못한다. ST9b3에서 실제 장면으로 재서 slot 수를 늘리거나 장면·UI를 한 lane 프레임에 합칠지 정한다.
   - `OnLaneStop`: 장면 Close → UI Close → 자원 Retire(STD201). lane 펌프는 `StandaloneUiLaneProcessor::Pump()` 그대로다.
2. **서비스 `ShellSceneRendering`**(공개 `EditorFramework/Rendering/ShellSceneRendering.h`, 셸 수명).
   - `RunShell`이 lane·처리기·UI 렌더러 뒤에 만들고 `RunWindows`가 끝난 뒤(패널·레벨·Tryout이 먼저 부서진 뒤), lane Shutdown 전에 부순다. 패널은 `PanelContext::scenes`로 받는다(셸 밖 시험 패널은 null).
   - 렌더 타깃: `CreateRenderTarget(width, height)`는 UI 렌더 타깃(`Rgba8Srgb`, 샘플 Image)의 `ui::UiTextureId`를 준다. UI는 그 id를 이미지로 그린다. `ResizeRenderTarget(id, width, height)`, `ReleaseRenderTarget(id)`, `RenderTargetHandle(id)`(UI 렌더러 `HandleOf` — 리사이즈하면 바뀐다), `LiveRenderTargets()`다. 서비스가 만든 id만 받는다(다른 id는 InvalidArgument, 크기 0도 InvalidArgument). 소멸 때 남은 타깃은 수를 Warning 한 줄로 남기고 놓는다.
   - `Frame()`: 33.22절 그리기 앞 hook에서 돈다. ST9b1에는 연결이 없어 시험 프레임만 보낸다. 보낼 것이 없으면 `BeginFrame`을 부르지 않는다(STD202).
   - 시험 입구 `SubmitTestFrame(const ShellSceneTestFrame&)`: 칸은 대상 id와 안개 색(`Vec3d` inscattering)이다. 다음 `Frame()`이 시험 장면 packet 하나·view 하나를 보낸다. 시험 장면 id의 세션은 `ShellSceneTestSession`(uint64 최댓값 — 연결이 주는 세션과 겹치지 않는다)이다. view는 대상 크기 전체이고 AA 없음·AO 0이다(렌더 41.6c절 시험 view 값). 안개는 매번 바뀜 마커를 단다. 대기는 하나다(두 번째는 Busy). `RemoveTestScene()`은 다음 `Frame()`이 그 장면을 제거 목록으로 보낸다. 대상 handle이 비었으면 그 프레임을 `Abandon`하고 Error다.
   - `FramesSubmitted()`는 보낸 장면 프레임 수다(self-test 단언용).
   - `CaptureRenderTarget(id, rgba)`: UI 렌더러 캡처(`RequestCapture`·`WaitCapture`·`TakeCapture`)로 타깃을 읽는다(그 앞에 보낸 장면·UI 프레임 뒤 — lane 마커를 기다린다). viewport 화면 찍기와 self-test가 쓴다.
3. **view 설정 공용 함수**(공개 `EditorFramework/Rendering/EditorViewSettings.h`).
   - `FillEditorViewSettings(render::ViewDesc&)`: Renderer 설정을 view에 싣는다 — `renderPath`, TAA 방식, subsurface 열둘(투과 거리·enable·scale·half res·subpixel 문턱·표본 집합·필터·force separable·Burley 다섯), 분리 반투명 둘. Sandbox `ScreenHost::SceneViewOf`와 같은 설정 함수를 쓴다. 화면 비율(view 사각형)은 view 채우기(ST9b2)가 한다.
   - `EditorSceneFrameSettings()`: `SceneFrameSettings`의 subsurface 표본 채널과 이방성(`render.max_anisotropy`)이다.
4. **셸 링크.** EditorFramework 공개 의존에 Renderer를 더한다(공개 헤더가 `ViewDesc`·`SceneFrameSettings`를 쓴다). Renderer는 호스트 폐포 밖이라 onRequest 행이 되어 `Load(EditorFramework)` 때 시작하고, Freeze 전에 셰이더 타입·공유 slot·`render.*` 설정을 등록한다. 묶음 끝 빌드의 self-test가 확인한다(셰이더 타입이 없으면 lane 시작이 실패한다). `StandaloneShaderHost.h`의 "엔진 렌더러를 쓰는 프로그램은 이것 대신 …" 주석은 "에디터 셸은 같은 호스트로 UI와 장면 렌더러를 한 처리기에 연다(Strata 37장)"로 고친다.
5. **self-test**(`ShellSelfTestScenes.cpp` — `ShellSelfTest.cpp`가 커서 파일을 나눈다).
   - 64×64 타깃을 만든다. 안개 색 셋(빨강·초록·파랑 우세)을 프레임마다 `SubmitTestFrame` → `Step` → 대상 캡처(`RequestCapture`·`WaitCapture`·`TakeCapture`)로 돈다. 가운데 픽셀의 가장 큰 채널이 이번 색 채널이고 나머지 둘보다 크다(톤 매핑·노출은 값을 바꾸지만 우세 채널은 지킨다).
   - 96×48로 리사이즈한 프레임의 캡처는 새 byte 수(96×48×4)이고 이번 색이다.
   - 시험 장면을 빼는 `Step` 뒤 타깃을 놓으면 `LiveRenderTargets()`가 0이다. 보낸 장면 프레임 수는 다섯이다(색 셋·리사이즈·제거).

### 37.11 ST9b2 세부(개정 7)

UE 5.8 확인 위치(경로 약어 UE/ — 37.1절): `UE/Editor/UnrealEd/Private/EditorViewportClient.cpp`(아래 "EVC"), `UE/Editor/UnrealEd/Private/CameraController.cpp`, `UE/Editor/UnrealEd/Public/Settings/EditorViewportSettings.h`, `UE/Editor/UnrealEd/Classes/Editor/UnrealEdTypes.h`, `Engine/Config/BaseEditorPerProjectUserSettings.ini`.

1. **모듈 `EditorViewport`**(`Engine/Source/Editor/EditorViewport` — STD189).
   - 공개 의존: Core(수학), Input(키·마우스 단추), RenderData(`ViewDesc`), RenderBase(출력 handle), UiCore·UiFramework(요소). 비공개 의존: EditorFramework(`ShellSceneRendering`·`FillEditorViewSettings`). 모듈 입구는 엔진 모듈 규칙이 넣는다(개정 9).
   - 모듈 객체는 기본 구현이다(등록할 셸 확장이 없다 — 레벨 viewport 패널은 ST9b3 LevelEditor가 등록한다). 로그 카테고리 `EditorViewport`. 개정 8: ST9b3부터 모듈 객체가 명령 셋 "EditorViewport"를 등록한다(37.12절 3).
   - EditorTests 대상 모듈 목록에 더한다. RocksStrata에는 LevelEditor 의존으로 들어온다(ST9b3).
2. **카메라 값 `EditorViewportCamera`**(공개 `EditorViewport/EditorViewportCamera.h`).
   - 보기 종류 `EditorViewportType`: Perspective, Top, Bottom, Left, Right, Front, Back(UE `ELevelViewportType`의 원근과 여섯 직교 — Freelook 직교는 없다).
   - 원근 변환과 직교 변환을 따로 갖는다(UE `ViewTransformPerspective`·`ViewTransformOrthographic`). 변환은 위치·회전(UE pitch·yaw·roll 도)·LookAt(orbit 중심)이다.
   - 기본값(UE): 원근 위치 (0, 1024, 512)·회전 (−15, −90, 0)·LookAt 원점(`FViewportCameraTransform` 기본), 화각 90°(수평 — UE `ViewFOV`), 직교 위치 원점, 직교 확대 10000(`DEFAULT_ORTHOZOOM`).
   - 직교 확대 범위는 [250, 1e25]다(UE `MinimumOrthographicZoom` 250, `MAX_ORTHOZOOM`).
   - 직교 회전은 보기 종류로 정해진다(EVC `CalcSceneView`의 `ViewRotationMatrix`를 Rotator로 옮김 — 오른쪽·위·앞 축이 UE와 같다):

     | 종류 | UE | 회전(pitch, yaw, roll) | 앞 | 화면 오른쪽 | 화면 위 |
     |---|---|---|---|---|---|
     | Top | `LVT_OrthoXY` | (−90, 180, 0) | −Z | −Y | −X |
     | Bottom | `LVT_OrthoNegativeXY` | (90, 0, 0) | +Z | +Y | −X |
     | Left | `LVT_OrthoXZ` | (0, −90, 0) | −Y | +X | +Z |
     | Right | `LVT_OrthoNegativeXZ` | (0, 90, 0) | +Y | −X | +Z |
     | Front | `LVT_OrthoNegativeYZ` | (0, 180, 0) | −X | −Y | +Z |
     | Back | `LVT_OrthoYZ` | (0, 0, 0) | +X | +Y | +Z |

   - 직교 한 픽셀의 월드 길이는 확대 ÷ 7500 cm다(EVC `GetOrthoUnitsPerPixel` = 확대 ÷ (폭 × 15) × `ComputeOrthoZoomFactor`(폭 ÷ 500, `r.Editor.AlignedOrthoZoom` 기본 켬)). 보이는 폭은 그 값 × 픽셀 폭이다.
3. **조작 `EditorViewportNavigation`**(공개 `EditorViewport/EditorViewportNavigation.h` — UI와 무관한 상태 기계, 시험이 이벤트 열로 돌린다).
   - 입력: 단추 누름·놓음(왼쪽·오른쪽·가운데 + 수정키 Ctrl·Shift·Alt), 포인터 이동(물리 픽셀 — 창 좌표처럼 아래가 +), 휠(칸 수 — 위로 굴리면 +), 키 누름·놓음, 모두 놓기(초점·capture를 잃음), `Tick(초)`.
   - 아래 dx는 오른쪽 +, dy는 **위 +**(UE 마우스 Y)로 옮긴 값이다. S는 마우스 감도 0.2°/픽셀(UE `MouseSensitivty`), v는 카메라 속도(`CurrentSpeed` — 기본 1, [0.00001, 10000] — EditorViewportSettings.h).
   - 수정키(개정 9): orbit은 Alt만일 때다(Ctrl·Shift 없음 — EVC `ShouldOrbitCamera`). 그 밖에 Ctrl이 눌리면 원근·직교 모두 끌기가 카메라를 움직이지 않는다(EVC `ShouldPanOrDollyCamera` — Ctrl 끌기는 물체 조작·선택 몫, ST9c). Alt + Shift는 보통 끌기다.
   - **원근 끌기**(orbit 아님 — EVC `ConvertMovementToDragRot`):
     - 왼쪽만: 수평 앞뒤 이동 `(cos yaw, sin yaw, 0) × dy × v`, yaw += dx × S.
     - 오른쪽만: yaw += dx × S, pitch += dy × S.
     - 가운데: 카메라 기준 평행 이동 `회전 · (0, dx, dy) × v`(`bWorldSpaceVerticalPan` 끔).
     - 왼쪽+오른쪽: 세계 평행 이동 `(−dx sin yaw, dx cos yaw, dy) × v`.
     - pitch는 ±(90 − 0.0001)°로 자른다(UE `LockPitch` — 90 − `KINDA_SMALL_NUMBER`, 개정 9). LookAt은 같은 거리로 카메라 앞에 둔다(EVC `MoveViewportPerspectiveCamera` — 앞뒤 휠은 예외).
   - **orbit**(Alt만 + 원근, 비행 아님 — EVC `InputAxisForOrbit`·`ToggleOrbitCamera`):
     - 시작할 때 LookAt을 카메라 앞 직선에 다시 놓는다(거리 = (LookAt − 위치)·앞, 10 cm 아래면 10 cm — 앞뒤 휠이 LookAt을 지나쳐도 중심이 뒤에 생기지 않게. UE는 orbit 행렬로 회전을 다시 셈한다).
     - Alt + 왼쪽: yaw += dx × S, pitch += dy × S(위로 끌면 카메라가 아래로 돌아 올려다본다 — 개정 17), 위치 = LookAt − 거리 × 앞. UE는 `ConvertMovementToOrbitDragRot`가 Pitch = dy × S(`bInvertOrbitYAxis` 기본 끔)를 orbit 회전에 더하고, `ComputeOrbitMatrix`(LookAt 빼기 → yaw → roll 자리의 pitch → 거리)의 역행렬 원점에서 카메라 높이가 LookAt − 거리 × sin(pitch)라 pitch가 늘면 카메라가 내려간다(개정 16까지 부호가 반대였다 — 2026-12-19 사용자 보고 "alt + 마우스 드래그 했을때 pich 회전이 반대임").
     - Alt + 가운데: LookAt과 카메라를 `(오른쪽 × dx + 위 × dy) × v`만큼 옮긴다(카메라 축).
     - Alt + 오른쪽(또는 Alt + 왼쪽+가운데): 앞으로 `(dx − dy) × v`만큼 당긴다. LookAt을 지나지 않는다(거리까지).
   - **직교 끌기**(EVC `TranslateDelta`·`bPanMovesCanvas` 기본 켬): 오른쪽 = 화면을 잡아 끈다(위치 += (−오른쪽 × dx + 위 × (−dy)) × 직교 한 픽셀 — 내용이 포인터를 따라간다). 왼쪽+오른쪽 = 확대 비 `1 + |dy| ÷ 200`(dy는 픽셀 그대로 — EVC `TranslateDelta`가 (0, 0, Y)를 넘기고 `MoveViewportCamera`가 `CAMERA_ZOOM_DAMPEN`으로 나눈다), 위로 끌면 확대 × 비(값이 커져 멀어진다), 아래로 끌면 ÷ 비. 범위로 자른다(개정 9 — 개정 7의 한 픽셀 곱과 방향을 바로잡음). 왼쪽만은 marquee 선택이라 ST9c다(지금은 아무 일도 없다). 직교에는 orbit이 없다.
   - **휠**(EVC `InputKey` 3763–3788):
     - 원근·비행 아님: 앞으로 `앞 × 칸 × 3 × 32`(옛 테이블 `MouseScrollCameraSpeed` 5 → 3, `OnDollyPerspectiveCamera` — LookAt은 그대로). 기본 한 칸 96 cm.
     - 원근·비행 중: 속도를 칸마다 ±10%(`OnChangeCameraSpeed` — 범위로 자른다).
     - 직교: 한 칸 확대 비 1.125(1 + 25 ÷ 200), 위로 굴리면 확대 ÷ 비. 한 이벤트에 여러 칸이면 칸마다 곱한다(1.125^칸 — UE는 칸마다 `OnOrthoZoom`을 부른다, 개정 9). 포인터 아래 점을 고정한다(`bCenterZoomAroundCursor` 기본 켬).
   - **비행**(EVC `IsFlightCameraInputModeActive`·`UpdateCameraMovement`, `FEditorCameraController`):
     - 켜짐: 원근이고 단추가 하나라도 눌렸고(왼쪽은 잠금 없음, 가운데는 Alt 없음) Ctrl·Alt·Shift가 없을 때.
     - 키(UE 기본 묶음): W·S 앞뒤, D·A 오른쪽·왼쪽, E·Q 세계 위·아래, R·F 로컬 위·아래(누른 수의 합), Z·C 화각 넓힘·좁힘 — 비행 켜짐일 때만. 화살표 위·아래·오른쪽·왼쪽은 앞뒤·좌우, PageUp·PageDown은 세계 위·아래 — 수정키 없으면 비행이 아니어도 원근에서 늘 쓴다.
     - 키 상태(개정 9): 조작 키는 쓰지 않은 누름도 기억한다(UE Viewport `KeyState` — W를 누른 채 단추를 누르면 비행이 바로 간다). 누름을 쓴다고 답한 키만 놓기도 쓴다고 답한다(나머지 놓기는 다른 처리기 몫). `Tick`은 orbit 수정키(Alt만)일 때만 쉰다(EVC `UpdateCameraMovement` — `!ShouldOrbitCamera`).
     - 물리(`FEditorCameraController::UpdatePosition` — `bUsePhysicsBasedMovement`): 가속 = (회전·(앞, 오른쪽, 로컬 위 충격) + 세계 위 충격) × 20000 × v. 속도 += 가속 × dt, 속도 −= 속도 × min(10 × dt, 0.75), 위치 += 속도 × dt. dt는 1초로 자른다(`EditorMovementDeltaUpperBound`). 속도 크기가 0.0001 cm/s(UE `KINDA_SMALL_NUMBER`) 아래면 0이다. LookAt은 같은 거리로 카메라 앞에 둔다.
     - 화각(`UpdateFOV`·`ApplyRecoil`): 화각 속도 += 충격 × 1200 × dt, 화각 속도 −= 화각 속도 × min(10 × dt, 0.75)(0.0001 아래면 0), 화각 += 화각 속도 × dt, 범위 5°–170°. 처음 화각 충격이 올 때 원래 화각을 기억한다. 충격이 없고 비행 입력이 아니면(단추를 놓음) 화각 속도를 0으로 하고 원래 화각으로 돌아간다(차이 × dt × 10씩, 차이가 0.1° 이하면 붙이고 기억을 지운다).
   - 카메라를 바꾼 입력은 판(revision)을 올린다. 보기 종류 전환·`SetCamera`·Frame Selected는 다음 view에 `cut`을 단다(`TakeCut`). `SetCamera`는 위치·회전·LookAt·화각·확대 중 유한하지 않은 값이 있으면 `InvalidArgument`이고 아무것도 바꾸지 않는다(개정 9 — 조용히 고치지 않는다).
   - `NeedsTick()`은 움직일 키(화살표·PageUp·PageDown, 또는 단추가 눌린 동안의 비행 키)가 눌렸거나 속도·화각이 아직 움직이는 동안 참이다(요소가 프레임 타이머를 쥔다 — 단추 없이 누른 W는 깨우지 않는다, 개정 9).
4. **view 채우기 `FillEditorViewportView`**(공개 `EditorViewport/EditorViewportViewFill.h` — 순수 함수).
   - 입력: 카메라, view id, 물리 크기, 출력 handle, `frameIndex`, `cut`, `editorView`. 크기가 0이거나 handle이 비었으면 거짓(view 없음 — STD198).
   - 채움: 위치·회전, 투영, 수평 화각(라디안), `renderSize`·`bufferSize`·`outputTargetSize` = 크기, `outputTarget` = handle slot. 직교는 `orthoWidth` = 확대 ÷ 7500 × 폭이고, 렌더러가 음수 near를 받지 않으므로 카메라를 앞의 반대로 1048576 cm 물리고 near 0·far 2097152 cm로 둔다(카메라 앞뒤가 다 보인다 — UE 직교 near가 음수인 것과 같은 꼴).
   - 렌더러 설정(`FillEditorViewSettings`)과 시간 칸은 부르는 쪽이 채운다(시험은 설정 없이 돈다 — 편집 World 시계는 37.7절 2).
   - 물리 크기 `SceneViewPixelSize(배치 크기, 배율)`: 축마다 크기 × 배율을 반올림(0.5 올림)한다. 배율은 요소 배치 변환의 축 길이다(창 DPI·배치 배율이 들어 있다). 음수·유한하지 않으면 0이다.
5. **Frame Selected 틀 `FrameEditorViewportBox`**(같은 헤더 — EVC `FocusViewportOnBox`, 바로 옮김).
   - 반경 = max(bounds 반 크기 길이, 10 cm — `MinimumFocusRadius`).
   - 원근: 폭 ÷ 높이가 1보다 크면 반경 × 그 비. 거리 = 반경 ÷ tan(화각 ÷ 2). LookAt = 중심, 위치 = 중심 − 앞 × 거리. 회전은 그대로다.
   - 직교: 위치 = 중심. 확대를 지키라는 표시(UE Ctrl)가 없으면 확대 = 반경 ÷ (짧은 축 ÷ 2) × (짧은 축 × 15) = 반경 × 30을 범위로 자른다.
   - 중심·반 크기·화각이 유한하지 않거나 결과 원근 위치가 넘치면 `InvalidArgument`다(`Result` — 개정 9).
   - 다음 view는 `cut`이다. 셀렉션 bounds는 ST9c·SP-AS5 뒤에 이어진다(지금은 시험과 셸 명령의 순수 함수).
6. **요소 `EditorViewportView`**(공개 `EditorViewport/EditorViewportView.h` — UE `SEditorViewport` + 클라이언트의 입력 몫).
   - 생성: allocator와 `ShellSceneRendering*`(셸 밖·시험은 null — 그리면 배경만). 보기 종류 초깃값과 Realtime 초깃값(원근 켬·직교 끔 — STD197; 원격 세션 판정은 ST9b3 패널이 넘긴다).
   - 배치(`Arrange`): 물리 크기를 셈해 처음이면 렌더 타깃을 만들고 바뀌었으면 리사이즈한다(같은 프레임의 그리기 앞 hook이 새 크기로 그린다 — STD199). 0이면 타깃을 그대로 두고 view를 내지 않는다. 만들기·리사이즈 실패는 Error 한 번(같은 오류가 이어지면 다시 남기지 않는다).
   - 그리기: 배경을 검정(렌더 view `outputClear` 기본과 같다 — 타깃이 아직 그려지지 않은 프레임)으로 칠하고 렌더 타깃을 요소 사각형에 1:1로 그린다(STD198).
   - view: `FillView(ViewDesc&, ViewId, editorView)` — 렌더러 설정 → `FillEditorViewportView`(handle은 매번 서비스에서 다시 읽는다 — STD200). 성공하면 `frameIndex`를 늘리고 `cut`을 비운다. `NotifySceneFrame()`은 장면 프레임이 이 view를 그린 뒤 `InvalidatePaint`다(STD197).
   - 입력: 누르면 초점을 받고 capture를 잡는다. 원근 끌기는 처음 움직일 때 커서를 숨기고 잠근다(`lockCursor` — 이동량을 받는다. UE는 누르기만 하면 커서를 두고 움직여야 숨긴다 — 개정 9). 직교 끌기는 잠그지 않고 직전 자리와의 차이를 쓴다(UE 소프트웨어 커서처럼 포인터가 내용을 잡고 움직인다). 마지막 단추를 놓으면 capture를 푼다. 단추가 남은 채 capture를 잃거나(마지막 단추 놓기도 capture 상실을 알리므로 그때는 키를 지킨다 — 개정 9) 초점을 잃으면 조작을 모두 놓는다. 프레임 타이머 시작 실패는 같은 오류마다 Error 한 번이다(개정 9). 수정키는 `Application`의 키 상태로 읽는다.
   - 키: 조작이 쓴 키만 처리했다고 답한다(나머지는 셸 명령으로 간다 — 비행 중 F는 비행이 먼저, UE와 같다).
   - 시간: 조작 `NeedsTick()`이거나 Realtime이면 프레임 타이머를 쥔다(UI 시계 간격 — 20.3절). 타이머마다 `Tick`하고 카메라가 바뀌었거나 Realtime이면 `InvalidatePaint`다. 아니면 타이머를 놓는다(유휴 셸이 깨지 않는다).
   - 소멸: 렌더 타깃을 놓는다(STD200 — view 토큰은 ST9b3 패널이 먼저 놓는다).
7. **EditorTests**(`Engine/Source/Editor/EditorViewport/Tests`):
   - 카메라: 기본값, 직교 회전 여섯의 앞·오른쪽·위 축(위 테이블), 직교 한 픽셀.
   - 조작: 원근 끌기 넷(값까지), pitch 자르기, orbit 셋(LookAt 다시 놓기·거리 유지·당기기가 LookAt을 넘지 않음), orbit 수정키(Ctrl 섞이면 멈춤·Alt + Shift는 보통 끌기), 직교 잡아 끌기·확대(비 식·양끝 자르기·Ctrl 멈춤), 직교 휠 칸마다 곱, 휠(96 cm·LookAt 그대로, 비행 중 ±10%, 직교 포인터 고정), 비행 켜짐 조건(Ctrl·Alt·Shift면 꺼짐, 직교면 꺼짐), 비행 키 W·A·S·D·Q·E·R·F·Z·C와 화살표·PageUp·PageDown(수정키 있으면 무시), 비행 물리(한 Tick 값·dt 자르기·멈춤·화각 범위·되돌아감), 모두 놓기, 쓰지 않은 키 누름 기억·놓기 답·Tick 깨우기, `SetCamera` 유한 값 거부, `cut`·판.
   - view 채우기: 원근·직교 값(직교 물림·폭), 크기 0·빈 handle이면 거짓, `cut`·`frameIndex` 그대로 실음.
   - 물리 크기: 배율 1.5에서 반올림, 0·음수·NaN.
   - Frame Selected: 원근 거리(가로가 긴 비 포함)·최소 반경, 직교 위치·확대·확대 지킴, 유한하지 않은 입력·넘침 거부.
   - 요소: 서비스 없이 배치·그리기·입력 이벤트 열(오른쪽 끌기 → 카메라 회전·첫 이동에 커서 잠금, capture 풀림, 마지막 단추 놓기 뒤 키 유지, 초점 잃음 → 키 놓음), Realtime 바뀜 통지, 타이머를 쥐고 놓는 조건.

### 37.12 ST9b3 세부(개정 8)

UE 5.8 확인 위치(경로 약어 UE/ — 37.1절): `UE/Editor/UnrealEd/Private/EditorViewportCommands.cpp`(명령·단축키), `UE/Editor/UnrealEd/Private/ViewportToolbar/UnrealEdViewportToolbar.cpp`(Camera·View Modes·Camera Speed 메뉴 — `PopulateCameraMenu`·`PopulateViewModesMenu`·`CreateCameraSpeedMenu`), `UE/Editor/UnrealEd/Private/SEditorViewport.cpp`(새 툴바는 viewport 위 세로 상자 칸), `UE/Editor/UnrealEd/Private/Editor/ActorPositioning.cpp`(배치 위치), `UE/Editor/UnrealEd/Private/EditorServer.cpp`(`MoveViewportCamerasToActor` — Frame Selected bounds), `UE/Editor/UnrealEd/Public/Settings/EditorViewportSettings.h`(카메라 속도 UI 범위).

1. **범위 조정.**
   - 편집 World subsystem(STD194 — `RenderSceneSubsystem`·`outerSubsystems`)은 ST9b4로 옮긴다. 붙일 연결이 ST9b4에서 생긴다(연결 없이 subsystem만 붙이면 할 일이 없다).
   - World·카메라 소스 추상(37.4절 2)은 따로 두지 않는다. 서비스 view 등록 `AddView(World&, SceneViewProvider&)`의 World가 World 소스, 공급자가 카메라 소스다(아래 2).
   - lane 프레임 slot 측정(37.10절 1 한계)은 장면이 생긴 뒤(ST9b4) 묶음 끝 빌드에서 잰다.
2. **서비스 view 등록부**(EditorFramework).
   - 공급자 `SceneViewProvider`(공개 `EditorFramework/Rendering/SceneViewProvider.h` — 인터페이스):
     - `FillSceneView(render::ViewDesc&, render::ViewId) → bool`: 이번 프레임 view를 채운다. 거짓이면 이 공급자의 view가 없다(크기 0·타깃 없음 — STD198).
     - `OnSceneViewDrawn()`: 그 view를 실은 장면 프레임이 받아들여진 뒤 부른다(STD197 — 요소가 `InvalidatePaint`).
   - 등록부 `SceneViewRegistry`(공개 `EditorFramework/Rendering/SceneViewRegistry.h` — 서비스가 하나 쥔다, 셸 UI 스레드 전용):
     - `Add(World&, SceneViewProvider&) → Result<SceneViewRegistration>`: 슬롯 테이블에 넣는다. 빈 슬롯을 다시 쓰면 generation을 올린다(STD192 — 새 viewport가 옛 history를 물려받지 않는다). 같은 World·같은 공급자 두 번은 AlreadyExists, 할당 실패는 OutOfMemory다.
     - 토큰 `SceneViewRegistration`은 이동만 된다. 소멸·`Reset`이 등록을 뺀다. 등록부보다 먼저 놓는다(서비스가 패널보다 오래 산다 — STD201. 남은 등록을 둔 채 등록부가 부서지면 수를 Error로 남긴다).
     - `FillViews(World&, Span<ViewDesc> out) → uint32`: 그 World 공급자를 등록 순으로 부른다. `ViewId`는 슬롯 handle이다(`SlotHandle{index, generation}` — generation은 1부터). out 칸 수(`RenderSceneMaxViewsPerWorld`)를 넘는 공급자는 공급자마다 Error 한 번 뒤 빠진다(STD192). 채운 공급자를 이번 프레임 목록에 적는다. `RenderSceneViewSource` 꼴의 정적 thunk(`SceneViewRegistry::ViewSource` — user가 등록부)를 함께 둔다(ST9b4 `BuildFrame`이 쓴다).
     - `NotifyDrawn()`: 이번 프레임 목록의 공급자에 `OnSceneViewDrawn`을 부르고 목록을 비운다. `DiscardFrame()`: 프레임이 거부·건너뜀이면 목록만 비운다.
     - `ViewCount(World&)`, `Size()`: 등록 수(시험·self-check).
     - World는 포인터로만 비교한다(역참조하지 않는다 — 레벨 Close로 World가 사라진 뒤 패널 관찰자가 토큰을 놓기 전에도 안전하다. 그 사이 장면 프레임은 없다: 레벨 Close·관찰자 통지는 같은 셸 호출 안이다).
   - `ShellSceneRendering`: `Views()`(등록부)와 `IsSceneConnected()`(장면 연결이 있는가 — ST9b3에서는 늘 거짓, ST9b4가 연결을 만든다)를 더한다.
3. **명령 셋 "EditorViewport"**(EditorViewport 모듈 — UE `FEditorViewportCommands`, 문맥 이름 "EditorViewport", 표시 "Common Viewport Commands").
   - 모듈 객체가 Startup에서 셋을 정의해 셸 명령 등록부에 올리고 Shutdown에서 놓는다(부모 `Strata.Generic` — 레벨 편집 셋과 같다). 셸이 없으면 Error와 시작 실패다(LevelEditor와 같다). id는 공개 `EditorViewport/EditorViewportCommandIds.h`, 정의는 공개 `EditorViewport/EditorViewportCommands.h`(`DefineEditorViewportCommands(ui::CommandSet&)` — 시험이 같은 정의를 쓴다).
   - 명령(글·툴팁·단축키는 UE와 같다):

     | 명령 | 글 | 단축키 |
     |---|---|---|
     | 보기 종류 | Perspective · Front · Back · Top · Bottom · Left · Right | Alt+G · Alt+H · Alt+Shift+H · Alt+J · Alt+Shift+J · Alt+K · Alt+Shift+K |
     | 보기 모드 | Lit View Mode · Unlit View Mode · Wireframe View Mode · Detail Lighting View Mode · Lighting Only View Mode · Reflections View Mode | Alt+4 · Alt+3 · Alt+2 · Alt+5 · Alt+6 · 없음 |
     | Realtime | Realtime("Toggles real time rendering in this viewport") | Ctrl+R |
     | Frame Selected | Frame Selected("Centers the viewport on the selected actors") | F |

     Wireframe의 UE 글은 "Brush Wireframe View Mode"다. Rocks에는 brush가 없어 "Wireframe View Mode"다.
   - 동작은 쓰는 쪽이 자기 명령 목록에 묶는다(UE `SEditorViewport::BindCommands` — 레벨 viewport는 패널이 묶는다, 아래 5).
4. **viewport 요소 보강**(EditorViewport).
   - 보기 모드: `EditorViewportView::ViewMode()`·`SetViewMode(render::RenderViewMode)`. 원근·직교가 따로 기억한다(UE `PerspViewModeIndex`·`OrthoViewModeIndex` — 기본 둘 다 Lit). 바뀌면 `InvalidatePaint`다. `EditorViewportViewInput::viewMode`로 `ViewDesc::viewMode`에 싣는다(`FillEditorViewSettings` 뒤라 설정이 덮지 않는다).
   - 보기 종류: `EditorViewportView::SetViewportType(type)` — 조작 보기 종류(`cut`)를 바꾸고 `InvalidatePaint`·타이머를 고친다. Realtime 값은 그대로다(UE `SetViewportType`도 `bIsRealtime`을 바꾸지 않는다).
   - Frame Selected: `EditorViewportView::FrameBox(center, extent)` — `FrameEditorViewportBox(카메라, 중심, 반 크기, 물리 크기, 확대 지킴 = 거짓)`(UE F는 Ctrl 없이 부른다)을 조작 카메라로 둔다(`cut`).
   - 바뀜 통지: `SetOnViewChanged(Delegate<void()>)` — 보기 종류·보기 모드·Realtime이 바뀌면 부른다(툴바 글이 따라간다 — 아래 6).
5. **레벨 viewport 패널 `LevelViewportPanel`**(LevelEditor 비공개 `Viewport/` — UE `SLevelViewport`).
   - 패널 확장 ID는 `ShellViewportPanelId`("LevelViewport" — 다른 패널의 배치 기준 그대로), 표시 이름 "Viewport 1"(UE 탭 이름)이다. 셸 자리 패널(`ShellContent` `ViewportPanel`·문구 둘)은 뺀다. LevelEditor는 이 패널을 Outliner보다 먼저 등록한다(확장 Attach는 기준이 없으면 등록 순 — 처음 열리는 이 패널이 독 영역 가운데를 채우고, Outliner가 오른쪽 가장자리에 붙는다). placement는 기본(독 영역에 따로)이다. Output Log 닫힌 자리 선언은 이름 기준이라 그대로 둔다. 기본 배치 모양이 같아 `ShellLayoutVersion`은 그대로다.
   - 모양(UE `SEditorViewport` 새 툴바): 세로 상자 — 툴바 줄(자동 높이) + viewport 칸(Overlay: `EditorViewportView` + 가운데 안내 글). 안내 글은 열린 레벨이 없으면 "Open a level to view it here.", 장면 연결이 없으면(`scenes`가 없거나 `IsSceneConnected()` 거짓) "Scene rendering needs the editor asset source"(STD193)다. 그릴 수 있으면 숨긴다.
   - 명령 목록: 셋 "EditorViewport"로 목록을 만들어 묶는다 — 보기 종류 일곱(`isChecked` 라디오), 보기 모드 여섯(라디오 — 지금 보기 종류의 모드), Realtime(체크), Frame Selected(`canExecute` = 열린 레벨이 있고 선택이 비지 않음). 키는 viewport 요소가 먼저 받고(비행 키), 받지 않은 키가 패널 `OnKeyEvent`에서 목록 `Process`로 간다(Outliner와 같은 꼴). Tryout 중 Tryout 키는 양보한다(Outliner `YieldsToTryout`와 같다).
   - view 등록: 패널은 편집 레벨 세션 관찰자다. 열린 World가 있고 `scenes`가 있으면 `AddView(world, *this)`를 쥔다. 레벨이 바뀌면(`OnLevelChanged`) 토큰을 놓고 새 World로 다시 건다(STD200). 공급자 `FillSceneView`는 `EditorViewportView::FillView(view, id, true)`, `OnSceneViewDrawn`은 `NotifySceneFrame()`이다. 소멸 순서: 관찰자 해제 → view 토큰 → 요소(렌더 타깃).
   - Realtime 초깃값: 저장값(아래 7)이 있으면 그것, 없으면 원근이고 원격 세션이 아님(STD197)이다. 바뀌면 저장한다.
   - 지금 viewport: 모듈의 `LevelViewportTracker`가 살아 있는 패널과 마지막으로 누름을 받은 패널(UE `GCurrentLevelEditingViewportClient`)을 안다. 배치(아래 8)가 묻는다.
6. **툴바 `LevelEditor.ViewportToolbar`**(LevelEditor가 등록 — 툴바 종류, STD196).
   - 묶음 `Left`(지금 빈 확장 자리 — Transform·Snapping은 ST9c)와 `Right`다. `Right` 순서: Camera, View Modes, Performance and Scalability, Settings.
   - 항목은 동적 묶음으로 채운다. 채우기 문맥 객체 `LevelViewportToolbarContext{panel}`(UE `UUnrealEdViewportToolbarContext`)에서 패널을 찾는다.
   - 아래 네 메뉴의 항목은 `EditorViewport`의 `AppendEditorViewportToolbar`가 짓고, 명령은 `MapEditorViewportViewCommands`가 묶는다(개정 26). 에셋 미리보기 viewport가 같은 것을 쓴다([48장](48-AssetPreview.ko.md) 48.4절 4). 패널은 `EditorViewportToolbarTarget`으로 자기 view를 알린다. 표시 글의 Loc 키는 `EditorViewport.Toolbar.*`다.
     - Camera: 콤보 글은 지금 보기 종류 이름(UE `GetCameraSubmenuLabelFromViewportType`). 메뉴 묶음: Perspective(Perspective), Orthographic(Top·Bottom·Left·Right·Front·Back), Movement(Camera Speed 숫자 칸 — 값 범위 [0.00001, 10000], 끌기 범위 [0.33, 32], 지수 3 — UE `CreateCameraSpeedMenu`·`MinUISpeed`·`MaxUISpeed`. Frame Selected), View(Field of View 숫자 칸 — [5, 170]°), Exposure(Game Settings 체크·EV100 숫자 칸 — 렌더러 51.4.6절 PP1f5, 확정하면 `SetOnExposureCommitted`로 레벨 viewport가 저장한다).
     - View Modes: 콤보 글은 지금 모드 이름(Lit·Unlit·Wireframe·Detail Lighting·Lighting Only·Reflections). 메뉴 묶음 View Mode에 여섯 명령(라디오). 그 아래 Visualization 묶음의 하위 메뉴 셋이 렌더러의 시각화를 고른다([Polyte 6.5.4절](../Polyte/06-Shading.ko.md)).
     - Performance and Scalability: Realtime 명령(체크).
     - Settings: Mouse Scroll Camera Speed 숫자 칸(정수 1–8).
   - 숫자 칸은 `SpinBox`다(값이 바뀔 때마다 조작에 넣는다 — 화각은 `SetCamera`가 아닌 화각만 바꾸는 길이라 `cut`이 없다).
   - 셸 `ShellMenuToolBar`를 공개(`EditorFramework/Menus/ShellMenuToolBar.h`)로 옮기고 다시 짓기 요청 `RequestRebuild()`를 더한다. 패널이 툴바를 쥐고, 요소 바뀜 통지(4)마다 다시 짓기를 요청한다(콤보 글이 바뀐다 — UE 툴바 글 attribute 대응).
7. **Realtime 저장·원격 세션.**
   - 설정 `LevelViewportUserSettings`(LevelEditor 공개 — `Settings(Branch = "Editor", Section = "LevelViewport")`): `OrderedMap<String, LevelViewportInstanceSettings> viewports`(UserConfig — UE `PerInstanceSettings` 대응), `LevelViewportInstanceSettings{bool realtime = true, bool fixedExposure = false, float fixedEv100 = 1}`(노출 둘은 렌더러 51.4.6절 PP1f5). 키는 패널의 viewport 키(첫 판 `LevelViewport0`)다. 모듈 `RegisterSettings`가 등록한다.
   - 읽고 쓰기는 `LevelViewportPreferences`(LevelEditor 비공개 — `PlacementPreferences`와 같은 꼴: 참조 수 Attach·Release, 사용자 층 입력을 전용 태그 `levelviewport`로 바꿔 넣고 Sync 뒤 저장, 사용자 층 폴더가 없으면 메모리만 두고 Info 한 번). `Viewport(key) → Optional<LevelViewportInstanceSettings>`, `SetViewport(key, value)`(viewport 값 전부 — 개정 22).
   - 원격 세션: PlatformWindow `platform::IsRemoteSession()`(새 — UE `FPlatformMisc::IsRemoteSession`. Win64 `GetSystemMetrics(SM_REMOTESESSION)`이 0이 아니면 참, 그 밖 플랫폼은 거짓 — UE Generic과 같다).
8. **배치 위치·Frame Selected bounds**(LevelEditor).
   - 배치 위치 `LevelViewportPlacementLocation(const EditorViewportCamera&) → Vec3d`(UE `GetActorPositionInFrontOfCamera`): 원근은 카메라 위치 + 앞 × (50 + 768)(기본 원기둥 반경 50 cm, `BackgroundDropDistance` 768 — BaseEditorPerProjectUserSettings.ini), 직교는 직교 카메라 위치(화면 가운데)다. 배치 메뉴(`PlacementMenus`)는 지금 viewport(5)가 있으면 그 위치, 없으면 원점이다(지금과 같다 — 37.7절 10·11).
   - `OutlinerActions::PlaceActor`가 위치를 받는다. Spawn transform으로 넣고(`SpawnParams::At`), Empty Actor는 Spawn 뒤 루트를 더하므로 Spawn transform이 닿지 않는다 — 루트를 더한 뒤 같은 범위 안에서 루트 상대 위치를 쓴다(undo 하나).
   - Frame Selected bounds `LevelSelectionFocusBox(World&, 선택) → Optional<Box>`(UE `MoveViewportCamerasToActor`): Actor마다 `PrimitiveComponent`의 `Bounds()` 상자를 합친다(컴포넌트가 둘 이상이면 편집 초점 bounds 무시 표시가 있는 것은 뺀다 — Rocks에 그 표시가 없으면 모두 합친다). 프리미티브가 없으면 루트 컴포넌트 위치 점을 더한다. 루트도 없으면 그 Actor는 빠진다. 합친 상자가 없으면 아무 일도 하지 않는다. 그 상자의 중심·반 크기로 `FrameBox`(4)를 부른다.
9. **그 밖.**
   - `EditorLevelSessionConfig::timeStep` 주석을 37.7절 2에 맞게 고친다("편집 World 시계는 흐르지 않는다 — viewport 전용 Tick은 뒤").
   - LevelEditor 의존에 EditorViewport·RenderData·PlatformWindow(이미 있음)를 더한다. RocksStrata에는 LevelEditor 의존으로 EditorViewport가 들어온다.
10. **시험.**
    - EditorTests(EditorFramework): `SceneViewRegistry` — 등록 순 채우기·`ViewId` generation(다시 쓴 슬롯은 +1)·World별 분리·9번째 공급자 Error 한 번(다음 프레임에 다시 남기지 않음)·거짓 공급자 건너뜀·`NotifyDrawn`은 채운 공급자만·`DiscardFrame`·토큰 놓기·같은 쌍 AlreadyExists.
    - EditorTests(EditorViewport): 명령 정의(열다섯·단축키 — 개정 14에서 Grid를 더해 열여섯), 보기 모드(원근·직교 따로·`ViewDesc` 실음), `SetViewportType`(Realtime 그대로·`cut`), `FrameBox`, 바뀜 통지.
    - EditorTests(LevelEditor): `LevelViewportPreferences` 저장 왕복·없을 때 메모리 + Info(Placement 시험 꼴), 배치 위치(원근 818 cm 앞·직교 위치), Frame Selected bounds(프리미티브 합·없으면 루트 위치·루트 없음 빠짐·빈 선택), `PlaceActor` 위치(일반 타입·Empty Actor 루트·undo 하나), 패널(서비스 없음 — 안내 글·명령 라디오·키 F → Frame·레벨 열고 닫기에 view 다시 걸기 — 시험용 등록부로).
    - 셸 self-check(패널 `selfCheck`): 내용이 `LevelViewportPanel`, 툴바 묶음 순서, 보기 종류·보기 모드 명령 실행 → 요소 값(되돌림), Realtime 토글은 버려도 되는 프로젝트에서만(저장을 쓴다 — 아니면 Info와 건너뜀), 안내 글 보임. snapshot에 툴바와 안내 글.
11. **구현 세부(개정 10).**
    - EditorViewport 모듈 의존: 공개 Localization(명령 글), 비공개 EditorFramework·EditorShellApi·ModuleLoader(명령 셋 등록 — 모듈 객체). RocksStrata `DynamicModules`에 EditorViewport를 EditorFramework 뒤에 둔다. 화각은 `EditorViewportNavigation::SetFieldOfView`·`EditorViewportView::SetFieldOfView`(5–170° 자르기, 화각 움직임만 멈추고 `cut` 없음)다. 휠 속도 하한 상수 `EditorViewportMinScrollSpeed`(1)를 둔다.
    - 셸 자리 패널은 뺐지만 Output Log·Message Log 닫힌 자리 선언(이름 기준)은 그대로다. viewport 등록 전에 선언하고 실패하면 Error 뒤 실패를 돌려준다. `ShellMenuToolBar`는 공개 헤더 `EditorFramework/Menus/ShellMenuToolBar.h`(구현은 `Private/Menus/`)로 옮겼다.
    - 패널 재료 `LevelViewportPanelArgs`(장면 서비스·view 등록부·명령 등록부·메뉴 등록부·Tryout·지금 viewport·Realtime 저장·설정 문맥). 시험은 view 등록부만 따로 준다(장면 서비스 없이 view 다시 걸기를 본다). 저장은 모듈 객체 하나를 패널마다 Attach·Release(참조 수)한다.
    - 툴바는 패널이 창에 붙은 뒤 첫 배치에서 짓는다(다시 짓기 타이머에 Application이 있어야 한다). 측정이 끝난 뒤 붙으므로 지은 직후 패널이 자식에게 주는 배율(`MeasuredLayoutScale() × RelativeLayoutScale()`)로 툴바 칸을 다시 재고 배치한다(재지 않으면 툴바 ClippingRow가 배율 0으로 숨은 항목을 재다 InvalidArgument — 개정 12). 메뉴 등록부가 없거나 짓기에 실패하면 Warning 한 번 뒤 툴바 없이 간다. 툴바 등록은 모듈 객체 `LevelViewportToolbar`(Outliner 메뉴 소유자와 같은 토큰)다.
    - 콤보 아이콘은 SVG `Engine/Content/Editor/Icons/Viewport/`(Camera·ViewMode·Performance·Settings)다. Camera·View Modes는 아이콘 + 지금 값 글, Performance and Scalability·Settings는 아이콘만(툴팁이 이름)이다(UE 새 viewport 툴바와 같다). Performance and Scalability 메뉴 묶음 이름은 Viewport다.
    - 지금 viewport는 패널의 누름 미리 보기(`OnPreviewPointerDown` — 자식보다 먼저)가 정한다.
    - `OutlinerActions::PlaceActor`는 유한하지 않은 위치를 Rejected·InvalidValue로 거부한다. Empty Actor 루트 위치는 원점이면 쓰지 않는다(축마다 `SetProperty` 하나 — 같은 범위).
    - `LevelSelectionFocusBox`는 파괴 대기 Actor를 뺀다(Outliner 행과 같다). 자리는 `EditorBackend`의 공개 `WorldEditing/LevelSelectionFocusBox.h`다. 에이전트의 도구 `view`도 같은 상자를 쓴다.

### 37.13 ST9b4 세부(개정 11)

UE 5.8 확인 위치: `UE/Editor/UnrealEd/Private/EditorViewportClient.cpp`(`Invalidate`·`bNeedsRedraw` — Realtime이 꺼진 viewport는 무효 표시가 있을 때만 다시 그린다), `UE/Runtime/Engine/Private/Components/PrimitiveComponent.cpp`(`MarkRenderStateDirty` — 렌더 상태가 바뀌면 viewport 무효화가 따른다).

1. **셸 viewport 장면 재료 `ShellSceneConnection`**(EditorFramework 비공개 `Rendering/`).
   - 재료(만드는 순서 — 파괴는 역순): 비동기 IO 문맥 → 쿠킹 패키지 IO(`AsyncCookedPackageIo`)·스트리밍 bulk IO(`AsyncStreamedBulkIo`) → loader scheduler·worker(`WorkerSchedulerLoaderWorker`) → 준비자(원천 준비 서비스 `AssetPrepareService::CreatePreparer`) → AssetManager(`CreateEngineAssetManager` 준비자 모드 — 타입·이름 pool은 셸 에셋 재료 `ShellAssets::Types()`·`Names()`, 매니페스트·쿠킹 루트·프로필은 서비스의 것) → 텍스처 캐시(`TextureRenderCache` — 셸 lane 장치) → 장면 캐시(`RenderSceneCaches`) → 연결(`RenderSceneConnection` — `Start`, `AttachShaderHost`는 셸 엔진 셰이더 호스트) → 엔진 쪽 자리(`RenderSceneEngineSubsystem` — 연결을 `Attach`).
   - 값: IO worker 둘, loader worker 둘(셸 UI·렌더 lane·원천 worker 몫을 남긴다 — 상수), Pump·GC 예산은 기본값(엔진 설정 `asset.*`은 EngineAssets 비공개 읽기라 쓰지 않는다 — 셸 viewport에 맞춘 상수).
   - 자리: RunWindows에서 바깥 subsystem 표 바로 뒤에 만든다(원천·표보다 뒤, 레벨 재료보다 먼저 — 편집 World가 먼저 부서지고 표보다 먼저 부서진다). `Start(원천, 레벨 세션)`는 원천 `Start` 바로 뒤다(루프 전 — 시작 레벨·복구 레벨은 루프 안에서 열린다).
   - 원천이 돌지 않으면(프로젝트 없음·시작 실패) Warning 한 줄("The level viewport cannot draw the scene: no editor asset source" — STD193) 뒤 꺼진 채다. 원천은 도는데 준비 서비스(`AssetPrepareService`)가 없으면 원천 계약 위반이라 Error 한 줄("... the running editor asset source has no asset prepare service") 뒤 꺼진 채다. 재료 하나가 실패하면 그 단계와 오류를 Error 한 줄("The level viewport scene could not start at {Stage} ({Error})")로 남기고 만든 것을 역순으로 놓는다(viewport는 안내 글).
   - AssetManager desc에 프레임 안 판정(`inFrame`)은 두지 않는다 — 셸은 막는 로드(`LoadBlocking`)를 쓰지 않는다(컴포넌트 로더는 비동기 요청뿐). UI 스레드에서 막는 로드를 더하면 판정을 함께 건다.
   - `Start` 때 이미 열린 레벨이 있으면 계약 위반이다(위 순서상 없다): Error 뒤 연결을 세우지 않는다. 그래서 STD194의 "연결이 나중에 생기면 Render 상태 다시 등록"은 일어나지 않는다(재등록 길은 두지 않는다 — 연결은 늘 레벨보다 먼저 선다).
   - 바깥 subsystem 표(`ShellOuterSubsystems`)에 둘을 넣는다: `SubsystemKeyOf<RenderSceneEngineSubsystem>()`(값은 `EngineSubsystem*` — `GetEngineSubsystem` 계약)과 `SubsystemKeyOf<AssetManager>()`(값은 `AssetManager*` — 아래 3). 편집 World의 `RenderSceneSubsystem::Initialize`가 연결을, `ComponentAssetLoader::Initialize`가 AssetManager를 찾는다(STD194).
   - 서비스에 붙인다: `ShellSceneRendering::AttachConnection(connection, caches, textures)`(셋 함께 — null이면 뗀다).
2. **STD214 마무리.** `ShellAssetSource::Start`는 셸 엔진 셰이더 호스트(서비스 `render::EngineShaderHost` — Main이 셸 실행 전에 Freeze)의 등록부를 `shaderTypes`로 준다. 셸은 장면 렌더러를 lane 시작 때 열므로 Freeze가 이미 끝났다 — `Start` 자리는 옮기지 않는다. 호스트가 없으면 null이다(셸은 호스트 없이 lane을 열지 않으므로 실제로는 없다 — STD214 Info 그대로).
3. **`ComponentAssetLoader` 바깥 계약 키**(EngineRuntime 33장). 편집 World에는 EngineAssets가 없다. `Initialize`는 `EngineAssetsSubsystem`이 없으면 바깥 조회 창의 계약 키 `SubsystemKeyOf<AssetManager>()`를 찾아 묶는다. 셸 표가 viewport AssetManager를 그 키로 넣으므로 편집 World 컴포넌트가 메시·머티리얼을 읽는다(40.2절 9 — "ST9b4가 BindManager" 자리). 미리보기 World도 같은 창을 받으면 같이 묶인다.
4. **프레임.**
   - 에셋: 셸 프레임 갱신에서 원천 `Tick` 바로 뒤 `ShellSceneConnection::PumpAssets()` — AssetManager `Pump`(실패는 같은 오류가 이어지면 처음 한 번 Error) → 풀린 패키지가 있으면 GC 표시 → GC 한 걸음(EngineAssets `StepGarbageCollection`과 같은 규칙 — Busy는 다음 프레임, 그 밖 실패는 Error, Discard된 객체가 남으면 60초 뒤 다시 — EngineAssets `asset.gc.retry_seconds` 기본값, 셸 프레임 간격은 고르지 않아 단조 시계로 잰다). `ComponentAssetLoader` 통지가 이 안에서 돈다(World 서비스 Tick·Tryout 앞 — UE 편집 World도 엔진 Tick 앞에서 비동기 로드를 거둔다).
   - 유휴 대기: 셸 background update는 `ShellSceneConnection::HasPendingWork()`도 본다 — 연결 준비 전, 메시·머티리얼·텍스처 캐시의 로드·업로드 대기(`CountIn` — Loading·Uploading·WaitingTextures), 돌릴 GC가 있으면 대기를 줄인다(Realtime이 꺼진 viewport에서 메시 → 머티리얼 → 텍스처로 이어지는 로드가 Step마다 1초씩 늦지 않게). GC 재시도까지 남은 시간은 일이 아니다. 텍스처의 mip이 아직 맞춰지는 중일 때도(`ShellSceneRendering::AreTexturesSettled()`가 거짓) 대기를 줄인다(Docs/Design/TextureStreaming 5.7.7절).
   - 장면(`ShellSceneRendering::Frame()` — 그리기 앞 갱신): lane 통지를 늘 모두 거둔다 — 셸에서 거두는 곳은 여기 하나다(UI 프레임마다 FrameCompleted가 쌓이므로 연결이 없어도·건너뛰는 프레임도 거두고, 연결이 없으면 버린다 — 거두기 실패는 큐가 그대로라 다음 프레임에 다시). 연결이 붙어 있으면 텍스처 캐시 → 장면 캐시에 나눈다 → 텍스처 캐시 `Update` → 장면 캐시 `Update` → 연결 `Update`. 연결 일은 연결이 준비됐고(`IsReady` — 준비 전 `BuildFrame`은 빈 프레임이라 slot을 잡지 않는다) World가 있거나 Release 대기가 있거나 직전 받아들여진 프레임에 World가 있었을 때다(World가 0이 된 프레임의 장면 제거를 한 번 더 보낸다). 연결 일도 시험 프레임·시험 제거도 없으면 끝이다(STD202). 아니면 `BeginFrame` → `BuildFrame`(view 함수는 등록부 `ViewSource`) → 시험 packet을 뒤에 붙인다 → 실을 것이 없으면(제거 장면 없고 packet마다 view도 바뀜도 없다 — Realtime이 꺼진 viewport만 있는 World) `Abandon`·`Commit(true)`·`DiscardFrame`(빈 프레임은 받아들여진 것과 같다 — `Commit(true)`라야 텍스처 Release 대기가 lane 표지를 받는다, 실은 바뀜이 없어 잃는 변경도 없다) → `Submit` → `Commit(성공 여부)`, 성공이면 바뀜 마커(아래)·`NotifyDrawn`, 실패면 `DiscardFrame`.
   - 실패: `BuildFrame` 실패는 `Commit(false)`·`DiscardFrame`이다(변경은 다음 프레임에 다시 싣는다). 대기한 시험 일이 있으면 연결 packet 없이 그것만 보내고(조용히 잃지 않게), 없으면 `Abandon`이다. Error는 통지 거두기·`BuildFrame`·프레임 보내기(`BeginFrame`·시험 packet·`Submit`)마다 같은 오류 코드가 이어지면 처음 한 번만이고, 성공하면(`BuildFrame`은 연결 일이 없어져도) 지운다.
   - 바뀜 마커(STD197): 받아들여진 프레임에서 변경이 있는 packet(`render::HasSceneChanges` — RenderData `SceneChangeList.h`, 목록·바뀜 표시·기본 머티리얼을 보고 `pendingLoads`와 매 packet 오는 천 갱신은 보지 않는다 — 렌더러 PathTracing 장면 무효화가 쓰던 비공개 판정을 이 공용 함수로 합쳤다)의 장면에 view를 건 공급자에 `OnSceneChanged()`를 부른다. 이번 프레임에 그 view를 채운 공급자는 건너뛴다(렌더러는 바뀜을 적용한 뒤 view를 그린다 — 그래서 `NotifyDrawn`보다 먼저 부른다). 등록부는 `ViewSource`에서 그 World의 장면 id(`RenderSceneSubsystem::SceneId` — 빈 id는 관리용 장면이라 적지 않는다)를 등록 칸에 적어 둔다(`NotifySceneChanged(RenderSceneId)`).
   - viewport 다시 그리기(`EditorViewportView`): Realtime이거나 마지막으로 그린 뒤 바뀜이 있으면 `FillView`가 채운다. 바뀜은 조작 revision(카메라)·크기·보기 종류·보기 모드·화각·`FrameBox`·Realtime 켬·`RequestRedraw()`(공급자 `OnSceneChanged` — 레벨 패널이 부른다)다. 아니면 거짓이다(UI는 지난 이미지를 그대로 그린다 — UE `bNeedsRedraw`). `NotifySceneFrame`이 채운 때의 바뀜 번호를 그린 번호로 적는다(거부된 프레임은 적지 않아 다음 프레임에 다시 채운다).
   - **STD299 — 장면이 없는 viewport는 배경만 그린다.** 패널이 view를 다시 걸 때마다(레벨 열기·닫기·바꾸기) `EditorViewportView::DropSceneImage()`를 부르고, 받아들여진 첫 장면 프레임의 `NotifySceneFrame`이 다시 켠다. 그 사이에는 타깃 이미지와 축 표시를 그리지 않는다(타깃은 쥔다). 크기만 바뀐 타깃은 같은 Step의 장면 프레임이 먼저 그리므로 끄지 않는다(STD199). UE는 레벨을 닫으면 늘 새 빈 맵을 열어 이런 상태가 없다.
   - **STD358 — 장면에 실리지 않는 값이 바뀌어도 다시 그린다(2026-12-26).** 후처리와 렌더 설정은 packet에 실리지 않고 view를 채울 때 읽는다. 그래서 바뀜 마커가 오지 않는다. 원격 접속이면 viewport가 Realtime이 꺼진 채 시작하므로, 후처리 볼륨을 고쳐도 화면이 그대로였다.
     - 후처리: 등록부가 World마다 후처리 볼륨의 마지막 값을 쥔다. `FillViews`가 지금 값과 견주어 다르면 그 World의 공급자에 `OnSceneChanged`를 부른 뒤 채운다. 견주는 것은 숫자 설정, 에셋 값, 우선순위와 섞기 값, 경계 있는 볼륨의 자리와 크기다. Inspector 편집, undo, 코드가 부른 setter, 미리보기 장면이 모두 이 길로 온다.
     - 설정: `SceneViewRegistry::FollowSettings`가 설정이나 콘솔 변수가 바뀐 Sync마다 모든 공급자에 알린다.
     - UE는 `PostEditChange`와 콘솔 명령 뒤에 `RedrawLevelEditingViewports`·`RedrawAllViewports`를 부른다. 결과는 같다.
     - 가상 텍스처(2026-12-28): 페이지는 그린 화면이 있어야 정해진다. 렌더러가 자리 잡지 않은 view를 알리면 그 view만 다시 그리고(`SceneViewRegistry::NotifyViewUnsettled`), 답을 기다리는 동안 유휴 대기를 줄인다(VirtualTexture 4.6절).
   - 한계(STD202): Realtime이 꺼진 viewport만 있는 World는 바뀜이 없어도 Step마다 `BeginFrame`(UI와 같은 lane 프레임 slot — 가장 오래된 slot의 GPU 완료를 기다릴 수 있다)·`BuildFrame`·`Abandon`이 돈다. 연결의 대기 프리미티브 준비(`Prepare`)가 `BuildFrame` 안에서만 돌아, 싼 앞 판정을 두려면 연결에 "쌓인 변경·준비 대기가 있는가" 조회가 필요하다(WorldIntegration API — 렌더 몫). 묶음 끝 빌드에서 slot 비용을 재고(37.10절 1 측정과 함께), 크면 렌더에 그 조회를 요청한다.
5. **종료(STD201 구체화).** 레벨 재료(편집 World — 연결 `RemoveWorld`) → `ShellSceneConnection` 소멸: 연결을 멈추고(`RenderSceneConnection::Stop` — 기본 머티리얼도 놓음) 남은 장면 제거·자원 제거를 한 프레임으로 보낸 뒤 lane 표지를 기다리기(`ShellSceneRendering::StopConnection`, 개정 23 — lane은 계속 돌고 렌더러는 쿠킹 머티리얼 데이터를 빌려 쓴다. 전에는 기다리지 않고 기본 머티리얼은 빼지도 않아, 원천이 닫히며 셰이더 묶음 세대가 바뀌면 렌더러가 해제된 데이터를 다시 판정했다) → 서비스에서 떼기 → 바깥 표에서 두 키 빼기 → 엔진 쪽 자리 떼기 → 연결 파괴 → 장면 캐시 `Shutdown` → 텍스처 캐시 `Shutdown`(엔진 종료 hook과 같이 lane이 도는 동안 — handle은 lane Retire로 놓는다) → AssetManager `Shutdown`·파괴 → 준비자 놓기 → loader worker·scheduler `Shutdown` → IO 문맥 `Shutdown` → 바깥 표 → 원천(`ShellAssetSource`) → 셸 에셋 재료 → (RunShell) 장면 서비스 → lane `Shutdown`. 남은 연결 World가 있으면 수를 Error로 남긴다(편집 World가 먼저 부서져야 한다).
6. **서비스 API.** `ShellSceneRendering`: 생성자에 장치(`const graphics::Device&` — 텍스처 캐시), `AttachConnection`(셋 함께 — 하나만 null이면 Error 뒤 뗀다), `StopConnection()`(재료 소멸 첫 단계 — 연결을 멈추고 마지막 프레임을 보낸 뒤 lane 표지를 기다린다. 연결이 없으면 무동작이고, 표지를 걸지 못하면 lane이 이미 멈춘 때(`ShuttingDown`)만 조용히 끝내고 그 밖에는 Error), `SceneConnection()`(self-test), `RenderTargets()`·`RenderTargetSize()`(self-test 캡처 — 만든 순서), `IsSceneConnected()`는 연결이 붙었는가다. `Device()`·`Lane()`은 재료가 쓴다. 서비스 소멸 때 연결이 붙어 있으면 Error다(재료가 먼저 뗀다). `EditorViewportView::RedrawChanges()`는 다시 그리기 바뀜 수다(시험·진단).
7. **의존.** EditorFramework 비공개 의존에 WorldIntegration·EngineAssets·AssetRuntime·Task를 더한다(셸 폐포에 WorldIntegration이 들어온다 — 40.2절 10의 RenderScene·BodyMaterialResolver 판정이 실제가 된다).
8. **시험.**
   - EditorTests: `render::HasSceneChanges`(빈 목록 거짓·목록 칸 모두(칸마다 항목 하나 — 칸을 더하면 시험에도 한 줄)와 바뀜 표시마다 참·`pendingLoads`만은 거짓), 등록부 `NotifySceneChanged`(그 장면 공급자만·모르는 장면 무동작·이번 프레임에 채운 공급자 건너뜀·버린 프레임 뒤에는 받음), `ViewSource`(장면 subsystem 없는 World는 적지 않음 — 적는 길은 셸 self-test가 본다), `EditorViewportRedraw`(Realtime 끔 — 처음 한 번, 그린 뒤 거짓, 바뀜·카메라에 참, 거부된 프레임 뒤 다시 참, 채운 뒤 바뀜은 그린 뒤에도 참, Realtime 켬은 늘 참), `EditorViewportView` 배선(Realtime·보기 종류·보기 모드·`FrameBox`·`RequestRedraw`가 바뀜 하나, 같은 값·거부된 값은 세지 않음, 화각은 조작 revision), `ComponentAssetLoader` 바깥 키 묶기(`MeshLoad_OuterManagerBinds` — 키에 값이 없는 창은 묻고도 묶이지 않음).
   - 셸 self-test(self-test 프로젝트 — New Level을 연 동안): 편집 World에 `RenderSceneSubsystem`, 장면 연결 있음·연결 World 하나·loader가 viewport AssetManager에 묶임·viewport view 하나. 연결 준비(기본 머티리얼·셰이더 묶음)는 상태로 기다린다(상한 시간은 끝나지 않을 때의 실패 판정만). 패널 자체 검사(42.9절 클릭·사각형 선택)를 먼저 한다. 그 뒤 HeightFog Actor(진한 안개 색)를 넣고 viewport 패널을 닫았다 다시 열면 패널 배치(JSON byte)와 렌더 타깃 수·view 수가 그대로이고(37.5절 — 남은 UI 텍스처 0), Step 두 번 안에 서비스 타깃 하나의 가운데가 그 색 우세다(37.10절 시험과 같은 판정 — 미리보기 등 다른 타깃은 레벨 안개를 그리지 않는다). 새 view로 보는 까닭: 쓰던 view는 어두운 장면에 맞춘 노출이 실제 시간으로 내려와(37.18절) 안개가 몇 초 동안 하얗게 날아간다. 새 view는 첫 프레임에 노출을 바로 목표로 맞춘다(37.16절) — 기계 속도와 무관하다. 안개 색을 바꾸면 Step 두 번 안에 새 색이다. Realtime이면 다음 Step이고, Realtime이 꺼진 viewport(원격 세션 기본 — 37.12절 5)는 바뀜 프레임이 받아들여진 다음 Step에 바뀜 마커로 다시 그린다(프레임 순서로 정해진다 — 그래서 원격 세션에서는 마커·`ViewSource` 적기 길을 끝까지 본다). 레벨 닫기 뒤 연결 World 0·view 0.
   - Cube 메시가 보이는 화면(37.5절 ST9b4 snapshot)은 묶음 끝 확인이다: Sandbox TestContent 프로젝트에서 `SM_Cube`를 쓴 레벨을 만들어 창을 찍어 직접 본다(self-test 프로젝트에는 메시 에셋이 없다 — /Engine에 BasicShapes가 없다).
   - lane 프레임 slot 측정(37.10절 1 한계)은 묶음 끝 빌드에서 잰다.

### 37.14 바닥 격자·축 표시(개정 14)

사용자 보고: "viewport에 바닥 격자 선도 없고 축 표시도 없어 방향을 구분할 수 없다". 첫 설계는 격자를 ST9c로 미뤘다(STD196·37.7절 10). 이 절은 격자 **표시**와 왼쪽 아래 축 표시만 앞당긴다. 격자 맞춤(`SnapPointToGrid`)·Snapping 툴바·격자 크기 설정은 ST9c 그대로다.

1. **UE 확인(5.8).**
   - 격자: `FEditorViewportClient::Draw`가 `FEditorCommonDrawHelper::Draw(View, PDI)`를 부른다(`EditorComponents.cpp:374`). show flag `Grid`(`ShowFlagsValues.inl:255` — SFG_Normal, 편집 view 기본 켬)일 때 그린다.
   - 원근: `r.Editor.NewLevelGrid` 기본 2 → `FGridWidget::DrawNewGrid`(`:145`). 카메라 XY 아래 z = 0 평면 하나를 머티리얼로 그린다. 1 m·10 m·100 m 세 단계 선이고, 멀수록 흐려진다. 반경은 1000 m × max(1, |카메라 z| ÷ 10 m)다. 축선 색은 축 색에 0.2를 더해 0.3을 곱한다(원근에서 덜 두드러지게 — `GetAxisColors`). y = 0 선은 X 색, x = 0 선은 Y 색이다.
   - 직교: `DrawOldGrid`(`:423`)의 `DrawGridSection`이 화면 범위와 격자 크기에 맞춘 반투명 선(`DrawTranslucentLine`)과 원점 축선(`DrawOriginAxisLine`)을 그린다. 직교 축선은 축 색 그대로다.
   - 축 표시: `FEditorViewportClient::DrawAxes`(`EditorViewportClient.cpp:4135`). 원점 (45, 높이 − 45)(논리 px), 축 길이 25, 글자 중심은 원점에서 37(25 + 12)이다. 화면 벡터는 view 공간 축의 (Y, −Z)다(카메라 회전만 쓴다 — 원근·직교 같다). 선 두께 1이고, 그림자 선(밝기 × 0.2)을 긴 쪽에 수직으로 1 px 어긋나게 먼저 그린다. 글자 X·Y·Z(작은 글꼴, 같은 그림자)이고, 원점에 4×4 어두운 칸(0.05)과 2×2 칸(0.2)이다. 축 색(선형)은 X (0.594, 0.0197, 0), Y (0.1349, 0.3959, 0), Z (0.0251, 0.207, 0.85)다(`AxisDisplayInfo.cpp:106`).
2. **격자 경로(STD222).** UE `Draw(View, PDI)`처럼 view 공급자가 view마다 편집 단순 요소를 낸다.
   - `SceneViewProvider::DrawSceneViewElements(const render::ViewDesc&, SceneViewElements&)`(가상, 기본은 아무것도 없음)를 둔다. `SceneViewElements`(EditorFramework)는 World·Foreground 깊이 그룹의 선·점·삼각형 목록과 Foreground를 가리는 삼각형 목록(`AddOccluderTriangle` — Renderer 39.5f절)이다(셸 장면 서비스가 프레임마다 비우고 다시 쓴다 — 할당은 처음 몇 프레임만).
   - `ShellSceneRendering::SubmitPending`이 장면 연결 `BuildFrame` 뒤 packet의 `editorView` view마다 그 view를 채운 공급자(등록부 `DrawViewElements` — view id = 등록 슬롯)에 부른다. 낸 선은 프레임 arena에 옮겨 그 packet의 `simpleElements` 끝에 `Editor` 수집·그 view id 집합으로 더한다(packet 목록은 arena에 새로 쓴다 — 연결 packet은 그대로). 선이 없으면 더하지 않는다.
   - 공급자 오류는 그 view의 선만 빼고 Warning 한 번이다(프레임은 보낸다).
3. **격자 모양(STD223 — UE 새 격자의 단계·흐려짐을 선으로).** `AppendEditorViewportGrid(camera, pixelSize, out)`(EditorViewport)다.
   - 원근: z = 0 평면. 카메라 높이 h = |z|(cm)이고 가장 가는 간격 s₀ = 100 cm × 10ⁿ, n = max(0, ⌊log₁₀(h ÷ 1000)⌋)다(h < 100 m는 1 m). 단계 셋 s₀·10s₀·100s₀이고 단계마다 반경 R = 50 × 간격, 카메라 바로 아래를 간격에 맞춘 중심에서 선 101개씩(가로·세로)이다. 굵은 단계와 겹치는 선은 가는 단계에서 뺀다.
   - 흐려짐: 선을 R ÷ 16 길이 조각으로 나누고 조각 가운데와 카메라 바로 아래 점의 거리 d로 알파 = 단계 알파 × clamp((R − d) ÷ (0.7R), 0, 1)이다. 알파 0 조각은 내지 않는다.
   - 색(sRGB): 선은 회색 (128, 128, 128), 단계 알파 0.22·0.35·0.5다. y = 0 선은 X 축 색, x = 0 선은 Y 축 색에 UE 원근 약화((색 + 0.2) × 0.3, 선형)를 적용해 sRGB로 바꾼 것이고 알파 1(흐려짐은 가장 굵은 단계 반경)이다.
   - 직교: 보기 종류의 평면(Top·Bottom XY, Front·Back XZ, Left·Right YZ)이 원점을 지난다. 한 픽셀 길이 u(`OrthoUnitsPerPixel`)에서 가는 간격 s = 10^⌈log₁₀(8u)⌉ cm(최소 1 cm — 선 사이 8 px 이상), 굵은 간격 10s다. 화면 범위에 한 간격을 더한 만큼만 낸다. 흐려짐은 없다. 알파 가는 0.25·굵은 0.45, 축선은 축 색 그대로 알파 1이다.
   - 깊이 그룹 World(장면에 가려진 부분은 PC9a 가림 dither — UE 편집 합성과 같다).
   - 선 수 상한: 원근 단계마다 선 202 × 조각 32, 직교는 방향마다 화면 픽셀 ÷ 8 + 3이다.
4. **편집 합성 알파(STD224 — 렌더 경계 변경).** 지금 PC9a·PC9b 합성 파이프라인은 불투명이라 정점 알파를 버린다. 합성 파이프라인을 알파 블렌드(`AlphaBlend` — src α, 1 − src α)로 바꾼다. 합성 PS는 이미 정점 알파(sprite는 1)를 낸다. 알파 255 선·삼각형은 전과 같다. UE PDI `DrawTranslucentLine`과 같은 뜻이다. Renderer 39.5b절에 함께 적고 렌더 세션에 알린다.
4a. **편집 합성 jitter(STD231 — 렌더 경계 변경, 렌더러 개정 484).** 사용자 보고: "Lit에서 가만히 있어도 격자가 엄청 일렁인다, Unlit은 괜찮다". 원인은 둘이다. (1) 합성 선 정점이 TAA jitter가 든 view 행렬이라 멈춘 카메라에서도 선이 프레임마다 서브픽셀 흔들린다(합성은 TAA 뒤라 걸러지지 않는다). (2) 합성 PS가 jitter가 든 장면 깊이를 최근접 texel 하나로 여유 없이 비교해, 바닥과 같은 높이의 격자 선이 프레임마다 가림 dither와 보임을 오간다. Unlit은 후처리가 꺼져 TAA가 없다. UE는 합성 view에서 jitter를 빼고(`CreateCompositePrimitiveView` — `HackRemoveTemporalAAProjectionJitter`), 장면 깊이를 de-jitter 자리에서 겹선형으로 읽고, 장치 깊이 0.00005 부드러운 여유(`ComputeDepthMask`)로 판정한다. Rocks도 같게 한다(Renderer 39.5b절 "jitter" — `SimpleElementProjection::NoJitter`, 상수 `depthJitter`). 시험: 렌더러 단위 `Renderer_SimpleElementProjectionRemovesJitter`, 화면은 Lit 원근에서 카메라를 멈추고 연속 캡처 두 장의 격자 픽셀이 같은지 본다.
4b. **편집 World 프레임 끝 갱신(STD232 — 2026-12-19 사용자 보고 "큐브 같은 오브젝트를 배치해도 안 보인다").** 원인: 편집 World는 Tick하지 않는다(37.7절 2). 그래서 미룬 편집 효과(`World::FlushDeferredEditEffects` — WorldEditing 3.1절 3)와 시스템 상태 다시 보내기(`FlushSystemStateUpdates` — EngineRuntime 23장, UE `SendAllEndOfFrameUpdates`)를 아무도 하지 않았다. 메시 없이 Spawn된 StaticMeshComponent는 Render 상태가 프리미티브 없이 선다. 메시가 들어온 뒤의 다시 만들기 표시가 처리되지 않아 장면에 들어가지 못한다. Inspector 변환 편집의 전파도 같은 까닭으로 화면에 오지 않는다. UE는 편집 World를 매 프레임 `UWorld::Tick`(`LEVELTICK_ViewportsOnly`, Realtime이 아니면 `LEVELTICK_TimeOnly`)으로 돌리고 그 끝에서 `SendAllEndOfFrameUpdates`를 한다(`EditorEngine.cpp` 1958–1966 — PIE 중에도 보이는 비몰입 viewport가 있으면 돈다).
   - World API `World::UpdateEditorFrame() → Result<void>`: 미룬 편집 효과 → 넘긴 지연 변경(7.4절 ERD104 고정 지점) → 시스템 상태 다시 보내기만 한다(Tick과 같은 순서). 시계·Tick 함수·물리·파괴 정리는 하지 않는다. 편집 World 시계는 37.7절 2 그대로이고, viewport 전용 Tick 함수(UE `ShouldTickIfViewportsOnly`)는 뒤다. 진입 오류는 `Settle`과 같다(Tick·hook·스크립트 진입 안 Busy, Created InvalidArgument, 종료 이후 ShuttingDown). `World::HasPendingFrameUpdates() const`는 미룬 편집 효과·지연 변경·다시 보내기 목록 가운데 하나라도 남았는지다.
   - 편집 세션 `EditorLevelSession::UpdateWorldFrame()`: 열린 편집 World가 있으면 부른다. 실패는 같은 오류가 이어지면 처음 한 번만 Error다. `HasPendingWorldFrame() const`(열린 레벨이 없으면 거짓).
   - 셸 자리: 장면 프레임 hook(`SetPreDrawUpdate` — STD199) 맨 앞, `ShellSceneRendering::Frame` 바로 앞이다. 입력·배치에서 들어온 같은 프레임 편집이 그 프레임 장면에 실린다(UE도 편집 World Tick 뒤 viewport를 그린다). 메시 로드 통지(`PumpAssets` — 셸 프레임 갱신)는 그 앞이다. Tryout 중에도 부른다(UE는 보이는 비몰입 viewport가 있으면 PIE 중에도 편집 World를 Tick한다 — Tryout 중 편집은 막혀 있어 주로 늦은 로드 통지다). 백그라운드 갱신은 `HasPendingWorldFrame`이면 유휴 대기를 줄인다.
   - WorldEditing 3.1절 3항의 "편집 기반이 편집 명령·undo 뒤 부른다"는 이 프레임 자리로 바꾼다. 명령마다 부르지 않고 한 프레임 안의 편집을 한 번에 처리하며, 장면에는 같은 프레임에 실린다.
   - 시험: World 단위 — Initialize만 한 World에서 미룬 가시성 편집이 `UpdateEditorFrame` 한 번으로 끝나고 `HasPendingFrameUpdates`가 참에서 거짓, Created World는 InvalidArgument. WorldIntegration — 등록된 StaticMeshComponent의 메시 로드가 끝나면 다시 보내기가 남고(`HasPendingFrameUpdates`), `UpdateEditorFrame`이 Render 상태를 다시 만든다. 화면: 실제 에디터에서 Add > Shapes > Cube가 보이고 Inspector 위치 편집이 화면에 따라온다.
5. **Show 메뉴(STD225 — STD196 갱신).** 툴바 Right 묶음 View Modes 다음에 Show(UE 이름·자리)를 둔다. 첫 항목은 "Grid" 토글이다(UE show flag Grid — 기본 켬). 값은 viewport 요소의 것이고 저장하지 않는다(37.7절 5 — Realtime 밖 저장은 뒤). 끄면 공급자가 격자를 내지 않고 다시 그린다.
   - 토글은 명령 셋 "EditorViewport"의 `EditorViewportToggleGridCommand`(열여섯째, 단축키 없음 — UE show flag 명령도 기본 chord가 없다)다. 글은 "Grid"(UE `GridSF`), 툴팁은 "Show Grid"(UE `ShowFlagMenuCommands` "Show {ShowFlagName}")다. 패널 목록이 실행(뒤집기)·체크(지금 값)를 잇는다.
   - 콤보는 아이콘만이다(UE `CreateShowSubmenu` — 글 비움, 툴팁 "Show flags related to the current viewport"). 아이콘은 `Editor/Icons/Viewport/Show`(눈 — SVG)다. 메뉴 묶음 제목은 "Common Show Flags"(UE `CommonShowFlagHeader`)다.
6. **축 표시(STD226).** `EditorViewportView::OnPaint`가 이미지 위에 그린다(모든 보기 종류 — UE `bDrawAxes` 기본 참).
   - 자리·길이는 UE 값(논리 단위 — 요소 로컬)이다: 원점 (45, 높이 − 45), 길이 25, 글자 중심 37.
   - 선은 AA 꺾은선(`TryAddLines`) 두께 1(UE `FEditorViewportClient::DrawAxes`), 그림자 선(밝기 × 0.2 — HSV V) 1 px 어긋남이다.
   - 글자는 SVG(`Editor/Icons/Viewport/AxisX·AxisY·AxisZ` — 흰 선, 10×10 논리 — 픽셀에 맞춘다)를 축 색으로 칠하고, 그림자 색으로 (1, 1) 어긋나게 먼저 그린다(아이콘은 SVG로 — 직접 그리지 않는다).
   - 원점 칸 4×4(0.05)·2×2(0.2)다. 화면에 거의 수직인 축(화면 길이 < 1 px)은 선·글자를 그리지 않는다.
   - 요소가 90×90 논리보다 작으면 그리지 않는다.
7. **시험.**
   - EditorTests: 원근 격자 — h = 500 cm에서 s₀ = 100, 1000 m 높이에서 s₀ = 10000, 축선 둘 색, 모든 조각 알파 > 0, 겹친 선 없음(가는 단계에 10의 배수 선 없음), 선 수 상한. 직교 Top — 간격 규칙(기본 확대 u = 10000 ÷ 7500에서 8u ≈ 10.7 → s = 100), 모든 선 z = 0, 축선 색. 축 표시 화면 벡터 — 기본 원근 카메라(pitch −15, yaw −90 — −Y를 본다)에서 X 축이 화면 오른쪽(+x)·Z 축이 위(−cos 15°)·Y 축이 짧게 아래(sin 15°), Top에서 X 아래·Y 왼쪽·Z 길이 0. 작은 요소는 그리지 않음, 원점 칸 자리·색. Grid 명령 — 기본 켬·체크·뒤집기(`LevelViewportPanelTests`), 명령 정의 열여섯째·단축키 없음.
   - `ShellSceneRendering`은 lane이 있어야 해서 단위 시험이 없다. 셸 self-test(viewport 패널)는 Grid 명령 토글·되돌림을 보고, 격자가 보이고 크기가 있으면 공급자 `DrawSceneViewElements`가 선을 내는지 직접 본다(제출 프레임 시점에 기대지 않는다 — 결정적). `LastEditorElementLines`는 마지막 제출 프레임에 실은 Editor 선 수 진단이다.
   - 화면: 실제 에디터 캡처로 격자·축 표시·Show 토글을 직접 본다.

### 37.15 조작 설정·Outliner 포커스(개정 18)

2026-12-19 사용자 보고("가운데 마우스 버튼으로 좌우 이동하는거 반대", "아웃라이너에서 더블클릭하면 포커싱이 되어야하는데")를 UE 5.8과 맞춘다.

1. **UE 확인(5.8).**
   - 가운데 끌기(orbit 아님): `ConvertMovementToDragRot`가 `FQuat(ViewRotation) * (0, dx, dy)`(× −1 when `bInvertMiddleMousePan`)를 `MoveViewportCamera`로 카메라 위치에 더한다(EditorViewportClient.cpp 5608–5624, 6122–6123). 마우스 X는 오른쪽 +(SceneViewport.cpp 928). 그래서 기본은 오른쪽으로 끌면 카메라가 오른쪽으로 가고 화면 내용은 왼쪽으로 간다 — Rocks 지금 동작과 같다(화면 캡처로 확인).
   - `ULevelEditorViewportSettings::bInvertMiddleMousePan`(Editor Preferences › Level Editor › Viewports › Controls, 툴팁 "Whether or not to invert the direction of middle mouse panning in viewports", 기본 False — BaseEditorPerProjectUserSettings.ini 359). trackpad가 아니고 가운데 버튼일 때만 쓴다. Alt + 가운데(orbit 평행 이동 `IsOrbitPanMode`)는 쓰지 않는다.
   - Outliner Actor 줄 더블클릭: `FActorBrowsingMode::OnItemDoubleClick`이 고른 Actor들로 `GEditor->MoveViewportCamerasToActor(…, bActiveViewportOnly = false)`(모든 레벨 viewport, ActorBrowsingMode.cpp 1162–1193). Alt + Level Instance는 편집 들어가기(Rocks에 없음 — 뒤).
2. **가운데 끌기 반전 설정(STD233).**
   - 개정(2027-01-02, 42.11절 STD454): 아래 struct는 스냅 값과 함께 `EditorViewportSettings`(EditorViewport 공개 `EditorViewport/EditorViewportSettings.h`, 등록도 EditorViewport 모듈)가 되었다. 절 이름과 필드는 그대로라 저장한 값도 그대로 읽는다.
   - struct `LevelViewportControlSettings`(LevelEditor 공개 `LevelEditor/LevelViewportControlSettings.h`): `ROCKS_STRUCT(Settings(Branch = "Editor", Section = "LevelViewportControls"), DisplayName = "Viewports", Help = "How the mouse and keyboard move level editor viewport cameras.")`. 필드 `invertMiddleMousePan`(`Edit, UserConfig`, Category "Controls", DisplayName "Invert Middle Mouse Pan", Help "Invert the direction of middle mouse panning in viewports.", 기본 `false`). Editor Preferences의 Viewports 절에 서고 바꾼 값은 사용자 층에 저장된다(Inspector 설정과 같은 경로). LevelEditor 모듈 `RegisterSettings`가 등록한다.
   - 조작: `EditorViewportNavigation::SetInvertMiddleMousePan(bool)`·`InvertMiddleMousePan()`. 원근 가운데 끌기(orbit 아님)의 이동이 × −1이다. 직교·orbit 평행 이동·왼쪽+오른쪽 평행 이동은 그대로다(UE와 같다).
   - 레벨 viewport 패널은 config 문맥이 있으면 시작할 때와 Sync 알림(`OnSynced`)마다 값(`FindSettings`)을 읽어 조작에 넣는다(설정 값은 Sync에서만 바뀐다 — 프레임마다 읽지 않는다). 패널이 부서질 때 알림을 뗀다. config 문맥이 없으면(셸 밖 시험) 읽지 않고 기본 끔이다. 문맥에 struct가 등록되지 않았으면 Warning 한 번 뒤 끔이다(조용히 기본으로 가지 않는다).
3. **Outliner 더블클릭 포커스(STD234).**
   - `EditorWorldSource::RequestFrameSelection()`(개정 25 — 앞의 `LevelViewportTracker::FrameSelectionInAll()`을 대신한다): 레벨 viewport 패널마다 지금 선택의 상자(37.12절 8)에 맞춘다. 패널이 없으면 아무 일도 없다.
   - `OutlinerView::SetViewports(LevelViewportTracker*)`(LevelEditor 모듈이 패널을 만들 때 넣는다 — 모듈 수명). Actor 줄(World 줄이 아니고 모델 항목인 키) 더블클릭은 `RequestFrameSelection()`이다(첫 누름이 이미 그 줄을 골랐다 — UE도 고른 Actor들로 맞춘다). tracker가 없으면 Warning 없이 아무 일도 없다(셸 밖 시험 — 패널 없음과 같다).
4. **원근 Frame Selected 여백(STD235 — UE와 다름).**
   - UE `FocusViewportOnBox`는 bounds 구(반경 = |extent|)가 viewport 높이에 꼭 맞는 거리(반경 × 가로세로비(>1일 때) / tan(가로 화각/2))로 간다. 여백이 없어 넓은 viewport에서 100 cm Cube 앞면이 높이의 약 74%를 채운다(Rocks도 같았다 — 2026-12-19 캡처, 가로세로비 2.64). 사용자 보고("너무 가까이 포커싱됨. 답답함")로 Rocks는 그 거리에 `EditorViewportFocusPadding` = 1.5를 곱한다(구 지름이 짧은 축의 약 2/3 — 같은 Cube 앞면이 약 45%).
   - 직교는 그대로다(UE 확대 = 반경 × 30 — 이미 여유가 있다). 최소 반경(10 cm)·LookAt = 중심·회전 유지는 그대로다.
   - 시험: `EditorViewport_FramePerspective`·`EditorViewport_ViewFrameAndFov`의 기대 거리가 × `EditorViewportFocusPadding`이다.
5. **시험.**
   - EditorTests: 가운데 끌기 반전 — 켜면 같은 끌기의 이동이 끈 때와 부호만 반대, Alt + 가운데·직교는 같다.
   - EditorTests: 설정 struct 기본 끔·사용자 층 값이 Sync 뒤 보이고 Sync 알림이 온다. 패널 둘에서 `RequestFrameSelection()`이 둘 다 고른 Actor에 맞추고, 레벨이 없으면 카메라가 그대로다.
   - 화면: 실제 에디터에서 Cube를 놓고 Outliner 더블클릭으로 포커스, Editor Preferences에서 반전을 켜고 가운데 끌기 방향을 캡처로 본다.

### 37.16 레벨 내용 준비 뒤 첫 프레임 cut(개정 19)

2026-12-19 사용자 보고("큐브가 맨처음에 매우 밝게 빛나")를 고친다.

1. **현상.** 레벨을 열면 Cube가 하얗게 날아가고 bloom이 번진다. 약 10초에 걸쳐 제 밝기로 내려온다(실제 에디터 캡처 — 0.4초 간격 여섯 장과 10초 뒤 한 장).
2. **원인.**
   - 레벨이 열린 뒤 메시·머티리얼 로드·업로드가 끝나기 전 프레임들이 빈 장면(검정)을 그린다. 2026-12-19 로그에서 레벨 열기는 0.39초, Cube 렌더 인스턴스는 0.80초였다.
   - view의 첫 프레임은 이력이 없어 노출을 바로 목표로 맞춘다(렌더러 `forceTarget` — UE `ForceTarget`의 `bPrevTransformsReset`). 그런데 그 목표가 빈 장면의 것(최대 밝힘)이다.
   - Cube가 나타난 뒤에는 어두워지는 속도(UE `AutoExposureSpeedDown`)로 천천히 내려온다.
3. **UE 확인(5.8).**
   - 에디터는 맵을 동기로 읽는다. 그래서 viewport 첫 프레임에 이미 내용이 있고, 그 프레임이 ForceTarget이다(PostProcessEyeAdaptation.cpp 723).
   - 카메라를 바꾸면(`ResetCamera`, Actor lock) `SetIsCameraCut`이다(LevelEditorViewport.cpp 2758·4513).
   - 비동기 로드가 끝날 때는 cut이 없다.
   - Rocks는 에셋을 비동기로 준비한다. 그래서 "view가 World에 걸린 뒤 레벨 내용이 처음 준비된 프레임"을 UE의 첫 프레임으로 본다.
4. **STD236.**
   - **질의 함수.** `SceneViewRegistry::SetContentLoadingQuery(ContentLoadingQuery query, void* user)`는 렌더 캐시에 로드·업로드가 남았는지 묻는 함수(`bool(void*) noexcept`)를 건다.
     - 셸 장면 렌더(`ShellSceneRendering`)가 자기 연결로 건다.
     - 셈은 `SceneLoadsInFlight`(WorldIntegration — Sandbox와 함께 쓴다)다: 메시 Loading·Uploading, 머티리얼 Loading·WaitingTextures, 텍스처 Loading·Uploading. `ShellSceneConnection::HasPendingWork`도 같은 함수를 쓴다.
     - 연결이 없거나 질의가 없으면 로드 없음이다.
     - 내용을 기다리는 view는 preExposure도 고정 1이다(렌더러 51.4.1절 개정 637).
   - **내용 대기.** 등록마다 "내용 대기" 표시가 있고, `Add` 때 켠다. 레벨을 다시 열면 패널이 새로 건다(`ConnectView`). 그래서 레벨마다 한 번이다.
   - **cut을 켜는 때.** `FillViews`가 대기 중인 공급자의 view를 채운 뒤 로드가 없으면 그 view의 `cut`을 켠다. 공급자가 이미 켠 cut은 그대로다.
     - 묻는 때는 `BuildFrame` 안의 view 채우기다. 이번 프레임에 준비된 인스턴스가 실린 뒤라, 렌더러가 그 인스턴스를 넣은 장면을 cut으로 그린다. 시점 경쟁이 없다.
     - 질의는 대기 중인 등록이 있을 때 World마다 한 번만 부른다.
   - **대기를 끄는 때.** 그 프레임이 받아들여지면(`NotifyDrawn`) 대기를 끈다. 프레임이 버려지면(`DiscardFrame`) 대기가 남아 다음 프레임에 다시 cut이다.
   - **그 밖의 로드.** 그 뒤의 로드(끌어 놓기·새 Actor·머티리얼 교체)는 cut이 아니다. UE의 비동기 로드 완료와 같다.
   - **cut의 범위.** cut은 노출뿐 아니라 TAA·GTAO·SSR 이력을 모두 새로 시작한다. UE 카메라 cut과 같고, 한 프레임이다.
   - **빈 레벨.** 로드가 없으므로 첫 프레임이 곧 cut이다. 새 view의 첫 프레임과 같다.
   - **STD321 머티리얼 셰이더 컴파일도 기다린다(2026-12-23).** 자원이 준비돼도 셰이더 묶음을 컴파일하는 동안 렌더러는 그 머티리얼을 엔진 기본 머티리얼로 그린다(MaterialSystem 11.6절 MDS7).
     - 판정: `RenderSceneConnection::IsWaitingForMaterialShaders`. 쓰이는 머티리얼 가운데 자원은 Ready이고 묶음이 기다림인 것이 있으면 참이다. 실패한 묶음은 기다림이 아니다.
     - `ShellSceneRendering::IsContentLoading`이 이 판정을 함께 본다. 그래서 내용 대기 cut은 제 머티리얼이 처음 그려지는 프레임에 켜지고, self-test 캡처도 그때까지 기다린다.
     - 컴파일이 끝난 것은 packet의 바뀜이 아니다. 기다리는 동안과 끝난 첫 프레임에 모든 view 공급자에 `NotifyContentChanged`를 보내 다시 그린다. Realtime이 꺼진 viewport도 제 머티리얼로 바뀐다. `ShellSceneConnection::HasPendingWork`도 참이라 유휴 대기가 짧다.
     - STD391 그릴 장면이 없어도 새 셰이더를 채택하게 한다(2026-12-27). 렌더 lane은 장면이나 UI 프레임을 받을 때만 새 묶음을 채택한다. 머티리얼 편집기에 평면 미리보기만 보이고 레벨 viewport가 가려져 있으면 보낼 장면이 없고 창도 바뀌지 않아, 그 미리보기가 새 묶음을 끝없이 기다렸다.
       - `RenderSceneConnection::ShaderLibraryRevision`이 공급자의 라이브러리 순번을 돌려준다. `ShellSceneRendering`은 마지막으로 보낸 프레임의 순번과 다르면 실을 것이 없어도 프레임을 하나 보낸다. 순번마다 한 번이라 STD202의 건너뛰기는 그대로다.
       - EditorTests `ShellSceneRenderingSendsNewShaders`: World도 view도 없는 연결에서 순번이 오를 때마다 프레임이 정확히 하나 나가는지 본다.
     - 다시 저장한 머티리얼의 새 판이 묶음을 기다리는 동안에도 참이다(2026-12-26). 새 판을 기다리는 동안에는 옛 판을 그리므로 장면의 바뀜이 없다. 그러나 렌더 lane은 프레임을 받을 때만 새 묶음을 채택한다. 프레임을 보내지 않으면 화면에 다른 움직임이 있을 때까지 새 판이 나타나지 않는다.
5. **시험.**
   - EngineTests: 묶음 상태(기다림·실패·모름·게시)마다 `IsWaitingForMaterialShaders`를 본다.
   - EditorTests(`SceneViewRegistry`):
     - 내용 바뀜 알림은 모든 공급자에 간다.
     - 질의가 로드 중이면 cut이 없다.
     - 로드가 끝난 첫 채우기에 cut이 켜진다.
     - 받아들인 뒤에는 cut이 없다.
     - 버린 프레임 뒤에는 다시 cut이다.
     - 질의가 없으면 첫 채우기가 cut이다.
     - 토큰을 놓고 다시 걸면 다시 대기다.
     - 대기 중인 등록이 없으면 질의를 부르지 않는다.
   - 화면: 에디터를 띄워 첫 캡처부터 Cube 밝기가 10초 뒤 캡처와 같은지 본다.

### 37.17 Outliner 초점에서 viewport 키(개정 20)

2026-12-19 사용자 보고: "아웃라이너에서 액터를 더블클릭하면 그 액터에 포커스가 가면서 뷰포트가 조정되는데, 정작 뷰포트에서 동작하는 단축키가 동작을 안 한다. W·E·R 같은 모드 전환 단축키가 뷰포트를 클릭한 후에만 동작한다."

1. **UE 확인(5.8).**
   - Q·W·E·R·Space(`SelectMode`·`TranslateMode`·`RotateMode`·`ScaleMode`·`CycleTransformGizmos`)는 `SEditorViewport::BindCommands`의 viewport 명령 목록에만 묶인다(SEditorViewport.cpp 484–520). 레벨 에디터 목록(`SLevelEditor::LevelEditorCommands`)에는 없다. 그래서 UE도 Outliner에 초점이 있으면 W·E·R이 듣지 않는다.
   - F(`FocusViewportToSelection`)는 레벨 에디터 목록에 "CAMERA ALIGN ACTIVEVIEWPORTONLY"로 묶인다(SLevelEditor.cpp 218–221). Outliner가 키를 넘기면(`FActorBrowsingMode::OnKeyDown`은 늘 Unhandled, ActorBrowsingMode.cpp 1348) `SLevelEditor::OnKeyDown`이 받아 지금 viewport만 맞춘다. Rocks는 이 경로가 없어 Outliner에서 F도 듣지 않았다.
   - 선택이 바뀌면 Outliner가 키보드 초점을 가진다(`SceneOutliner->SetKeyboardFocus()`, ActorBrowsingMode.cpp 1311 — Delete 같은 키를 위해). 더블클릭도 초점을 viewport로 옮기지 않는다.
   - 입력 상자는 글자를 만드는 누름(Alt·Ctrl 없음, Tab 아님, 글자 있음)을 삼킨다(`FSlateEditableTextLayout::HandleKeyDown` 끝 — "Absorb this event so it is not bubbled and handled by other widgets that could have something bound to the key press").
2. **STD276 — 선택에 쓰는 viewport 키를 Outliner에서도 받는다.**
   - 넘기는 명령: Frame Selected(F — UE와 같다), Select·Translate·Rotate·Scale 모드(Q·W·E·R — Select는 42장 42.8절 5 STD277), gizmo 순환(Space), 좌표계 순환(Ctrl+`). 앞 하나는 UE 레벨 에디터 범위이고, 뒤 넷은 사용자 요청으로 UE보다 넓힌 것이다(11장 차이표). 보기 종류·보기 모드·Realtime·격자처럼 viewport 자체를 바꾸는 키는 넘기지 않는다(어느 viewport인지가 화면에 보이지 않는다).
   - `LevelViewportPanel::ProcessForwardedKey(const ui::KeyChord&, bool repeat)`: 패널의 넘김 목록(같은 명령 셋·바인딩, 동작은 패널 목록의 `Execute`·`IsEnabled`로 잇는다)에 묻는다. Tryout 키는 양보한다(패널 `OnKeyEvent`와 같다). 처리했으면 참이다.
   - `LevelViewportTracker::ProcessForwardedKey`: 지금 viewport(37.12절 5 — 마지막으로 누른 패널, 없으면 먼저 열린 패널)에 보낸다. 패널이 없으면 거짓이다.
   - `OutlinerView::OnKeyEvent`: Outliner 목록 → 레벨 목록 다음, 둘 다 받지 않은 KeyDown을 tracker에 넘긴다. tracker가 없으면(셸 밖 시험) 넘기지 않는다. 초점은 Outliner에 그대로 둔다(UE처럼 Delete·F2가 Outliner로 간다).
   - Inspector 컴포넌트 트리도 받지 않은 키를 같은 곳에 넘긴다(개정 25). Inspector는 LevelEditor 모듈을 모르므로 셸 객체 `LevelViewportKeys`를 거친다. 받는 쪽은 `LevelViewportTracker`가 걸고 `ProcessForwardedKey`로 잇는다.
3. **입력 상자는 글자 키를 삼킨다(UI 툴킷 `EditableText`).** 조합 중이 아니고 Ctrl·Super·Alt가 없는 KeyDown이 글자를 만드는 키(글자·숫자·Space·구두점·숫자 패드 글자)면 Handled다. Text 사건이 글자를 넣는다. 그래서 Outliner 검색 상자에 "w"를 쳐도 모드가 바뀌지 않는다. Ctrl+C·V·X·Z·Y·A, 방향키, Delete, Escape, Enter는 지금 처리 그대로다.
4. **시험.**
   - EditorTests(`LevelViewportPanel`): `ProcessForwardedKey`로 E가 Rotate 모드, F가 Frame Selected(선택이 있을 때), 넘기지 않는 키(G 격자·Alt+4 보기 모드)는 거짓이고 상태가 그대로다. 패널이 없는 tracker는 거짓이다.
   - UiFramework 시험(`EditableText`): 초점 받은 상자에 W KeyDown이 Handled, Ctrl+W는 넘어간다(Unhandled).
   - 화면: 실제 에디터에서 Outliner 더블클릭 뒤 viewport를 누르지 않고 E·R·W를 눌러 gizmo가 바뀌는 것을 캡처로 본다. Outliner 검색 상자에 "wer"를 쳐도 gizmo가 그대로인지 본다.
5. **Delete와 맞추기 요청(개정 25 — 47장 47.6.1절 9·11).** 패널은 셸 Generic 셋의 Delete를 받아 고른 컴포넌트나 Actor를 지운다(`LevelSelection::Delete`). Tryout 중이거나 지울 것이 없으면 꺼지고 키를 받지 않는다. 패널은 `EditorLevelSession::RequestFrame` 알림을 받으면 그 대상에 화면을 맞춘다. Inspector 트리는 누른 행을, Outliner는 지금 선택을 보낸다.

### 37.18 편집 World 시계(개정 21)

2026-12-19 사용자 보고: "맨 처음 뷰를 조작하지 않았을 때도 어두워지는데 매우매우 느리게 어두워진다."

1. **원인.** 편집 World는 Tick하지 않아(37.7절 2) 시계가 멈춰 있고 `World::LastStep().unscaledDeltaSeconds`가 0이다. 장면 연결이 view delta를 `ClampGameFrameSeconds(LastStep delta) × timeScale`로 채운다(RenderSceneConnection). 그래서 0이 최소 프레임 시간(WorldSettings `minUndilatedFrameTime` 기본 0.0005초)으로 올라간다. 자동 노출 적응(UE `ComputeEyeAdaptation`과 같은 식)이 프레임마다 0.0005초씩만 흘러, 60 fps에서 실제의 약 1/33 속도였다. 빈 레벨에서 스스로 빛나는 Cube(M_DefaultSurface — 렌더가 DefaultLit으로 바꿀 예정)를 놓으면 노출이 아주 천천히 내려가는 것이 보였다. 머티리얼 시간 노드도 같은 까닭으로 멈춰 있었다.
2. **UE 확인(5.8).** `UEditorEngine::Tick`이 편집 World를 매 프레임 `World()->Tick(TickType, DeltaSeconds)`로 돌린다. Realtime viewport가 있으면 `LEVELTICK_ViewportsOnly`, 없으면 `LEVELTICK_TimeOnly`다(EditorEngine.cpp 1958–1966). 두 종류 모두 World 시간(`TimeSeconds`·`RealTimeSeconds`·`DeltaTimeSeconds`)을 진행한다. view의 시간은 그 World 시간이다.
3. **STD278 — 편집 World 시계를 프레임마다 진행한다.**
   - `World::UpdateEditorFrame(double realDeltaSeconds)`: Tick 밖 프레임 끝 갱신 앞에 WorldSettings 값 다시 읽기(Tick과 같은 순서 — 시간 범위가 먼저 선다) → `clock_.Advance(realDeltaSeconds)` → `lastStep_`를 그 계획으로 둔다. Tick 함수·고정 스텝·물리는 하지 않는다(UE `LEVELTICK_TimeOnly`). 파괴 정리는 2026-12-25부터 한다(엔진 런타임 16.9절). 고정 스텝 수는 계획에 남지만 아무도 돌리지 않는다. 그 뒤 지금처럼 미룬 편집 효과 → 넘긴 지연 변경 → 시스템 상태 다시 보내기다. 음수·비유한 delta는 시계가 InvalidArgument로 거부하고 프레임 끝 갱신도 하지 않는다(오류를 돌려준다).
   - `EditorLevelSession::UpdateWorldFrame(double realDeltaSeconds)`: 그대로 넘긴다.
   - 셸 장면 hook(`EditorFrameworkModule` `SetPreDrawUpdate`): 단조 시계(`platform::MonotonicNanoseconds`)로 앞 hook과의 사이를 재서 넘긴다. 첫 hook은 0이다. 긴 멈춤(유휴·모달) 뒤의 큰 delta는 게임 프레임 시간 최대(`maxUndilatedFrameTime` 기본 0.4초)가 view delta를 자른다(UE `FixupDeltaSeconds`와 같은 자리).
   - Realtime 여부와 관계없이 진행한다(UE도 TimeOnly로 진행한다). Realtime이 꺼진 viewport는 그리지 않을 뿐이다.
4. **시험.**
   - EngineTests(World): `UpdateEditorFrame(0.125)` 두 번 뒤 `Clock().UnscaledTimeSeconds()`가 0.25, `LastStep().unscaledDeltaSeconds`가 0.125, Tick 함수가 불리지 않는다. 음수 delta는 InvalidArgument이고 시계가 그대로다.
   - 화면: 빈 레벨에 Cube를 놓고 입력 없이 0.7초·3초·6초 뒤 캡처해 노출이 몇 초 안에 자리 잡는지 본다(UE 기본 속도 — 어두워짐 SpeedDown 1, 밝아짐 SpeedUp 3).

### 37.19 디버그 글자와 Navigation 표시(개정 30)

편집 World도 `DrawDebugString`과 navmesh 글자를 모은다(EngineRuntime 45장, Navigation 9장). 그런데 레벨 viewport에는 글자를 그리는 쪽이 없었고, navmesh 표시는 콘솔로만 켤 수 있었다.

1. **UE 확인(5.8).**
   - 디버그 글자: `DrawDebugString`은 `AHUD`가 그리므로 게임 화면에만 보인다. 편집 viewport의 글자(navmesh 번호 등)는 `UDebugDrawService`가 viewport의 Canvas에 그린다.
   - Navigation: show flag `Navigation`이고 메뉴의 글은 "Navigation"이다. "Show Navigation"은 단축키 목록에 나오는 명령 이름이다. 메뉴 항목에는 툴팁이 없다. 기본 단축키는 P다(`EditorShowFlags.cpp:67`). Show 메뉴의 Common Show Flags에 있다.
2. **STD377 — 레벨 viewport가 편집 World의 디버그 글자를 모두 보인다.** Rocks는 두 가지 글자를 `DebugTextSubsystem` 하나로 모으므로 나누지 않는다. `DrawDebugString`이 편집 화면에도 보이는 것은 UE와 다르다(11장 차이표). 편집 중 스크립트와 컴포넌트가 낸 글자를 볼 수 있다.
   - `LevelViewportDebugTexts`가 UiWorld의 `DebugTextLayer`를 들고 있다. 패널은 이 Element를 viewport와 같은 자리에 놓는다. 장면 위, gizmo 가이드와 안내 글 아래다. 포인터는 받지 않는다.
   - 한 차례 안에서 창의 배치와 그리기 기록이 먼저 끝나고, 그다음 World를 갱신하고 장면을 그린다. 그래서 장면을 그린 뒤에 글자를 옮기면 다음 프레임에 보인다. 글자는 창을 배치할 때 그때의 카메라와 물리 픽셀 크기로 놓는다. 입력과 프레임 타이머가 배치보다 앞이므로 장면과 같은 카메라다.
   - 다시 놓는 때는 둘이다. 카메라가 바뀌었을 때(`EditorViewportView::SetOnCameraChanged`)와 장면을 그렸을 때(`OnSceneViewDrawn`)다. 뒤의 것은 다음 배치에서 놓는다. 그 World 프레임에서 새로 나온 글자는 한 프레임 뒤에 보인다.
   - 행렬은 `EditorViewportProjection::ViewProjection()`이다. `WorldToPixel`과 같은 자리를 낸다.
   - 글자 크기는 모니터 배율을 따른다(`textScale` = 논리 픽셀당 물리 픽셀).
   - 보인 것으로 세는 일(`DebugTextSubsystem::NoteShown`)은 모든 창의 배치가 끝나고 World 프레임을 갱신하기 직전이다. 공급자에 `OnWorldFrameStarting`을 더하고 셸이 부른다. 갱신 뒤에 세면 그 갱신에서 새로 나온 글자까지 보인 것이 되어 한 번도 보이지 않고 사라진다. 한 프레임에 여러 번 세어도 결과가 같다.
   - Realtime이 꺼진 viewport의 글자는 장면을 다시 그릴 때만 바뀐다(UE와 같다). 레벨이 바뀌면 글자를 지운다. 같은 오류가 이어지면 처음 한 번만 Warning이다.
3. **STD378 — Show 메뉴의 Navigation은 CVar `navigation.draw`를 뒤집는다.** navmesh 표시는 World가 아니라 설정 문맥의 값이다(ND73). 그래서 모든 레벨 viewport가 함께 바뀐다. UE는 viewport마다 따로다(11장 차이표).
   - 명령은 셋 "LevelEditor"의 `LevelEditorToggleNavigationCommand`다. 글과 단축키 P는 UE와 같다. 툴팁 "Show Navigation"은 Grid의 "Show Grid"처럼 Rocks가 더한 것이다. "EditorViewport" 셋의 P는 에셋 미리보기의 후처리 전환이고 레벨 viewport는 그 명령을 묶지 않으므로 겹치지 않는다. Outliner에는 묶지 않는다.
   - `LevelNavigationDisplay`가 셸 설정 문맥에 콘솔 입력으로 넣는다. 값은 다음 Sync에 들고 저장하지 않는다. 변수가 없는 빌드에서는 항목이 꺼진다.
   - 값이 바뀌면 Sync 알림에서 다시 그린다. 콘솔에서 바꿔도 같다.
   - 툴바 대상(`EditorViewportToolbarTarget`)에 `showCommands`·`showFlags`를 더한다. Show 메뉴가 Grid 뒤에 체크 항목으로 넣는다. 에셋 미리보기에는 없다.
4. **시험.**
   - EditorTests: 등록부의 World 프레임 알림, 카메라 바뀜 알림, 투영 행렬과 픽셀(원근·직교 보기 종류마다), 글자 자리·배율·카메라 뒤·세는 때·지우기(`LevelViewportDebugTexts`), 변수 뒤집기(`LevelNavigationDisplay`), 툴바 대상과 꺼진 항목(`LevelViewportPanel`).
   - self-check: Navigation 명령이 셸 문맥에서 변수를 찾는다. Show 메뉴 캡처로 항목을 본다.

### 37.20 화면마다의 보기 모드와 표시 항목(개정 31)

Tryout 게임 화면도 보기 모드와 표시 항목을 고른다([53.5d절](53-TryoutViewport.ko.md)). 카메라가 있는 편집 viewport와 카메라가 없는 게임 화면이 같은 메뉴를 쓰도록 표시 값만 떼어 낸다.

1. **`EditorViewportDisplay`**(EditorViewport public)는 보기 모드, 시각화, 표시 항목을 읽고 바꾸는 인터페이스다. `EditorViewportView`와 `EditorViewportDisplayState`(값만 쥔다)가 구현한다. 보기 모드와 시각화는 한쪽을 고르면 다른 쪽이 꺼진다. 이 규칙은 `EditorViewportDisplayMode` 한 곳에 있다.
2. **`EditorViewportShowFlags`**는 끌 수 있는 후처리 효과 아홉이다: Color Grading, Depth of Field, Eye Adaptation, Grain, Lens Distortion, Lens Flares, Motion Blur, Scene Color Fringe, Vignette. 끈 효과만 `ViewDesc`의 자기 칸을 끈다. 켠 항목은 공급자가 이미 끈 칸을 켜지 않는다.
   - 편집 화면의 처음 값은 Motion Blur만 꺼짐이다(UE 에디터 기본값과 같다). 게임 화면은 모두 켜짐이다.
3. **Show 메뉴**의 차례는 UE와 같다: `Use Defaults`, `Common Show Flags`(Grid, Navigation), `All Show Flags`의 `Post Processing` 하위 메뉴.
   - `Use Defaults`는 메뉴에 있는 모든 항목을 처음 값으로 돌린다. 레벨 viewport에서는 Grid를 켜고 Navigation을 끈다. 누른 뒤 Sync 전에 다시 눌러도 결과가 같다(`LevelNavigationDisplay::SetShown`).
   - 에셋 미리보기에는 `Use Defaults`가 없다(UE도 레벨 viewport의 명령이다). 편집기가 앞에 넣은 묶음(`SetShowMenu`)이 맨 위에 온다.
4. 묶는 함수: 명령은 `MapEditorViewportDisplayCommands`, 툴바 콤보는 `AppendEditorViewportDisplayCombos`다.
5. 값은 저장하지 않는다. UE는 viewport 배치와 함께 저장한다. 배치를 저장할 때 함께 넣는다.
6. **시험**(EditorTests): 항목마다 view의 자기 칸 하나만 끔, 켠 항목이 꺼진 칸을 켜지 않음, 보기 모드와 시각화가 서로를 끔, 바뀔 때만 알림, 처음으로 돌리기(`EditorViewportDisplay`), Navigation 끄기(`LevelNavigationDisplay`).

### 37.21 효과가 읽는 편집 시점(개정 32)

Plume의 CameraPort는 player 카메라를 읽는다. 편집 World와 미리보기 World에는 player 카메라가 없다. UE는 이때 `GCurrentLevelEditingViewportClient`의 시점을 쓴다(Camera Query DI). Rocks에는 이 값을 넣는 쪽이 없어 카메라 값이 0이고 경고가 남았다(Plume 요청 PUO33, [Plume 9.18.7절](../Plume/09-DataPorts/09.18-Pu8g1CameraPort.ko.md)).

1. **STD414 — World를 보는 viewport가 World 프레임마다 자기 시점을 그 World에 둔다.** UE는 모든 World가 레벨 viewport 하나를 본다. Rocks는 World마다 따로 둔다. 그래서 미리보기의 효과는 미리보기 카메라를 본다.
   - 함수는 `EditorViewport`의 `ShareEditorViewportView`와 `ForgetEditorViewportView`다. `PlumeWorldSubsystem`이 없는 World에서는 아무 일도 없다.
   - 두는 때는 공급자의 `OnWorldFrameStarting`이다. World를 갱신하기 직전이므로 레벨을 연 첫 프레임부터 값이 있다. Realtime이 꺼져 장면을 다시 그리지 않는 동안에도 같다.
   - 값은 지금 카메라의 자리와 회전, 수평 화각(도), viewport의 물리 픽셀 크기다. 직교 보기의 화각은 그 viewport의 원근 화각이다.
2. **레벨 viewport.** 같은 World를 보는 viewport가 여럿이면 지금 viewport(`LevelViewportTracker::Current`)의 시점이다. 지금 viewport가 다른 World를 보고 있으면 이 World를 보는 viewport가 둔다.
   - World를 떠나거나 패널이 닫히면 지운다. 같은 World를 보는 viewport가 남아 있으면 다음 World 프레임에 다시 둔다.
3. **Tryout.** 조종을 놓은 화면은 레벨 viewport가 게임 World를 보는 것이라 2와 같다. 조종하는 동안에는 player 카메라가 있으므로 두지 않는다.
4. **에셋 미리보기.** `EditorPreviewViewport`가 장면 World에 둔다. 장면을 바꾸거나 떼면 지운다. Plume 미리보기(PU16)도 이 viewport를 쓰면 따로 할 일이 없다.
5. **시험**(EditorTests): 원근과 직교의 값, 지우기, 효과가 없는 World(`EditorViewport_Shares…`), 미리보기 장면을 붙이고 뗌(`EditorPreviewViewport_SharesViewWithEffects`), 조종을 놓은 화면과 지금 viewport 고르기(`LevelViewportPanel_SharesViewWithEffects`).
