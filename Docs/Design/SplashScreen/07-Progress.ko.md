# 시작 화면(스플래시) — 7. 진행 연결

[목차](README.ko.md)

## 7. 진행 연결

### 7.1 당겨 오기

- 스플래시는 상태 소스 `SplashStatusSource{poll, release, context}`를 받아 **소유**한다. `poll`은 스플래시 스레드(Windows)·메인 스레드(macOS)에서 `kSplashPollInterval`(0.1 s)마다 불린다. `release`는 Hide가 스플래시 스레드(macOS는 타이머)를 멈춘 뒤 한 번 불린다. 그래서 소스의 수명은 스플래시가 정하고 호스트 객체의 소멸 순서와 무관하다.
- 진행 중계(`ProgressHub::Snapshot`)는 아무 스레드에서 당길 수 있으므로(ProgressReporting 7.2절) 호스트 스레드가 모듈 시작이나 셰이더 대기로 막혀도 화면이 갱신된다(UE 1.6절의 한계를 고친다). UI 펌프 hook(ProgressReporting 6.3절)은 쓰지 않는다.
- `SplashScreen` 자체는 Progress를 모른다. 소스 구현(`StartupProgress::MakeSplashSource`가 만드는 poll·release — `Private/Common/StartupProgress.cpp`)이 중계를 읽는다. 그 context는 시작 작업 id·자기 스냅샷 allocator·해석 문맥 `TextContextSnapshot` **사본**(참조 계수 — 넘긴 쪽이 먼저 놓아도 된다, 현지화 5.6절)만 갖고 `StartupProgress`를 가리키지 않는다(작업이 끝나거나 hub가 내려가도 id 조회는 "없음"일 뿐이다 — ProgressReporting 5.3절). 소스가 없으면(시험·PG2 전) 글자는 `SetText`로만 바뀐다.
- poll은 사건을 쓰지 않으므로 매번 cursor 0("지금부터")으로 당기고, 스냅샷의 Text 사본(다른 작업 문구 포함)을 poll 안에서 놓는다 — 다른 보고자의 Text allocator 수명 계약을 스플래시 Hide까지 넓히지 않는다. Snapshot이 `NotReady`·`ShuttingDown`이면 끝남, 다른 오류(할당 실패 등)는 지난 상태를 두고 다음 poll에서 다시 당긴다(SP2 리뷰).

### 7.2 시작 작업과 문구 고르기

- 호스트가 Show 직전에 최상위 작업 "Starting <앱>"을 연다(`presentation = Hidden` — 명령줄 보고기에 시작·끝만 남는다). `StartupProgress`가 이 작업을 갖고 호스트 스레드를 Primary로 바인딩한 뒤 가장 바깥 구간(8.1절 단계)을 연다.
- **시작 경로의 진행은 모두 시작 작업의 Primary 구간 안에서 보고한다.**
  - 호스트 스레드에서 도는 일은 중첩 `ProgressScope`로 들어온다. `Engine::Initialize`·`ModuleLoader::StartPhase` 같은 라이브러리 코드가 원래 여는 구간이 그대로 현재 단계를 채운다(8.1절).
  - 다른 스레드에서 도는 일(셰이더 job, 에셋 색인 worker)은 `StartupProgress::MakeStepCounter(total)`로 보고한다. 현재 단계 구간의 구간 계수(ProgressReporting 6.4절 `scope.MakeCounter`)이고 아무 스레드에서 `Add`한다.
  - 시작 작업을 부모로 하는 **하위 작업은 쓰지 않는다.** ProgressReporting 5.5절 3의 하위 작업 합성은 단계 구간 밖의 별도 항이어서(자식이 붙으면 비율이 내려가 멈추고, 끝난 자식은 계속 1로 센다) 단계 가중치와 8.2절 보정이 뜻을 잃는다. 시작 중 다른 최상위 작업은 스플래시에 보이지 않는다.
- 소스 poll(`StartupSplashSource` 역할, 스플래시 스레드):
  1. 자기 allocator와 cursor로 `Snapshot`을 당긴다.
  2. **비율** = 시작 작업의 자기 진행 `selfFraction`(ProgressReporting 7.2절 — 하위 작업을 섞지 않은 `S`)의 지금까지 최댓값이다(소스가 단조를 지킨다). 중계의 `D`는 하위 작업 합성을 포함하므로 쓰지 않는다 — 시작 작업에 누가 하위 작업을 붙여도 비율이 단계 밖으로 섞이지 않는다(시험 5). 시작 작업이 끝났거나 스냅샷에 없거나 hub가 닫혔으면 끝남·1.
  3. **문구** = 시작 작업의 한 줄 문구— 가장 안쪽의 비어 있지 않은 구간 문구 → 작업 문구 → 기본 문구 "Loading…"(ProgressReporting 6.2절의 사슬과 달리 제목 "Starting <앱>"은 쓰지 않는다 — 앱 이름은 제목 칸에 이미 있다). 시작 작업 보기의 구간 계수 총량 `stepTotal`(ProgressReporting 6.4절)이 0보다 크고 남은 수 `stepTotal − stepDone`이 1 이상이면 문구 뒤에 남은 수를 붙인다: `SplashScreen.RemainingCount` "{Message} ({Remaining})"(UE `FShaderCompilingManager`의 "Compiling Shaders ({0})" — 남은 job 수, 개정 11). Remaining은 정수 인자라 문맥 언어로 자리 구분한다. 다 끝났으면(남은 수 0) 붙이지 않는다. 기본 문구에도 붙인다(구간 문구 없이 계수만 있을 때 — 지금 시작 단계는 모두 문구가 있어 방어용이다). 계수를 놓으면 같은 단계에서도 붙이지 않는다.
  4. 문구는 소스를 만들 때 받은 `TextContextSnapshot`으로 `ResolveText`한다(원문 언어면 `TextContextSnapshot::Source()`, 무효 문맥은 InvalidArgument). 한 줄 최대 `kMaxSplashLineBytes`(512 B, UTF-8 경계에서 자름). 남은 수는 구간 계수가 있을 때 소스가 붙인다(3) — 계수를 쓰는 코드는 문구에 수를 넣지 않는다.
- 소스는 비율·끝남·문구만 넘기고, 퍼센트 prefix와 99% 막기는 모델(`SplashModel`, SP1)이 한다.
- 진행 문구 칸은 `"<percent>%  <문구>"`다. percent는 `floor(D × 100)`이고 시작 작업이 끝나기 전에는 99로 막는다(다 된 것처럼 보이고 멈추는 일을 막는다). UE의 도는 점은 두지 않는다(막대가 움직임을 보인다).

### 7.2a 호스트별 단계와 문구(개정 10)

UE 에디터 스플래시처럼 `"<percent>%  <가장 안쪽 문구>"`로 지금 하는 일을 보인다(UE `FFeedbackContextEditor::ProgressReported` — `"{0} - {1}"`, 가장 안쪽의 비어 있지 않은 SlowTask 문구). 문구는 단계 문구(8.1절) 안쪽의 구간이 채운다.

| 호스트 | 단계 | 단계 안 세부 문구 |
|---|---|---|
| Sandbox | HostServices → Engine → (창 렌더면 Shaders) → FirstFrame | 셰이더 준비 동안 "Loading shaders (N)"(N = 남은 준비 job — 단계 계수, 개정 11), `StartPhase` 모듈마다 "Starting module X"(Engine `ModuleStartProgress`), 엔진 초기화 "Starting engine modules"·"Creating engine subsystems"·"Finishing engine startup" |
| Strata | HostServices → Content → Shaders → FirstFrame | 이름으로 싣는 모듈마다 "Loading module X"(`StartupModuleLoads` — 그래픽 backend·셸·런타임·기능 모듈), 셰이더 준비 동안 "Loading shaders (N)"(Sandbox와 같은 단계 계수, 개정 12) |

- **Strata 경계(개정 12).** HostServices = 시작 화면 직후부터 그래픽 backend 고르기·등록과 `StandaloneShaderHost` 시작(엔진 모듈 묶음 — 셰이더 타입 등록만 하고 컴파일하지 않는다)까지, Content = 이름으로 모듈 싣기(`StartupModuleLoads` 구간은 Content 단계 하나를 다 쓰고 끝날 때 단계를 채운다 — 셸 시작까지 Content에 넣으면 셸이 도는 동안 막대가 Content 끝에 멈춘다)와 셰이더 고정, Shaders = 셸이 장치를 만들고 렌더 lane 시작 작업(장치 셰이더 집합 열기 — Development 공급자가 캐시에 없는 job을 컴파일한다)이 끝날 때까지, FirstFrame = 그 뒤 주 창·기본 화면 만들기(셸이 여는 구간 문구가 보인다)부터 숨긴 주 창의 첫 그리기까지.
- **Strata 셰이더 단계 연결(개정 12).** 개정 10까지는 Shaders 단계가 셰이더 타입 등록만 덮고(실측 0.006 s) 실제 컴파일은 FirstFrame 안 lane 시작에 있어, 셰이더를 컴파일하는 동안 막대가 FirstFrame 첫머리(5–7%)에 문구 없이 멈췄다(실측 FirstFrame 83.6 s). 셸이 단계를 넘기도록 `EditorShellArgs::enterStartupStage(splash, ShellStartupStage)`(선택, `splash`가 있을 때만 부름)를 둔다: RunShell이 장치를 만들기 직전에 `Shaders`, lane 시작 작업을 기다린 `Flush` 뒤(성공·실패 모두)에 `FirstFrame`을 부른다. 호스트는 `Shaders`에서 단계에 들어가 단계 계수를 만들고 `StandaloneShaderHost::SetPreparationProgress`로 준비 진행을 계수에 잇는다(Sandbox `StartupShaderStep`과 같다). `FirstFrame`에서 받는 곳을 떼고 "Startup shader preparation reported N of M"을 Info로 남긴 뒤 FirstFrame에 들어간다. 셸이 `Shaders`까지 가지 못하고 끝나면 단계를 넘기지 않는다(시작 진행은 Abandoned). 받는 곳은 셰이더 호스트를 만든 범위가 끝날 때도 뗀다. 첫 그리기 뒤 넘기기 판정 `canHideSplash`의 첫 호출이 `MarkReady()`로 단계 시간을 닫는다(8.2절 — 비율은 그대로, 막대는 `Finish` 때 끝까지 간다). 넘기기 콜백(`hideSplash`)이 `Finish()` 뒤 `Hide()`한다(9.4절 4). 셸까지 가지 못하고 끝나면 `Finish(Abandoned)`. 넘기기 콜백은 성공·실패를 받지 않으므로 `MarkReady` 뒤의 넘기기는 Succeeded다(첫 그리기까지 갔다 — 보정 값이 유효하다), 그 전의 넘기기는 Abandoned다.
- **보정 프로필**(8.2절). Strata는 프로젝트가 있으면 `{ProjectDir}/Saved/Startup/StartupProfile.json`, 없으면 엔진 `Saved` 아래, 대상 이름 `RocksStrata`.
- **`StartupModuleLoads`**(SplashScreen 공개). `ModuleLoader::Load(이름)`으로 모듈을 하나씩 싣는 호스트가 현재 단계 안에 모듈 수만큼의 구간을 열고 `Loading(name)`마다 한 칸 들어간다. 문구는 "Loading module {Module}"(`SplashScreen.LoadingModule`), 모듈 이름은 176 B에서 code point 경계로 자른다(Engine `ModuleStartProgress`와 같은 한도). 보고가 꺼져 있으면(바인딩 없음) 문구를 만들지 않는다. 호스트 스레드에서만 쓰고, 다음 `Enter` 전에 소멸해야 한다(구간 LIFO).
- 다른 스레드의 일(셰이더 job)은 단계 계수로 비율과 남은 수를 보인다(7.2절 3 — 개정 11).

### 7.3 막대

- **보간.** 보이는 막대 값 `B`는 `D`를 따라간다: `B ← B + (D − B)·(1 − e^(−Δt/τ))`, `τ = kSplashBarEaseSeconds`(0.15 s). `D`가 뒤로 가지 않으므로(중계 보장) `B`도 뒤로 가지 않는다. `Δt`는 주입 시계다.
- 따라가는 중에는 `kSplashAnimationInterval`(1/60 s)로 깨어나고, `|D − B|`가 `kSplashBarSettleEpsilon`(0.001) 안이면 `B = D`로 맞추고 다시 0.1 s 간격으로 돌아간다.
- **불확정.** 첫 비율이 보고되기 전(`D`가 아직 0 — 바깥 구간을 열었어도 첫 단계 안쪽 보고가 없으면 0이다)에는 막대에 폭 20%의 조각이 `kSplashMarqueePeriod`(1.2 s)마다 왼쪽→오른쪽으로 지나간다. 소스가 없을 때도 같다. `D`가 처음 0보다 커지면 그 자리부터 보간한다.
- **작업 표시줄(Windows, Strata만).** `ITaskbarList3::SetProgressValue(hwnd, B×1000, 1000)`, 불확정은 `TBPF_INDETERMINATE`, Hide 때 `TBPF_NOPROGRESS`. 작업 표시줄 단추가 생긴 뒤(등록 메시지 `TaskbarButtonCreated`를 받은 뒤)에만 부르고, 그 전 값은 들고 있다가 메시지가 오면 적용한다. 게임 스플래시는 작업 표시줄에 없으므로(9.2절) 하지 않는다. macOS Dock 진행은 후속(17절).
