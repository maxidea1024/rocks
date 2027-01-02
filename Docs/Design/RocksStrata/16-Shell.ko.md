## 16. Strata 뼈대(ST3 상세 설계)

ST3(09장)의 기준이다. 6장(실행 파일·타깃·부트)이 정한 틀을 지금 코드에 맞춰 구체화하고, 6장과 어긋나는 곳은 이 장에서 정정한다(16.9절). 상태: 개정 10(2026-12-22 — self-test가 그래픽 검증을 켜고 창을 하나도 띄우지 않음, `--graphics-validation`·`--gpu-validation`, 16.5·16.6절); 개정 9(2026-12-18 — 셸의 시작 단계 넘기기 16.14절; 개정 8 2026-12-16 — self-test 프레임 돌리기 규칙 16.14절; 개정 7 2026-12-04 — ST3a·ST3b·ST3c 구현, 그래픽 backend 등록부 16.12절, ST3c 16.13절, ST3d 상세 16.14절). 개정 1 초안, 개정 2 교차 검증 반영(16.11절).

### 16.1 확인한 사실

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| 그래픽 장치는 backend 모듈 함수를 직접 링크해 만든다(`graphics::CreateD3D11Device`). backend 등록부·팩토리가 없다. D3D11Graphics는 모든 플랫폼에서 빌드되고 Windows 밖에서는 Unsupported를 돌려준다 | `D3D11Graphics/D3D11Device.h:40`, `D3D11Graphics.Build.cs:22-29` | 장치를 만드는 모듈이 backend를 링크한다(조건부 의존 없이). 6.1절의 "그래픽 backend를 호스트 `DynamicModules`로"는 그대로 못 한다 |
| `DynamicModules`는 Modular에서 링크하지 않고 manifest에만 싣는다. 동적 모듈과 그 링크 폐포 중 호스트 폐포 밖 모듈은 onRequest 행이 되어 `StartEngineGroup`이 건너뛰고 `Load` 때 시작한다. `Load`는 LoadingPhase를 보지 않고 지금 묶음에 넣는다(LoadingPhase는 MD6 검사에만 쓰인다). Modular는 시작 때 onRequest 행까지 DLL을 연다 | `LinkClosure.cs:96-106`, `ModuleLoader.cpp:706·819`, `ModuleTables.cs:255-272`, `ModuleLoader.h:159-163` | 동적 폐포에 셰이더 타입을 등록하는 모듈이 있으면 셰이더 호스트를 붙인 뒤·Freeze 전에 시작해야 한다(16.5절). ST3a에서는 호스트가 UiWindowHost를 링크해 RenderBase·UiRender가 `StartEngineGroup` 때 시작하므로 동적 폐포에 그런 모듈이 아직 없다 — 장면·viewport 모듈(ST9b)이 셸 폐포에 셰이더 타입을 더할 때를 위한 순서다 |
| 호스트는 동적 모듈 헤더를 볼 수 없고 `ModuleLoader::Find<T>(name)`으로 수명 객체를 얻는다. 공개 interface는 별도 header-only 모듈에 둔다 | `DynamicModuleTestApi/DynamicProbe.h`(UE `GetModuleChecked<IMainFrameModule>`), header-only 모듈은 Modular에서도 된다(`ModularExports.cs:97`) | 호스트와 셸 사이에 header-only interface 모듈을 둔다 |
| 셰이더 등록부는 Freeze 뒤 등록을 ScopeClosed로 거부하고, 호스트가 붙기 전 모듈의 등록은 생략된다. `StandaloneShaderHost`는 붙이기·`StartEngineGroup`·Freeze를 생성자에서 한 번에 한다 | `ShaderTypeRegistry.h:34·140-143`, `StandaloneShaderHost.cpp:25-45` | 셰이더 호스트를 두 단계로 나눈다(16.5절) |
| 개발 구성의 셰이더 공급자는 `DevelopmentShaderProvider` 모듈이다(UiDemo가 Release 밖에서 링크) | `UiDemo.Build.cs:17-18` | 호스트가 Release 밖에서 링크한다 |
| 엔진 없는 UI 렌더 묶음 `StandaloneShaderHost`·`StandaloneUiLaneProcessor`, 창 루프 `UiWindowSet`, 독 창 `DockWindowController`가 있다 | UI 툴킷 33장(WH2) | 셸은 UiDemo `Main.cpp`와 같은 조립을 한다 |
| 글꼴 조립(ICU 데이터·저장소 글꼴 파일·조합 글꼴)이 UiDemo `DemoFonts`에만 있다. 구성은 TextLayout 형식(`FontFaceData`·`CompositeFont`)만 쓰고 backend 생성(`InitializeTextLibraries`·`CreateTextBackend`)만 TextLayoutBackend(ClientOnly)다 | `Programs/UiDemo/Private/DemoFonts.cpp`, 글꼴 설계 3장, UI 툴킷 33.4절 | 구성 부분만 Developer 모듈로 옮긴다(16.4절) |
| 엔진 폴더 찾기 `FindEngineDirectory`(HostConfig)와 파일 읽기 `ReadWholeFile`(Core)이 있다 | `HostSettings.h:105`, `Core/FileRead.h:21` | UiDemo `ReadEngineFile`을 이것으로 바꾼다 |
| 시작 화면 `SplashScreen::Show`·`CanHide`·`Hide`와 `SplashKind::Strata`가 있다. `SplashShowDesc`는 엔진 폴더나 지정 그림이 없으면 InvalidArgument다. 띄울지는 `DecideSplashVisibility`로 정한다 | `SplashScreen.h:40-43·72-111`, `SplashImage.cpp:170`, Sandbox `EngineHost.cpp:1135-1148` | 호스트가 HostConfig로 엔진 폴더를 찾아 띄우고, 셸이 주 창 첫 프레임 뒤 `CanHide`를 지켜 닫게 한다 |
| Launch는 시험 러너이거나 `suppressSystemErrorDialogs`일 때만 시스템 오류 대화상자를 끈다 | `Launch/Private/Application.cpp:84-86·337-346` | 호스트 `configure`가 `--self-test`·`--snapshot`이면 켠다 |
| Editor 타깃 종류·Modular 기본 링크·Editor 모듈 포함 규칙이 빌드 도구에 있고, Modular 타깃의 선행 ShaderCompileWorker도 된다. Editor 타깃은 아직 없다 | `BuildRules.cs:75`, `ModuleTypeRules.cs:43`, `RuleLoader.cs:199-200`, `ShaderWorkerLocation.cpp:80-100` | `RocksStrata`가 첫 Editor 타깃이다 |

### 16.2 모듈과 연결

| 모듈 | 그룹·종류 | 의존 | 내용 |
|---|---|---|---|
| `EditorShellApi` | Editor, header-only(`HasSources => false`) | Core(`ModuleLoader`는 앞 선언) | `editor::EditorShell`(`ModuleImplementation` 파생 interface): `static constexpr const char* ModuleName = "EditorFramework"`, `virtual int32 RunShell(const EditorShellArgs&) noexcept = 0`. `EditorShellArgs`(구조체 — 포인터 칸): allocator, 모듈 로더, 명령줄 플래그(`selfTest`·`snapshot`·`frameStats`), 시작 화면을 닫을 수 있는지 묻고 닫는 함수 포인터 둘과 그 문맥 |
| `EditorFramework` | Editor, LoadingPhase `PostEngineInit`(MD6 검사용 — 실제 시작은 `Load` 시점) | 공개 EditorShellApi·ToolElements(`PanelRegistry` 공개 헤더가 독 영역·레이블 형식을 쓴다), 비공개 ToolFontSet(16.4절)·UiWindowHost·UiFramework·TextLayoutBackend·RenderBase·Graphics(backend는 16.12절 등록부로 — 링크하지 않는다) | `EditorShell` 구현(셸 수명 객체), 주 창·셸 조립과 주 루프, 패널 등록, 셸 스타일 추가분. EditorBackend 의존은 처음 쓰는 단계(ST4c)에서 더한다(4.3절 — 빈 의존을 두지 않는다) |
| `RocksStrata`(호스트) | Programs 실행 파일, `ApplicationKind::EngineHost` | Launch, EditorShellApi, SplashScreen, HostConfig, UiWindowHost, Release 밖에서 DevelopmentShaderProvider. `DynamicModules = [EditorFramework]` | 부트 순서만 쥔다(16.5절) |

- 호스트는 에디터 모듈 헤더를 보지 않는다(interface 모듈만). 그래서 에디터 모듈은 실행 중 해제(ML6)와 게임·플러그인 에디터 모듈 적재(ST7)를 막지 않는다. 호스트가 링크하는 UiWindowHost·SplashScreen·HostConfig는 Runtime 모듈이다.
- 동적 모듈의 링크 폐포는 manifest 행이 자동으로 생기므로 `DynamicModules`에는 `EditorFramework`만 적는다(`LinkClosure.cs:96-106`).
- 공개 헤더 검사: `EditorTests` 타깃의 모듈 목록에 `EditorShellApi`·`EditorFramework`를 더한다(검사 루트가 타깃 모듈이다 — `Foundation.Target.cs:64`). `RocksStrata`(Modular)는 검사하지 않는다.
- macOS: D3D11Graphics가 Unsupported를 돌려주므로 Strata는 Windows만 실행된다(ST3 범위). 셸은 장치 생성 실패를 Error 로그와 종료 코드로 알린다. macOS는 backend 등록부(16.9절 D1) 뒤다.

### 16.3 셸(ST3b)

`EditorFramework`의 `EditorShell::RunShell`이 UiDemo `Main.cpp`의 조립을 셸 용도로 한다.

1. 렌더: D3D11 장치(self-test·snapshot은 WARP) → `RenderLane` + `StandaloneUiLaneProcessor` → `LaneUiRenderer`. 셰이더 호스트는 호스트가 미리 붙이고 Freeze했다(16.5절). 장면이 붙는 ST9b에서 엔진 lane의 `UiLaneRenderer`로 바꾼다(UI 툴킷 33.7절).
2. 글꼴: `ToolFontSet`(16.4절)으로 조합 글꼴을 만들고 `FontText`에 넘긴다.
3. 창: `UiWindowSet`(앱 스타일 `EditorStyleName`) + `DockWindowController`. 주 창은 숨긴 채 만들고 첫 프레임을 그린 뒤 보인다. 시작 화면은 `UiWindowSetListener::OnWindowFrame`에서 프레임마다 `CanHide`를 물어 닫는다(최소 표시 시간 — `SplashScreen.h:96-104`).
4. 셸 화면: 제목 막대 왼쪽 주 메뉴(`MenuBar` — 고정 항목 File·Edit·Window·Help, Edit은 Transaction 연결 전이라 비활성), 주 독 영역, 상태 표시줄(아래 한 줄 — 상태 문구. 진행 자리는 진행 표시 SP-AP3과 함께 ST5f), 패널 둘(Log 자리·부품 갤러리 자리 — 빈 내용과 안내 문구. Output Log는 ST5b에서 실제 로그 보기로 바꾸고 아래 따로 둔다 — 21장).
5. 패널 등록 `PanelRegistry`(`EditorFramework` 공개 — 4.2절): 항목 = id·표시 이름·만드는 함수·소유 모듈 이름(ST3b는 문자열 — 지역화 `Text`는 ST3c). Window 메뉴가 등록 목록으로 패널을 연다. `CloseOwner`는 소유 모듈의 열린 패널을 닫는다. **ST3b 한계(ST5c에서 푼다):** 독 영역에 등록 해제가 없어 spawner 항목이 남는다(모듈 Shutdown 연결도 그때), 창 밖으로 띄운 패널은 등록째 그 창 영역으로 옮겨 가 Window 메뉴로 다시 열 수 없다(`Open`이 NotFound — 경고 로그).
6. 배치: ST3은 기본 배치만 만든다. 저장·복원·Reset Layout과 Window 메뉴 패널 체크 표시는 ST5a(20장)다.
7. 창 아이콘·스포이드 커서 그림(SVG 래스터화 — UiDemo `DemoRasterImages`)은 16.10절 O2에서 공용 자리를 정한다.

### 16.4 공용으로 옮길 것

- **글꼴 묶음:** `DemoFonts`의 구성 부분(ICU 데이터·글꼴 파일 읽기, 코드 포인트 범위별 보조 글꼴, 대체 글꼴로 `CompositeFontSpec` 만들기)을 Developer 모듈 `ToolFontSet`으로 옮긴다. 의존은 TextLayout(형식)·HostConfig(엔진 폴더)·Core(`ReadWholeFile`)다. backend 생성(`InitializeTextLibraries`·`CreateTextBackend` — ClientOnly)은 호출자(UiDemo·`EditorFramework`)가 하고 결과를 넘긴다(Developer는 ClientOnly에 의존할 수 없다 — BD25). 글꼴 파일 목록은 지금 UiDemo 상수(Roboto·나눔고딕·Noto Naskh Arabic·컬러 이모지)다. 도구는 쿠킹 결과 없이 떠야 하므로 엔진 글꼴 에셋으로 바꾸지 않는다([글꼴](../Font/15-Ft7Design.ko.md) 15.1절). Developer라 Game Release에 시험 글꼴 경로가 실리지 않는다.
- **엔진 폴더 기준 파일 읽기:** `FindEngineDirectory` + `ReadWholeFile` 조합을 HostConfig `ReadEngineFile`(`HostConfig/EngineFiles.h`, 상한 인자)로 두고 `ToolFontSet`과 UiDemo `DemoFiles::ReadEngineFile`(얇은 감쌈)이 함께 쓴다(UI 툴킷 33.4절 확인 항목의 답).
- **ICU 데이터 수명:** `InitializeTextLibraries`가 복사한다([글꼴](../Font/15-Ft7Design.ko.md) 15.4절). `ToolFontSet`은 그 뒤에 없어도 된다. 셸은 다시 실행할 때 파일을 다시 읽지 않게 모듈(`EditorFrameworkModule`)이 쥔다.

### 16.5 부트·종료(ST3d)

호스트 `Run` 순서다.

1. 명령줄: `--self-test`·`--snapshot`·`--frame-stats`·`--no-splash`·`--graphics=<backend>`(16.12절)·`--graphics-validation`·`--gpu-validation`(개정 10 — UE `-d3ddebug`·`-gpuvalidation`: 장치를 검증 계층·GPU 기반 검증으로 만든다, 끝날 때 오류 수를 Error로 남긴다)·`--warp`(개정 13 — UE `-warp`: 그래픽 카드 대신 CPU로 그린다. D3D11·D3D12만이고 다른 backend면 경고하고 카드를 쓴다). `--self-test`와 `--snapshot`은 함께 쓰지 않는다(InvalidArguments). 호스트 `configure`는 `--self-test`·`--snapshot`이면 `suppressSystemErrorDialogs`를 켠다.
2. 시작 화면: `FindEngineDirectory`로 엔진 폴더를 찾고 `DecideSplashVisibility`로 정해 `SplashKind::Strata`를 Show한다(self-test·snapshot은 띄우지 않는다).
3. 셰이더 호스트 1단계: 엔진 셰이더 호스트를 서비스로 붙이고 `StartEngineGroup`(호스트 폐포의 엔진 모듈 — DevelopmentShaderProvider 포함).
4. `Load("EditorFramework")`: 동적 폐포 중 호스트 폐포 밖 모듈(onRequest 행)이 이때 시작한다. 셰이더 타입을 등록하는 모듈은 여기서 등록한다(ST3a에는 없다 — 16.1절). 실패는 report를 Error로 남기고 종료 코드.
   - 그 뒤 기능 모듈 `StrataFeatureModules`(지금은 `AssetBrowser`)를 적재한다. 각 모듈이 Startup에서 셸 확장을 등록한다(22장 STD46). 실패는 Error와 호스트 종료 코드 25다. 위치 인자 프로젝트(22.4절 1)는 시작 화면 앞에서 푼다(실패 `ProjectOpenFailed` 12, 인자 둘 24).
5. 셰이더 호스트 2단계: Freeze.
6. `Find<EditorShell>` → `RunShell`(셸이 주 창 첫 프레임 뒤 `CanHide`를 지켜 시작 화면을 닫는다).
7. 종료: 셸이 창·lane을 닫고 돌아오면 호스트가 `ShutdownEngineGroup`과 셰이더 호스트 떼기를 하고 결과 코드를 돌려준다. 동적으로 적재한 모듈의 Shutdown은 로더 종료가 역순으로 한다.

- `StandaloneShaderHost`를 두 단계로 나눈다: 생성자는 붙이기와 `StartEngineGroup`, `Freeze()`를 따로 둔다(UiDemo는 둘을 잇달아 부른다 — UI 툴킷 33장 개정).
- 종료 확인(저장 묻기)은 편집 문서가 생기는 ST4e부터다. ST3은 주 창 닫기 = 종료다.
- 종료 때 남은 GPU 자원 0: lane 종료 전 렌더러 자원을 쓰는 객체를 모두 부순다(UiDemo와 같은 범위 순서).

### 16.6 self-test(ST3d)

- `RocksStrata --self-test`: 부트 → 셸 조립 → 패널 둘 열기 → 검사 → 정상 종료. 창을 띄우지 않고 WARP 장치로 한다. 패널 창·대화상자도 띄우지 않는다(개정 10 — UI 툴킷 33.23절 `SetWindowsHidden`. 그 전에는 대화상자가 화면에 떴고, 닫힐 때 숨긴 주 창까지 드러나 검사 화면이 사용자 앞에서 깜박였다).
- **그래픽 검증(STD300, 개정 10).** self-test는 장치를 늘 검증 계층과 함께 만든다. 렌더 lane과 자원을 모두 닫은 뒤 `Device::ValidationErrorCount()`가 0이 아니면 다른 검사가 통과해도 실패(`SelfTestFailed`)다. 종료 정리에서 GPU가 쓰는 자원을 먼저 놓는 결함도 잡는다. 검증 계층이 없는 기계는 장치가 검증 없이 계속하고(DeviceDesc 계약) 셸이 "검증하지 않았다"는 Warning을 남긴다. 디버그 계층 메시지(D3D와 DXGI)는 종류마다 처음 한 번 원문이 로그에 있고, 끝의 Error에는 장치가 마지막으로 기록한 오류(`LastError`)도 싣는다. 장치 소멸 중 나온 D3D12 메시지는 소멸자가 로그로만 남긴다(이때는 개수를 확인할 호출자가 없고, 이미 남긴 종류는 다시 남기지 않는다).
- **통과 기준은 구조·픽셀 표본 검사다**(UiDemo `VerifyGallery`와 같다 — `Main.cpp:215-216`): 메뉴 막대·독 영역·상태 표시줄·패널 둘의 배치 영역이 기대 관계이고(겹치지 않음·창 안), 영역 안 표본 픽셀이 바탕색이 아니다(그렸다), 메뉴 항목 수·패널 제목이 맞다. 그림 byte 비교는 하지 않는다(WARP 판·인코더 차이 — 같은 기계 두 빌드 비교만 확인된 근거다).
- `--snapshot`은 오프스크린 캡처를 PPM으로 쓴다(UiDemo `CaptureGallery`와 같은 경로). 사람 확인 자료이고 통과 기준이 아니다.
- 종료 코드는 UiDemo `SelfTestExitCode` 규칙(255 넘으면 로그 뒤 255)을 따른다.

### 16.7 콘텐츠·쿠킹·CI(ST3e)

- 쿠킹 제외 규칙(`/Engine/Editor` — SP-AS4, 8e29b767c)은 있고 `Engine/Content/Editor/` 폴더는 아직 없다. 셸이 쓰는 에셋이 생기면 그 폴더를 만든다(지금은 없다 — 창 그림은 `Engine/Content/Ui/Icons`).
- CI: Windows Editor Development 빌드와 `RocksStrata --self-test`를 workflow에 더한다(6.1절 — Development 한 구성부터). CI에 프로그램 self-test가 아직 없으므로 이것이 첫 항목이다(`foundation.yml:77`). Debug는 로컬 확인이다. 이 둘은 따로 된 job(`native (windows, editor)`)에서 돈다. 빌드가 50분쯤 걸리고, self-test는 WARP로 그려 20스레드 컴퓨터에서 1시간, 코어 3–4개인 러너에서는 몇 시간이 걸릴 것이라 main job에 두면 6시간 제한을 넘는다. 셰이더를 그 자리에서 짓기 때문에 DirectXShaderCompiler, SpirvCross, SpirvTools를 먼저 받는다(워커는 셋을 한꺼번에 연다). self-test 단계의 제한은 280분이다. 러너에서 이 시간을 넘으면 self-test를 둘로 나눈다.

### 16.8 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST3a | `EditorShellApi`, `Engine/Source/RocksStrata.Target.cs`(Editor·Modular, 선행 ShaderCompileWorker — UiDemo와 같은 조건 칸), `Programs/RocksStrata` 호스트(16.5절 순서, `DynamicModules`), `StandaloneShaderHost` 두 단계 분리(UiDemo 호출 갱신), `EditorFramework` 첫 모듈(`RunShell` — 렌더·창 하나를 띄우고 닫히면 끝), `EditorTests` 모듈 목록 | Windows Debug·Development 빌드, 실행하면 빈 창이 뜨고 닫으면 종료 코드 0. UiDemo self-test 같음. Game·Program 타깃 빌드 결과가 바뀌지 않는다 |
| ST3b | 16.3절 셸 화면과 `PanelRegistry`, 16.4절 `ToolFontSet` 이전(UiDemo도 바꿈 — UI 세션 rocks-51에 UiDemo 편집 구간 알림) | 셸이 메뉴·독·상태 표시줄·패널 둘을 그린다. UiDemo self-test·스냅샷이 이전과 같다 |
| ST3c | 16.13절: 셸 스타일 추가분(`EditorFramework/Style`), 셸 문자열 지역화(SP-AP4 — `LocalizedTextDesc`, 영어 원문) | 셸 화면 문자열이 모두 표의 `LocalizedTextDesc`. Localization 시험(ID·revision 기준값, 중복 거부), self-test·정책 통과 |
| ST3d | 16.5절 시작 화면·종료, 16.6절 self-test | `--self-test`가 0으로 끝난다. 종료 때 남은 객체·GPU 자원 0 |
| ST3e | 16.7절 CI | CI의 Editor Development 빌드·self-test 통과 |

### 16.9 6장 정정

| ID | 6장 내용 | 정정 | 이유 |
|---|---|---|---|
| D1 | 그래픽 backend를 호스트 `DynamicModules`로(6.1절 모듈 적재 행) | (해소 — 16.12절) 그래픽 backend 등록부를 두어 6.1절대로 호스트 `DynamicModules`에서 고른다. ST3a·ST3b는 등록부가 없어 `EditorFramework`가 D3D11을 링크했다 | backend 등록부·팩토리가 없었다(16.1절) |
| D2 | 호스트 의존은 Launch뿐(4.2절 표) | Launch + `EditorShellApi`(header-only) + SplashScreen + HostConfig + UiWindowHost + Release 밖 DevelopmentShaderProvider | 셸 interface, 부트 앞의 시작 화면(엔진 폴더), 셰이더 호스트 두 단계(동적 모듈보다 먼저 붙인다), 개발 셰이더 공급자 |
| D3 | 동적 모듈은 실행 중 늦게 적재된다는 뉘앙스(6.1절) | Modular는 시작 때 onRequest 행까지 DLL을 연다. 늦는 것은 모듈 Startup이다 | `ModuleLoader.h:159-163` |

### 16.10 열린 항목

- O1: Editor 그룹 모듈의 기본 LoadingPhase를 `PostEngineInit`으로 둘지(13장 SO11 — ST1c). ST3은 `EditorFramework` 규칙에 명시한다.
- O2(정함): 창 아이콘·스포이드 커서 그림 읽기(UiDemo `DemoRasterImages` — SVG 래스터화)는 UiWindowHost로 옮긴다(창 그림이라 창 호스트 몫 — 엔진 UI 그림 `RegisterEngineUiImages`와 같은 자리). 시작 화면·창 아이콘을 다루는 ST3d에서 옮기고 셸 창에 건다.
- O3: `HostKind`(6.3절 실행 종류)는 ST3에서도 쓰지 않는다(SO9).

### 16.12 그래픽 backend 등록부(D1 해소)

사용자 지시(2026-12-04 "등록부 니가 직접 넣어")로 이 세션이 넣는다. 오디오 출력 backend 등록부(`AudioOutputBackendRegistry` — 오디오 3.33.6절)와 같은 꼴이다. UE는 RHI 모듈을 실행 중 적재해 고른다(`RHIInit`·`PlatformCreateDynamicRHI` — `-d3d11`·`-vulkan` 명령줄).

- **등록부:** `graphics::GraphicsBackendRegistry`(Graphics 모듈 `Graphics/GraphicsBackendRegistry.h`, 호스트 서비스 `ROCKS_DECLARE_HOST_SERVICE`). backend(`graphics::Backend`)마다 장치 생성 함수(`Result<UniquePtr<Device>>(*)(Allocator&, const DeviceDesc&, DeviceCreateReport*)`) 칸 하나: `SetFactory(backend, factory)`·`Factory(backend)`. backend 구현 모듈 이름 `BackendModuleName(backend)`("D3D12Graphics"·"D3D11Graphics"·"OpenGLGraphics"·"VulkanGraphics", Metal은 빈 값)도 여기 둔다.
- **backend 모듈:** D3D12·D3D11·OpenGL·Vulkan 모듈의 수명 객체가 Startup에서 서비스가 있으면 자기 칸에 factory를 넣고(이미 다른 것이 있으면 Info 로그 뒤 그대로), Shutdown에서 자기 것일 때만 뺀다(오디오와 같다). 서비스가 없는 호스트(게임·Sandbox — 지금처럼 직접 링크)에는 영향이 없다.
- **호스트(`RocksStrata`):** 등록부를 만들어 서비스로 올린다(셰이더 호스트 1단계 앞). 명령줄 `--graphics=<이름>`(`BackendName` 철자 — `D3D11`·`D3D12`·`Vulkan`·`Metal`)으로 고르고, 없으면 플랫폼 기본(Windows D3D12, macOS Metal, 그 밖 Vulkan — Windows는 2026-12-08 사용자 결정으로 D3D11에서 바꿈)이다. `Load(BackendModuleName(backend))` → factory 확인(없으면 Error와 종료 코드) → `Load("EditorFramework")` 순서다. 고른 backend를 `EditorShellArgs::graphicsBackend`로 넘긴다. `DynamicModules = [EditorFramework, AssetBrowser, D3D11Graphics, D3D12Graphics, VulkanGraphics, MetalGraphics]`(AssetBrowser는 22장 기능 모듈)(데스크톱 OpenGL은 제외 — GL ES만 남긴다는 결정).
- **셸:** D3D11 링크를 지우고 `args.modules`의 서비스에서 등록부를 찾아 그 backend의 factory로 장치를 만든다(self-test·snapshot은 `preferSoftware`). 장치 생성 실패는 backend 이름과 함께 Error다.
- **확인(2026-12-04):** `--graphics=D3D11`·`D3D12`·`Vulkan` 셋 다 self-test 통과(D3D11 WARP, D3D12 WARP, Vulkan은 소프트웨어 ICD lavapipe — `VK_ADD_DRIVER_FILES`로 지정해야 한다, 없으면 소프트웨어 장치가 없어 Unsupported), 창 모드 세 backend 모두 셸이 그려짐(화면 캡처 확인 — Vulkan은 GTX 1060 하드웨어). 창 UI가 D3D12·Vulkan에서 도는 첫 확인이다.

### 16.13 셸 문자열·스타일(ST3c — SP-AP4·SO10)

**문자열.** 셸과 기능 모듈의 화면 문구는 현지화 설계의 코드 문구 `Loc("키", "원문")`(Docs/Design/Localization 4장 — 키가 번역 자리, 원문 revision으로 낡은 번역을 안다)이고, 번역하지 않는 제품 이름("Rocks Strata" 창 제목)은 `Invariant`다. 원문은 영어이고 로그 문구는 지역화하지 않는다(UE와 같다). 키는 영역 이름으로 시작한다(셸 `Shell.Menu.File`, 기능 모듈 `AssetBrowser.Panel.Name`·`LevelEditor.Panel.Outliner`·`Inspector.Panel.Inspector`). 문구는 쓰는 파일의 `constexpr TextLiteral` 상수다(표·enum 없음).
- 화면 부품은 `Text`를 받아 레이블에 묶고 그 창의 언어로 푼다(언어가 바뀌면 다시 푼다 — 현지화 9.2절). 패널 이름 `PanelDesc::displayName`(Text)은 탭 머리 레이블과 Window 메뉴 항목에 묶인다. 레이블 factory `PanelLabelFactory`는 `(const Text&, const FontStyle&)`이고 셸이 패널 셰이퍼로 `MakeStyledLabel`을 부른다.
- 처음 설계(ST3c)의 `LocalizedTextDesc{namespace, key, source}`·`ShellTexts`(셸 문맥으로 한 번 풀어 화면 수명 동안 쥔 문자열)는 현지화 LZ2c2에서 지웠다(Docs/Design/Localization 9.2c절).
- **범위 밖:** 번역 catalog 파일·culture 설정·실행 중 언어 바꾸기·원문 모으기 도구는 현지화 설계(LZ3–LZ6)가 맡는다.

**스타일.** 도구 스타일 집합(`EditorStyle` — UE `FAppStyle`의 Starship 값)은 그대로 두고, Strata 전용 값은 자식 집합 `StrataStyle`(부모 `EditorStyle`)에 둔다(5.3절 표 61행). UE 에디터 모듈이 자기 `FSlateStyleSet`을 등록하는 것과 같다.

- `EditorFramework/Style/StrataStyle.h`(공개 — 다른 Editor 모듈이 키를 쓴다): `StrataStyleName`, 키 상수(`StrataStyleKeys::StatusBarBackground` 등), `AddStrataStyles(StyleSet&)`.
- 값(1차): 상태 표시줄 바탕(`StyleBrush` — 테마 Panel 색 상자, UE `"StatusBar.Background"` = `FSlateColorBrush(Panel)` — `StarshipCoreStyle.cpp:1977`), 상태 표시줄 여백(`Vec4 {8,3,8,3}`), 빈 패널 안내 여백(`Vec4 {12,12,12,12}`). 형식은 `StyleSet`의 기존 칸(`StyleBrush`·`Vec4`)만 쓴다(새 형식은 SP-UI11 `StyleSet` 확장 뒤).
- 연결: 셸이 `CreateStandardStyleRegistry`로 등록부를 만들고 `StrataStyle`을 등록해 `UiWindowSet::SetStyleRegistry`(새 — 첫 창 앞)로 넘기고 앱 스타일을 `StrataStyle`로 둔다. 셸은 `StrataStyle` 집합을 SharedPtr로 셸 수명 동안 쥐고(등록부의 `FindSetRaw` 주소는 다음 등록까지만 유효), 셸 부품은 등록부의 `FindStyle`로 값을 읽는다. self-test는 상태 표시줄 바탕이 스타일에서 왔는지 본다. 값이 없으면 계약 위반이라 Error와 실패다(조용히 기본값을 쓰지 않는다).

### 16.14 ST3d 상세(시작 화면·창 그림·캡처·self-test)

- **호스트 시작 화면**(16.5절 2, SplashScreen SP4): `DecideSplashVisibility` 입력은 `interactiveHost = true`, `opensMainWindow`·`unattended`는 self-test·snapshot이 아닌지·인지, `noSplashOption = --no-splash`, `desktop = QueryDesktopSessionState()`, `settingsEnabled = true`(Strata는 아직 설정 문맥이 없다 — `ui.splash.*`는 설정이 붙을 때). `SplashKind::Strata`, 엔진 폴더는 `FindEngineDirectory`, 칸은 `Title` "Rocks Strata"(프로젝트가 생기면 ` — <프로젝트>`)·`Version` "Rocks Engine <주.부.패치>"(`build::CurrentEngineVersion` — 브랜치·커밋 꼬리는 빌드 설명 API가 생길 때). 진행 원천은 없다(막대 불확정 — 시작 진행 보고는 Strata가 `Engine::Initialize`를 쓸 때). 못 띄우면 Warning 뒤 계속한다. 셸은 `EditorShellArgs`의 `canHideSplash`·`hideSplash`·`splash`로 받는다.
- **셸의 시작 화면 넘기기**: 시작 화면이 있으면 주 창을 숨긴 채 만들고(`visible = false`), 한 번 그릴 때까지와 `canHideSplash`가 참이 될 때까지 Step을 돈다(그리지 않은 Step 뒤에는 `SplashPollMilliseconds`(16)만 기다린다). 그 뒤 `ShowAndActivate` → 보인 창이 한 프레임을 더 그린 뒤 `hideSplash`다(SplashScreen 9.4절 2 — 숨긴 창에 낸 present가 보이는 순간 남는다는 보장이 없다). UE는 게임 경로가 첫 프레임 뒤 닫고(`GameEngine.cpp:2014`) 에디터는 주 창을 만들기 전에 닫는다(`UnrealEdGlobals.cpp:306`) — Strata는 게임 경로처럼 늦게 닫아 빈 틈을 없앤다. 주 창이 그 사이 닫히면 시작 화면을 닫고 끝낸다. 시작 화면 칸 셋(`splash`·`canHideSplash`·`hideSplash`)은 함께 있거나 함께 없다(일부면 InvalidArguments).
- **셸의 시작 단계 넘기기**(개정 9, SplashScreen 7.2a절 개정 12): 선택 칸 `enterStartupStage(void* splash, ShellStartupStage)`를 `splash`가 있을 때만 부른다. 장치를 만들기 직전에 `Shaders`, 렌더 lane 시작 작업을 기다린 `Flush` 뒤(성공·실패 모두 — 실패면 곧 끝난다)에 `FirstFrame`이다. 셰이더 컴파일은 lane 시작 작업(장치 셰이더 집합 열기)에 있으므로 그 구간이 시작 화면 Shaders 단계가 되고, 호스트가 셰이더 준비 진행을 단계 계수로 보인다. 호스트 쪽 단계 순서는 HostServices → Content → Shaders → FirstFrame이다.
- **창 그림**(O2): `DemoRasterImages`를 UiWindowHost `Rendering/WindowRasterImages`로 옮긴다(이름은 Rocks식 — 엔진 SVG 하나를 크기마다 래스터화). 경로·크기 상수(Rocks 로고 창 아이콘, 스포이드 커서와 hotspot)도 함께 둔다. 셸은 둘을 읽어 `UiWindowSet::SetWindowImages`에 건다. 못 읽으면 원인 Warning 뒤 OS 기본 아이콘·Crosshair다(UiDemo와 같다). UiDemo는 UI 세션의 UiDemo 편집 구간이 끝난 뒤 이것으로 바꾸고 `DemoRasterImages`를 지운다.
- **창 캡처**: `UiWindowSet::CaptureWindow(UiWindow&, Array<uint8>& rgba, uint32& width, uint32& height)` — 그 창의 마지막 batch를 같은 크기 오프스크린 타깃에 창 바탕(테마 Background)과 함께 그려 RGBA(위→아래, 4 byte/픽셀)로 읽는다. Step 밖에서 부른다. 한 번도 그리지 않은 창·크기 0, 마지막 batch가 지금 창 크기나 아이콘 atlas revision과 맞지 않으면(크기 조절 반영 전·atlas 비움 뒤 — 틀린 그림을 성공으로 내지 않게) `NotReady`이고 호출자는 Step을 한 번 더 돈다(self-test는 `MaxCaptureAttempts`(3)까지). 숨긴 창도 된다(self-test).
- **PPM**: `EncodePpm(rgba, width, height, out)`(UiWindowHost `Capture/PpmImage.h` — P6 RGB). UiDemo 갤러리 캡처의 PPM 쓰기도 위 편집 구간 뒤 이것으로 바꾼다.
- **self-test 픽셀 표본**(16.6절): 셸 구조 검사(두 탭 머리가 있음 포함) 뒤 주 창을 캡처해 본다 — (1) 독 영역과 상태 표시줄의 Output Log 서랍 단추의 가운데 화소가 창 바탕색(테마 Background를 sRGB로)이 아니다(그 영역을 그렸다), (2) 메뉴 막대·상태 표시줄·두 탭 머리(`DockManager::TabHeader`) 영역 안에 그 영역의 바탕(안쪽 모서리 화소)과 다른 화소가 있다(글자를 그렸다). 비교는 채널마다 `ShellPixelTolerance`(8/255) 밖이면 다르다고 본다. 판정 함수는 `Shell/ShellPixelChecks`(장치 없이 시험 — 바탕만 칠한 그림에서 실패하는 음성 시험 포함, EditorTests). 실패는 무엇을 보았는지 Error 로그와 종료 코드 `SelfTestFailed`(9)다.
- **self-test 프레임 돌리기**(`DrawShellFrames`): 조작 뒤 Step을 `ShellCheckFrames`(3)번 돌려 미룬 일(창 빼기·메뉴·도구 막대 다시 짓기·레이아웃)을 반영한다. 실패는 Step 오류뿐이다(원인 이름 Error 로그). Step은 바뀐 것이 있을 때만 다시 그리므로(`UiWindowSet::Step`이 참 = 다시 그린 창 있음) "세 프레임 동안 다시 그린 창 없음"은 실패가 아니다 — 그것을 실패로 보면 앞 조작에서 이미 다 그린 뒤 같은 상태를 다시 확인하는 검사(같은 에셋 다시 열기 뒤 캡처, 창 닫기, 모달 버튼 뒤)가 비동기 일이 언제 끝나는지에 따라 갈렸다(개정 8 전 "The shell drew no frame" 실패 여섯 건). 그리기 확인은 캡처 몫이다: 한 번도 그리지 않은 창은 `CaptureWindow`가 NotReady이고 `Capture`는 Step을 한 번 더 돌고 다시 찍어 `MaxCaptureAttempts`(3)번째에도 NotReady면 실패한다(그래서 그리지 못하는 셸은 주 창 캡처에서 실패한다). 한 번 그린 창은 캡처가 늘 그 마지막 batch로 성공하므로, 조작 뒤 내용이 그려졌는지는 캡처한 그림의 픽셀 표본(`HasMarksOnOwnBackground` 등)이 본다.
- **`--snapshot`**: self-test처럼 숨긴 창·WARP 장치·배율 1로 셸을 조립해 몇 프레임 그린 뒤 캡처해 `Saved/RocksStrata/Shell.ppm`(현재 폴더 기준 — UiDemo `Saved/UiDemo`와 같은 자리)에 원자 교체로 쓴다(`WriteFileAtomically`). 사람 확인 자료이고 통과 기준이 아니다. 쓰기 실패는 원인 이름과 Error, 종료 코드 `SnapshotFailed`(10).
- **ShaderCompileWorker 찾기**: 출력을 지정한 빌드(CI `/p:NativeOutput=X`)는 선행 타깃을 `X-shadercompileworker`에 둔다(빌드 도구 `SeparateTargetOutput`). `FindShaderCompileWorker`가 이 자리도 찾는다(ST3e에서 드러남 — 시험 `ShaderWorkerLocation*`).

### 16.15 self-test를 고르고 나누기(개정 12)

self-test는 창이 늘면서 한 번에 60분이 넘게 걸린다. 끝의 창 하나가 실패해도 처음부터 다시 돌려야 한다. 그래서 검사마다 이름을 붙이고, 고르고, 나누어 따로 돌린다. 인자가 없으면 앞과 같이 전부, 같은 차례로 돈다.

| 인자(`--self-test`와 함께) | 뜻 |
|---|---|
| `--self-test-only=<이름,…>` | 이 검사만 돈다 |
| `--self-test-skip=<이름,…>` | 이 검사를 뺀다. only와 함께 쓰면 고른 것에서 뺀다 |
| `--self-test-part=<k>/<n>` | 고른 것을 n으로 나눈 k번째(1부터)만 돈다. n개를 모두 돌리면 빠지는 검사가 없다 |
| `--self-test-list` | 고른 검사의 이름과 걸리는 시간(초)을 도는 차례로 알리고 끝낸다. 창과 장치를 만들지 않는다 |
| `--self-test-folder=<폴더>` | self-test 프로젝트와 캡처를 둘 폴더다. 없으면 `Saved/RocksStrata`다. 여러 개를 함께 돌리면 저마다 다른 폴더를 준다 |
| `--self-test-screen=<폭>x<높이>` | 작업 영역이 이만한 화면에서 도는 것처럼 창을 놓는다. CI의 화면은 1024x768이고 작업 표시줄을 빼면 `1024x720`이다. 작은 화면에서만 나는 실패를 큰 화면의 컴퓨터에서 다시 볼 때 쓴다 |
| `--ui-scale=<%>` | 창이 이 배율의 모니터에 있는 것처럼 연다(100–500). self-test가 아닌 실행에도 준다. 배율이 100%인 컴퓨터에서 150%와 200%의 화면을 볼 때 쓴다. Windows가 배율 메시지를 다른 프로그램에서 받지 않아 밖에서는 바꿀 수 없다 |

- **이름.** `Tryout`, `Level.Viewport`, `NewAsset.StaticMesh`처럼 점으로 묶는다. 끝에 `*`를 쓰면 앞이 같은 것 모두다(`NewAsset.*`). 대소문자는 가리지 않는다. 어느 검사와도 맞지 않는 이름이 하나라도 있거나, 고른 것이 없거나, 인자의 값이 비었으면 그 이름을 Error로 알리고 `InvalidArguments`로 끝낸다. 오타 하나로 아무것도 검사하지 않고 통과하면 안 된다.
- **기대는 검사.** 앞 검사가 만든 것을 쓰는 검사는 표의 `needs`에 그 이름을 적는다(둘까지). 고르면 함께 돈다. 기대는 검사를 skip으로 뺐으면 오류다. 기대는 것이 없으면 건너뛰지 않고 실패한다. Save Content 물음은 앞의 머티리얼 창 검사가 열어 둔 사본을 썼는데, 자기 사본을 만들도록 바꿔 따로 돌 수 있다.

| 검사 | 기대는 것 |
|---|---|
| `SampleAssets` | `NewAsset.SoundGraph`가 만든 소리 에셋 |
| `Level.Tryout`, `Level.Viewport` | 레벨에 끌어다 놓는, `NewAsset.SoundGraph`가 만든 소리 에셋 |
| `Level.Tryout`, `Level.Picture`, `Level.Viewport` | `Level`이 만들어 연 레벨 |
| `MeshPreview.SkeletalMesh`, `Sample.*` | `MeshPreview.Import`가 임포트한 스킨 메시 |

- **나누기.** 표의 `seconds`(잰 시간)로 오래 걸리는 것부터, 그것을 더했을 때 가장 적게 걸리는 몫에 넣는다. 기대는 검사가 그 몫에 없으면 그 시간도 더해 센다. 그래서 비싼 것에 기대는 검사는 같은 몫으로 모이고, 싼 준비는 몫마다 되풀이된다. 같은 인자는 늘 같은 몫을 준다. `seconds`는 나누는 데만 쓰므로 틀려도 검사 결과는 같다. 몫이 비면 오류다.
- **빠진 것을 알림.** 표에 없는 이름으로 묻거나, 골랐는데 돌지 않은 검사가 있으면 self-test가 실패한다. 표와 코드가 어긋난 채 검사가 조용히 사라지지 않는다.
- **늘 하는 것.** 셸 구조 검사와 끝의 "열린 레벨이 없다" 검사는 고르지 않아도 한다. 다른 검사가 모두 그 위에 선다.
- **사용자 프로젝트.** 콘텐츠를 바꾸는 검사(`scratchOnly`)는 self-test가 만든 프로젝트에서만 있다. 프로젝트를 준 실행에서 그 이름을 고르면 맞는 것이 없다는 오류다.
- **되풀이 없애기.** 에셋 새로 고침 검사(`AssetRefresh`)는 메시가 보일 때까지 기다리려고 메시 편집기의 창 검사를 통째로 한 번 더 돌았다(200초). 로드가 끝날 때까지 기다리는 것으로 바꾼다. 그 창 검사는 `MeshPreview.StaticMesh`가 한다.
- **함께 돌릴 때.** self-test는 폴더의 `SelfTest.lock`을 잠그고 돈다. 같은 폴더를 쓰는 self-test가 이미 돌고 있으면 그 프로젝트를 지우지 않고 오류로 끝낸다. 프로젝트와 캡처 말고 나누어 쓰는 것은 엔진 콘텐츠와 셰이더 캐시인데, 에디터 여러 개가 함께 쓰는 자리라 그대로 둔다. WARP는 CPU를 모두 쓰므로 프로세스 수만큼 빨라지지는 않는다.
- **작은 화면(개정 15).** 검사는 화면 크기에 기대지 않는다. CI의 화면은 1024×720이라 에셋 창이 666×468로 열리고, 그 크기에서 네 검사가 실패했다. 제품은 맞게 움직였고 검사가 큰 창을 짐작했다.
  - 툴바의 콤보는 폭이 모자라면 넘침 메뉴로 들어간다. 메뉴를 여는 검사는 `ToolBarMenuCheck`로 연다. 콤보가 보이면 그 단추로, 넘쳤으면 넘침 메뉴의 줄로 연다. 줄에 이름이 없으면 사람이 고를 수 없으므로 실패다. 넘침 메뉴에 들지 않는 콤보(`appearsInOverflow = false`)는 줄로 세지 않는다.
  - 플레이어 창이 겹치지 않는지는 320×240 창으로 본다. 기본 크기(640×480) 둘은 1024 화면에 나란히 들지 않고, 그때 놓는 규칙(57.4절 4, UE와 같음)은 맨 윗줄로 되돌아가 겹쳐 놓는다.
  - 물체의 색을 세는 검사는 픽셀 수가 아니라 창 넓이의 몫(0.5%)으로 본다.
  - 상태 표시줄을 그렸는지는 막대 한가운데가 아니라 Output Log 서랍 단추에서 본다. 폭이 1024이면 한가운데가 콘솔 입력 칸이고, 그 색(0F0F0F)은 창 바탕(151515)과 허용치(8) 안에서 같다.
  - 캡처에서 볼 자리는 그리기가 꼭짓점을 맞추는 규칙(가까운 정수, .5는 올림)으로 구한다(`ToPixelRect`). 소수점을 버리면 배치가 244.5 같은 자리일 때 한 화소 위를 보고, 지평선이 칸 경계에 걸린 썸네일에서 허용치를 넘는다.
  - 목록의 행을 보는 검사는 그 행을 보이는 데로 옮기고 행 요소가 있는지부터 본다. 낮은 Outliner에는 행이 셋쯤만 보이고, 화면 밖의 행은 요소가 없다. 행이 없어도 참이 되는 "표시가 없다"로 끝내지 않는다.
  - 화면의 그림을 견주는 검사는 찍기 전에 포인터를 창 밖으로 옮기고 툴팁을 닫는다. 앞 검사가 둔 포인터 아래의 툴팁이 느린 컴퓨터에서 그림을 덮는다.
- **시험.** 고르기(그대로, `*`, 대소문자, 맞지 않는 이름, 빈 항목), 빼기, 기대는 것 더하기와 뺀 것에 기대는 오류, 나누기(모두 모으면 전부, 몫마다 기대는 것이 있음, 같은 답, 빈 몫, 틀린 글), 표의 이름이 겹치지 않고 `needs`가 앞에 있음, 돌지 않은 것 찾기를 EditorTests가 장치 없이 본다.

### 16.16 켜 둔 에디터의 화면 찍기(개정 16)

사람이 쓰는 것처럼 움직인 에디터의 화면을 스크립트가 찍어 확인할 때 쓴다. 창 그림을 OS에서 얻으면 원격 접속이 끊기거나 화면이 잠긴 동안에는 마지막 그림만 나온다. self-test의 캡처(16.14절)처럼 GPU에서 읽으면 늘 된다.

- **켜기.** `--capture-requests=<폴더>`를 준 실행에서만 한다. 없으면 파일을 보지 않는다. `--self-test`·`--snapshot`과 함께 쓰면 `InvalidArguments`다. 홈 창만 띄운 실행은 하지 않는다.
- **요청.** 폴더에 `capture.request`를 둔다. 내용은 찍을 이름이고 글자·숫자·`-`·`_`만 64자까지다. 다른 이름으로 쓴 뒤 옮겨야 반쯤 쓴 파일을 읽지 않는다. 에디터는 쉬는 동안 입력을 기다리므로 창에 아무 메시지나 보내 깨운다.
- **답.** 열린 창마다 `<이름>-<번호>.ppm`을 쓰고 요청 파일을 지운다. 0번이 주 창이고 나머지는 연 차례다. 지워진 것이 끝났다는 표시다.
- **아직 그리지 않은 창.** 요청을 두고 30프레임까지 다시 찍는다. 그래도 그려지지 않은 창은 빼고 Warning을 남긴다.

### 16.11 개정 기록

| 개정 | 내용 |
|---|---|
| 1 | 초안(ST3 착수 — 사실 확인, 모듈 연결, 셸·부트·self-test·CI, 6장 정정 D1·D2) |
| 2 | 교차 검증(리뷰어 1명, 필수 4·권장 9·참고 6) 반영: 부트 순서(셰이더 호스트 두 단계 — 동적 폐포의 셰이더 타입 등록이 Freeze 앞에 오게), 호스트 의존(DevelopmentShaderProvider·HostConfig·UiWindowHost), 시작 화면(`DecideSplashVisibility`·`CanHide`·숨긴 주 창), self-test 통과 기준을 구조·픽셀 표본으로(byte 비교 철회), 글꼴 묶음을 Developer `ToolFontSet`으로(backend 생성은 호출자), 엔진 경로 API 확정, EditorBackend 의존을 ST4c로, `Load` 의미, 오류 대화상자, D3D11 조건부 의존 불필요·macOS 범위 밖, 공개 헤더 검사 경로, 정정 D3 |
| 3 | ST3a 구현과 리뷰(권장 4·참고 7) 반영: `EditorShellApi` 의존·인자 형태를 코드에 맞춤, `EditorFramework` 의존에 Graphics, 셰이더 호스트 두 단계의 근거 정정(ST3a 동적 폐포에는 셰이더 타입 등록 모듈이 없다), `--snapshot`은 ST3d 전까지 Unsupported, 창 실행은 고 DPI 인식, self-test는 한 번은 그렸는지 확인, Modular 링크용 export 매크로(DxgiGraphics·GraphicsTypes Sampler 이름 함수·D3D11 장치 생성), 엔진 UI 그림 등록 공용화(`RegisterEngineUiImages`) |
| 4 | ST3b 구현과 리뷰(필수 2·권장 5·참고 6) 반영: `EditorFramework` 의존 표를 코드에 맞춤, `PanelRegistry` 한계(등록 해제·띄운 패널 다시 열기 — ST5c), 상태 표시줄 진행 자리는 ST5f, 공용 `ReadEngineFile`(HostConfig), ICU 데이터를 셸 모듈 수명으로, O2 결정(UiWindowHost, ST3d) |
| 5 | 그래픽 backend 등록부(16.12절 — 사용자 지시)로 정정 D1 해소: 호스트가 `--graphics=`로 backend 모듈을 적재해 고르고 셸은 등록부로 장치를 만든다 |
| 6 | ST3c 설계(16.13절): 코드 문자열 키(`LocalizedTextDesc` — (namespace, key) 파생 ID, 원문 파생 revision), 표 배치, 해석 자리, catalog 파일·culture는 SO10 후속. `StrataStyle` 자식 집합과 `UiWindowSet::SetStyleRegistry`. 구현 리뷰(필수 1·권장 8·참고 6) 반영: 번역이 낡거나 없으면 Warning(`ResolveLocalizedText` — Localization 공용으로), revision에 도메인, 빌드 때 표 검사, 한 번만 풀기, 패널 이름 key 필수, 상태 표시줄 색 UE Panel, `StrataStyle` SharedPtr 보유 |
| 7 | ST3d 상세(16.14절) — 구현 리뷰(필수 2·권장 6·참고 7) 반영: 보인 뒤 한 프레임 더 그리고 시작 화면 닫기, 탭 머리·메뉴 이름 글자 표본, 캡처 NotReady 조건, 스냅샷 원자 쓰기, 인자 검사, `ShellPixelChecks` 음성 시험, `EncodePpm` 시험, 워커 찾기의 지정 출력 규칙. 처음 내용: 호스트 시작 화면 입력·칸, 셸의 숨긴 주 창 → 첫 프레임·`canHideSplash` 뒤 보이기, 창 그림을 UiWindowHost `WindowRasterImages`로(O2), `UiWindowSet::CaptureWindow`·`EncodePpm`, self-test 픽셀 표본 셋, `--snapshot` PPM |
| 8 | self-test 프레임 돌리기(16.14절): `DrawShellFrames`는 Step 오류만 실패로 본다 — 다시 그린 창이 없음은 실패가 아니고, 그려졌는지는 캡처(NotReady 재시도)가 본다. 시간에 따라 갈리던 "The shell drew no frame" 실패 여섯 건 해소 |
| 9 | 셸의 시작 단계 넘기기(16.14절 — 사용자 보고 "스플래시가 5–7%에서 한참 멈춘다"): `EditorShellArgs::enterStartupStage`로 장치 생성 직전 Shaders, lane 시작 뒤 FirstFrame. 셰이더 컴파일이 FirstFrame 첫머리에 문구 없이 묻혀 있었다 |
| 10 | 16.5절 1·16.6절 STD300(사용자 보고 "자동 시험 끝에 빨강·초록 화면이 잠깐 보인다", 종료 때 사용 중 GPU 자원 해제): self-test가 창을 하나도 띄우지 않음, 그래픽 검증을 늘 켜고 오류가 있으면 실패, `--graphics-validation`·`--gpu-validation` |
| 11 | 16.7절 CI: Editor 빌드와 self-test를 따로 된 job으로 나누고 셰이더 도구 셋을 받게 함(도구가 없어 self-test가 시작하지 못했다) |
| 12 | self-test를 고르고 나누기(16.15절, 리뷰 반영: 둘에 기대는 검사, 폴더 잠금, 빈 값 오류): 검사마다 이름, `--self-test-only`·`--self-test-skip`·`--self-test-part`·`--self-test-list`·`--self-test-folder`, 기대는 검사, 빠진 검사 알림, 에셋 새로 고침 검사의 되풀이 없애기 |
| 13 | 16.5절 1: `--warp`. 그래픽 카드를 다른 일이 쓰는 동안에도 에디터를 띄워 화면을 확인할 수 있어야 한다 |
| 14 | `--self-test-screen`(16.15절): CI에서만 실패하는 검사를 같은 크기의 화면에서 다시 돌려 볼 수 있어야 한다 |
| 15 | 작은 화면에서도 통과하는 self-test(16.15절): `ToolBarMenuCheck`, 작은 플레이어 창, 창 넓이로 정하는 색 기준. CI의 실패 여섯의 원인이 창 크기였다 |
| 16 | `--capture-requests`(16.16절): 켜 둔 에디터의 창을 GPU에서 읽어 찍는다. 원격 접속이 끊긴 동안에는 창 그림을 얻을 수 없어 화면 확인이 멈췄다 |
| 17 | `--ui-scale`(16.15절): 높은 배율의 화면을 확인할 길이 없었다. PlatformWindow에 `SetWindowScaleOverride` |
| 18 | 상태 표시줄의 픽셀 검사를 서랍 단추에서 봄(16.15절 "작은 화면"): 한가운데는 창 폭에 따라 콘솔 입력 칸이다 |
| 19 | 작은 화면의 self-test 실패 둘(16.15절 "작은 화면"): 캡처의 자리를 그리기처럼 반올림, 보이지 않는 목록 행을 보이게 한 뒤 검사 |
