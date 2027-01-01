# 시작 화면(스플래시) — 9. 스레드와 수명

[목차](README.ko.md)

## 9. 스레드와 수명

### 9.1 호출 계약

| 호출 | 스레드 |
|---|---|
| `Show`·`Hide`·`Suspend`·`Resume`·`State`·소멸 | 호스트 본문 스레드 하나(Show를 부른 스레드) |
| `SetText` | 아무 스레드(작은 잠금 + 갱신 알림) |
| `SplashStatusSource::poll`·`release` | 스플래시 스레드(Windows)·메인 스레드(macOS). 소스는 다른 스레드와 함께 불려도 안전해야 한다 |
| 대화상자 hook(9.5절) | 아무 스레드, 잠금 없음 |

### 9.2 Windows

- **Show는 기다리지 않는다**(UE `WPS` 780–787행과 같다). 호스트 스레드에서는 설명 검사·복사와 이미지 찾기(파일 존재 확인뿐 — `ImageNotFound`는 여기서 바로 돌려준다)만 하고, `platform::Thread`(`ThreadOptions` — 이름 `"Splash"`, 스택 `kSplashThreadStackBytes` 256 KiB)를 띄운 뒤 돌아온다. 디코딩·배율 맞춤이 시작 경로에 들어가지 않는다(요구 4).
- 스플래시 스레드: `SetThreadDpiAwarenessContext(PER_MONITOR_AWARE_V2)` → `CoInitializeEx(APARTMENTTHREADED)` → 이미지 디코딩·배율 맞춤 → 글꼴 → `CreateWindowExW(WS_POPUP)`(게임 `WS_EX_TOOLWINDOW`, Strata `WS_EX_APPWINDOW` + 창 제목 = Title 칸) → DWM 둥근 모서리 → 생성 완료 이벤트 → 루프. 실패하면 스플래시 스레드가 `LogSplash` Warning(사유·원본 OS 오류·실패한 호출 이름)을 남기고 상태를 `Failed`로 한 뒤 끝난다. 시작은 계속된다.
- **DPI는 스레드 단위다.** 스레드 DPI 문맥은 그 스레드가 만든 창에만 적용되므로, 프로세스의 DPI 모드와 무관하게 스플래시가 선명하고 주 창 동작을 바꾸지 않는다. 프로세스 per-monitor v2와 `Window`의 `WM_DPICHANGED` 처리는 PlatformWindow의 별도 작업이다(18절).
- 루프는 `MsgWaitForMultipleObjectsEx(0개, 제한 시간 = 다음 갱신까지, QS_ALLINPUT, MWMO_INPUTAVAILABLE)` → 메시지 처리 → 시각이 되면 `poll`·모델 갱신·바뀐 영역 무효화다. UE의 1/60 s 고정 Sleep을 쓰지 않는다.
- **끌어서 옮기기(개정 10).** 모든 스플래시 창은 끌어서 옮길 수 있다(`WM_NCHITTEST` → `HTCAPTION`). UE는 에디터만 옮기지만(`WITH_EDITOR`), Rocks는 사용자 요구로 게임·엔진 프로그램도 옮긴다 — 최소 표시 시간과 긴 시작 동안 다른 창을 가리면 치울 수 있어야 한다(SPD17).
  - 끄는 동안 스플래시 스레드는 OS의 모달 이동 루프(`DefWindowProc` 안) 에 머문다. 그래서 루프 한 바퀴(대기 문자·소스 당기기·모델·그리기)를 presenter가 부를 수 있는 **step 콜백**으로 떼어 두고, `WM_ENTERSIZEMOVE`에서 `SetTimer(kSplashMoveTickInterval` 16 ms — 실제 간격은 시스템 타이머 해상도 때문에 약 16–31 ms)`, `WM_TIMER`마다 step, `WM_EXITSIZEMOVE`에서 `KillTimer`한다. 끄는 중에도 문구·막대가 갱신된다.
  - step이 닫기(Hide)나 숨기기(Suspend) 요청을 보면 `ReleaseCapture()`로 이동 루프를 끝낸다(OS가 capture를 잃으면 이동을 멈춘다). 그래서 사용자가 버튼을 누르고 있어도 `Hide`의 join은 약 두 tick(≈32 ms) 안에 풀린다 — 끄는 동안 호스트가 막히지 않는다. 이동 중의 step은 숨기기 요청을 창에 반영하지 않는다(요청을 보면 이동만 끝내고, 숨기기는 바깥 루프가 한다 — 이동 루프 안에서 창을 숨기지 않는다).
  - 제목 영역을 누른 뒤 마우스를 움직이지 않으면 `DefWindowProc`가 끌기 판정으로 약 0.5 s 스레드를 붙잡는다(`WM_ENTERSIZEMOVE` 전이라 tick이 없다). `WM_NCLBUTTONDOWN`이 `HTCAPTION`이면 현재 커서 자리로 `WM_MOUSEMOVE`를 미리 보내(`PostMessage`) 판정을 바로 끝낸다(SDL과 같은 방법) — 누르자마자 이동 루프에 들어가 tick이 돈다.
  - 다른 배율의 모니터로 옮기면 `WM_DPICHANGED`가 오지만 크기를 바꾸지 않는다(창을 만들 때의 배율 그대로 — 이미지·글꼴을 다시 만들지 않는다. UE도 다시 맞추지 않는다). 시작 화면은 몇 초 보이는 창이라 다시 맞추는 비용(재디코딩·DIB·글꼴)에 비해 얻는 것이 적다.
  - 클릭하면 스플래시 창이 활성 창이 된다(OS 기본). 주 창 넘기기(9.4절)는 `ShowAndActivate`로 주 창을 앞으로 가져오므로 달라지지 않는다.
- `Hide`: 생성 완료 이벤트를 기다리고(창이 생기기 전 Hide의 교착 방지 — UE와 같다), 창이 있으면 `WM_CLOSE`를 보낸 뒤 스레드를 join하고 소스의 `release`를 부른다. 창·DIB·글꼴은 스플래시 스레드가 지운다. 멱등이다.
- `Suspend`·`Resume`: 창을 숨기고 다시 보인다(`SW_HIDE`·`SW_SHOWNA` 메시지). 갱신은 계속한다.
- **시험 seam.** presenter(창·디코딩·그리기)는 인터페이스 뒤에 있고, 시험은 시험 접근 헤더(TestAccess 규칙)로 가짜 presenter를 넣는다. 가짜 presenter는 생성 gate·그리기 기록을 가져 14절 시험 8이 OS 창 없이 돈다.

### 9.3 macOS

- 창 프로그램은 `mainThreadHost = RunMainThreadHost`로 돌아(Launch, MacPlatform 3절) 프로세스 메인 스레드가 Cocoa 이벤트 루프를 돈다. 스플래시는 그 메인 스레드에서 산다.
- `Show`·`Hide`는 `platform::RunOnMainThread`(PlatformWindow, 동기 — MacPlatform 3절)로 창을 만들고 닫는다(맨 `dispatch_sync`를 쓰지 않는다 — 메인 스레드가 닫힌 뒤의 Fatal 규칙을 받기 위해). 그래서 macOS의 Show는 창 생성(디코딩 포함)을 기다린다. 메인 스레드는 이벤트 루프뿐이라 짧다.
- 창은 테두리 없는 `NSWindow`다(`NSPanel`은 기본 `hidesOnDeactivate`라 다른 앱으로 옮기면 사라진다 — UE도 `NSWindow`, `MPS` 290행). 그림자, 주 화면 가운데, `backingScaleFactor`로 이미지를 고른다.
- 갱신은 메인 run loop의 `NSTimer`(0.1 s, 보간 중 1/60 s)를 `NSRunLoopCommonModes`에 건 것이다(이벤트 추적 모드에서도 돈다). 타이머가 `poll`을 부른다.
- **잠금 규칙.** 메인 스레드의 `poll`은 hub 잠금과 스플래시 잠금을 짧게 잡는다. 그러므로 어떤 스레드도 이 두 잠금을 쥔 채 `RunOnMainThread`를 부르지 않는다(Show·Hide는 잠금 없이 부르고, ProgressHub는 `RunOnMainThread`를 부르지 않는다).
- 호스트가 메인 스레드에서 본문을 돌리면(mainThreadHost 없음) 메인 스레드가 막혀 스플래시가 갱신되지 않으므로 띄우지 않는다(4절 `NoMainThreadHost`). UE는 펌프 호출에 기댄다(1.5절).

### 9.4 주 창으로 넘기기

1. 호스트는 주 창을 숨긴 채 만들고(`WindowDesc::visible = false`) 첫 프레임을 렌더한다.
2. 주 창을 보이고 **보인 뒤 한 프레임을 더 present한다**(숨긴 창에 그린 present가 보이는 순간 화면에 남는다는 보장이 flip model·DWM에 없다).
3. 주 창을 앞으로 가져온다(2·3은 `platform::Window::ShowAndActivate` 하나 — 개정 2에서 PlatformWindow에 더함, Windows는 `ShowWindow` + `SetForegroundWindow`). 같은 프로세스의 스플래시가 전경이면 허용된다. 사용자가 시작 중에 다른 앱으로 옮겼으면 실패하는데, 이때는 강제하지 않는다(OS가 작업 표시줄 단추를 깜빡인다).
4. `StartupProgress::Finish()` → `SplashScreen::Hide()`. 첫 프레임을 낸 프레임 끝(1 뒤)에 `MarkReady()`를 불러 최소 표시 대기를 단계 시간에서 뺀다(SP5, 8.2절). 넘기기 전에 엔진이 끝나면(시작 중 창 닫기·짧은 `--frames`·실패) 호스트가 `Finish(Abandoned·Failed)`로 닫는다(단계 시간 로그·SP5 프로필 없음).
- Sandbox는 첫 화면의 준비와 최소 표시 시간으로 정한다(개정 13): 아래 준비가 끝났고 `CanHide()`가 참인 첫 프레임 끝에 `ShowAndActivate`, 그다음 프레임 끝에 Hide(호스트 루프 다리의 `EndFrame` — 9.7절). `MarkReady()`도 준비가 끝난 프레임에 부른다(8.2절 — 내용을 읽고 처음 그리는 일은 시작 일이다).
  - **준비.** 읽는 것이 없는 프레임이 `render::MaxFrameSlots`보다 많이 이어졌다. 읽는 것이 없다는 것은 셋이 모두 참이라는 뜻이다: 컴포넌트가 기다리는 에셋이 없고 지형의 Polyte 묶음이 정해졌다(`ComponentAssetsReady`), 장면과 렌더 캐시가 읽는 것이 없다(`ScreenHost::LoadFreeFrames`), UI가 읽는 에셋 브러시가 없다(`UiAssetBrushes::Update`가 거짓). 텍스처의 큰 mip은 기다리지 않는다(움직이는 장면에서는 끝나지 않는다). 슬롯을 다시 쓰는 프레임은 그 슬롯의 앞 프레임이 끝나기를 기다리므로, 이 수를 넘으면 이어진 첫 프레임은 기록과 GPU 실행이 모두 끝났다. 그 프레임이 처음 만드는 파이프라인의 멈춤도 이때는 지나갔다. 빈 월드도 같은 규칙으로 바로 넘어간다. 렌더 경로가 없는 창은 엔진 프레임 하나면 된다.
  - **상한.** 첫 프레임을 낸 뒤 10초(`MaxFirstContentWaitSeconds`)가 지나도 준비되지 않으면 Warning을 한 번 남기고 넘긴다(판정은 `FirstScreenGate`, 시험 8d). 읽지 못하는 에셋 하나가 창을 영영 숨기지 않게 한다.
  - **까닭.** 개정 12까지는 첫 프레임만 보고 넘겼다. 그 프레임에는 장면과 에셋 브러시가 아직 없어, 단추의 바탕만 보인 채 첫 내용 프레임이 파이프라인을 만드는 동안(공중 항모 데모 로그에서 0.3–2.4초) 화면이 멈췄다. UE는 맵과 그 하드 참조를 다 읽은 뒤에 로딩 화면을 닫는다.
- 주 창을 먼저 보이므로 UE의 guard 창(1.4절)이 필요 없고 빈 화면 틈도 없다. 시작 중 Fatal이나 정상 종료 요청으로 주 창 없이 끝나면 `SplashScreen` 소멸이 Hide한다.

### 9.5 대화상자

- `PlatformBase`에 `platform::SetSystemDialogHook(SystemDialogHook)`·`platform::ClearSystemDialogHook(SystemDialogHook)`·`platform::NotifySystemDialogOpening()`을 둔다(`Platform/SystemDialog.h`). hook은 원자 함수 포인터 **하나**다. 다른 hook이 걸려 있으면 `SetSystemDialogHook`은 false다(PlatformBase는 `Result`를 쓰지 않는다 — 같은 hook은 true). `Clear`는 자기 hook일 때만 뗀다. 지금 쓰는 곳은 스플래시뿐이고 둘째 사용자가 생기면 목록으로 바꾼다.
- OS 모달 대화상자를 띄우는 코드(앞으로 생길 Fatal·assert 대화상자, 메시지 상자 감싸개)는 띄우기 직전에 `NotifySystemDialogOpening()`을 부른다. 스플래시는 Show 때 hook을 걸고 Hide 때 푼다.
  - Windows: hook은 창을 숨기는 메시지를 `PostMessage`한다(잠금 없음, 크래시 경로에서도 부를 수 있다).
  - macOS: hook은 원자 표시만 세운다. 크래시 경로에서 AppKit을 만지지 않는다. 다음 타이머가 표시를 보고 창을 숨긴다.
  - 대화상자 뒤 다시 보이지 않는다(대개 종료 경로다).
- 호스트가 띄우는 일반 모달 UI(Strata 자동 저장 복구 등)는 `Suspend`·`Resume`으로 감싼다(UE `UEM` 371–378행과 같은 자리).
- 스플래시 창은 맨 위(`TOPMOST`)로 두지 않는다(UE와 같다 — 사용자가 다른 창으로 옮길 수 있다).

### 9.6 크래시·종료

- 스플래시 스레드는 `platform::Thread`로 만드므로 다른 스레드와 같이 크래시 보고 대상이다(CrashHandlingAndLaunch 8.6절 `RunWithCrashGuard`). 스플래시는 종료 콜백을 걸지 않는다(OS가 창을 치운다).
- `RequestExitWithoutStaticTeardown` 경로는 Hide 없이 끝나도 된다.

### 9.7 최소 표시 시간(개정 4)

- 시작이 빨리 끝나도 스플래시는 `ui.splash.min_seconds`(기본 2초, 10.1절) 동안은 보인다(사용자 요구 — 깜빡이듯 사라지지 않게). UE 로딩 화면의 `FLoadingScreenAttributes::MinimumLoadingScreenDisplayTime`(`Runtime/MoviePlayer/Public/MoviePlayer.h` 150행)과 같은 뜻이다.
- 시간은 스플래시 창이 실제로 뜬 순간(상태가 `Shown`이 된 때, 스플래시 시계)부터 잰다. 창을 만들지 못했으면(`Failed`) 기다리지 않는다.
- `SplashScreen::CanHide()`가 최소 시간이 지났는지 알려 준다(`Shown`이고 경과 ≥ 최소, 또는 `Failed`·`Hidden`이면 참, `Starting`이면 거짓). `Hide()`는 지금처럼 바로 닫는다 — 오류·종료 경로가 막히면 안 되기 때문이다. 최소 시간을 지키는 것은 넘기기를 하는 호스트다.
- 9.4절 넘기기는 "첫 프레임을 낸 뒤이고 `CanHide()`가 참일 때" 주 창을 보이고, 그다음 프레임 끝에 Hide한다. 그동안 호스트는 자지 않고 엔진 프레임을 계속 돈다(주 창은 숨긴 채) — UE 로딩 화면도 최소 시간 동안 엔진을 계속 돈다. 기다리며 재우면 시작 뒤의 일(에셋 요청·셰이더 준비)이 멈춘다.
- 진행 막대(SP2)는 최소 시간과 무관하게 실제 진행을 보인다. 시작이 끝났으면 100%로 남는다.
