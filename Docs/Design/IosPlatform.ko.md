# iOS 실행 기반 — 빌드·앱 진입·창·수명·터치·Metal·앱 번들

개정 1 (2026-12-06, 첫 설계). [macOS 실행 기반](MacPlatform.ko.md)과 [Android 실행 기반](AndroidPlatform.ko.md)을 바탕으로 한다. 입력 모델은 [터치 입력](TouchInput.ko.md) 3절을 그대로 쓰고, 이 문서가 iOS backend(4.3절 자리)를 정한다.

- 사용자 요청(2026-12-06): 맥 지원처럼 iOS도 지원한다. PlatformLayer "모바일 플랫폼"의 "iOS 보류" 결정을 이 문서로 푼다.
- 작업 기기: Apple silicon Mac, Xcode 27.2(iOS SDK 27.2, iOS Simulator 27.2 런타임). 이 Mac에서 빌드·시뮬레이터 실행까지 모두 확인한다. 실기기 실행은 사용자의 개발 팀 서명이 필요하므로 서명 경로까지만 만들고 기기 확인은 사용자 몫으로 남긴다(9절).
- 구현 브랜치는 `feature/ios`(`feature/mac-metal`에서 갈라짐)다.

## 1. 목적과 범위

지금 iOS는 아무것도 없다. 빌드 대상(`NativePlatform`)에 iOS가 없고, `Base/Compiler.h`는 iOS 대상을 거부하며, 형식 정의 `METAL_IOS`는 자리(placeholder)만 있다.

범위:
- Rocks.Build iOS 대상: 기기(`iphoneos`)와 시뮬레이터(`iphonesimulator`) 두 SDK, `ROCKS_PLATFORM_IOS`, 정책 검사, 외부 라이브러리 정의.
- PlatformBase iOS backend: 경로, 시스템 로그, 지원하지 않는 기능(자식 프로세스·디렉터리 감시)의 Unsupported.
- 시험 실행: Foundation·Engine 시험 실행 파일을 시뮬레이터에서 돌린다.
- Launch·PlatformWindow: UIKit 메인 스레드와 게임 스레드, UIScene 수명, 전체 화면 창 하나, 백그라운드 GPU gate.
- 입력: 멀티터치, 하드웨어 키보드, 게임패드(GameController — macOS와 공유).
- MetalGraphics: macOS 코드를 Apple 공용으로 옮기고 iOS layer 연결을 더한다.
- 셰이더: `METAL_IOS`(기기)·`METAL_IOS_SIM`(시뮬레이터) 형식, `IOS`·`IOSSimulator` 대상 프로필, 호스트(Mac)에서 쿠킹한 엔진 셰이더 라이브러리를 앱 번들에 넣는다.
- 오디오(miniaudio Core Audio + AVAudioSession)와 HTTP(libcurl + Mbed TLS — macOS와 같다).
- 앱 번들: `.app` 만들기, `Info.plist`, 서명, 시뮬레이터 설치·실행, 기기 설치 명령.
- Sandbox·UiDemo를 시뮬레이터에서 실행한다.

범위 밖:
- App Store 배포(IPA·업로드·아이콘 자산 카탈로그·실행 화면 storyboard)
- 다중 scene·iPad 다중 창·Stage Manager 창 크기(앱은 전체 화면 scene 하나)
- IME 조합·화면 키보드(PW3 — `UITextInput`)
- safe area를 UI 배치에 반영하는 일(값 노출만 후속 — 11절)
- iPad 포인터(마우스·트랙패드)·Apple Pencil·센서
- ProMotion 프레임 페이싱(`CADisplayLink` 기반 페이싱은 후속)
- 기기에서 도는 시험 실행기(앱 안에 시험을 싣는 runner — 후속)

## 2. UE 5.8 기준

UE 5.8 원본은 `C:\github\UnrealEngine\Engine\Source` 기준이다. 이 Mac에는 UE 클론이 없어 줄 번호는 적지 않았다. 구현 단계마다 Windows PC의 클론에서 해당 파일을 대조해 줄 번호를 채운다(12절 확인 항목 U1).

| 항목 | UE 5.8 | 내용 |
|---|---|---|
| 진입 | `Runtime/Launch/Private/IOS/LaunchIOS.cpp` | `main`이 `UIApplicationMain`을 부르고 `IOSAppDelegate`가 앱을 맡는다. 엔진 `FAppEntry::Init`·`Tick`은 게임 스레드에서 돈다 |
| 스레드 | `Runtime/ApplicationCore/Private/IOS/IOSAppDelegate.cpp` | 메인 스레드는 UIKit run loop, 엔진은 delegate가 띄운 별도 스레드(`MainAppThread`)에서 돈다. macOS `MAC_SEPARATE_GAME_THREAD`와 같은 배치다 |
| view | `Runtime/ApplicationCore/Private/IOS/IOSView.cpp` | `FIOSView : UIView`, `layerClass`가 `CAMetalLayer`다. 터치를 받아 입력 큐에 넣는다 |
| 입력 | `Runtime/ApplicationCore/Private/IOS/IOSInputInterface.cpp` | 터치 큐, `GCController` 패드, 하드웨어 키보드 |
| 수명 | `IOSAppDelegate.cpp` | resign/become active, enter background/foreground, memory warning, will terminate를 `FCoreDelegates`로 알린다. 백그라운드에서는 렌더를 멈춘다 |
| 파일 | `Runtime/Core/Private/IOS/IOSPlatformFile.cpp` | 읽기는 앱 번들, 쓰기는 앱 컨테이너(`Documents`·`Library`) |
| Metal | `Runtime/Apple/MetalRHI/` | macOS·iOS 공용 코드 한 벌, 플랫폼 차이는 기능 조회와 작은 분기다 |
| 빌드 | `Programs/UnrealBuildTool/Platform/IOS/IOSToolChain.cs`, `UEDeployIOS.cs` | iOS SDK·배포 대상, `.app` 조립·`Info.plist` 생성·서명 |
| 셰이더 | `Developer/Apple/MetalShaderFormat/` | iOS 형식은 MSL을 `-sdk iphoneos`로 metallib로 만든다. 시뮬레이터용 별도 형식 여부는 U1에서 확인한다 |

## 3. 빌드 (Rocks.Build)

### 3.1 대상

- `NativePlatform`에 `IOS`를 더한다. 호스트는 macOS만이다(Windows 호스트 iOS 빌드는 거부 — 교차 빌드 정책).
- SDK 변형은 빌드 선택 `IosSdk { Device, Simulator }`다. CLI `--ios-sdk device|simulator`, msbuild `-p:IosSdk=simulator`. 기본은 Simulator다(이 Mac에서 실행할 수 있는 쪽 — ND2).
  - 기기: triple `arm64-apple-ios17.0`, `-isysroot $(xcrun --sdk iphoneos --show-sdk-path)`.
  - 시뮬레이터: triple `arm64-apple-ios17.0-simulator`, `-isysroot $(xcrun --sdk iphonesimulator --show-sdk-path)`.
  - 아키텍처는 arm64만이다. x86_64 시뮬레이터(Intel Mac)는 받지 않는다.
- 최소 배포 대상은 iOS 17.0이다(ND1). `Build/Toolchain.json`에 `ios.deploymentTarget`으로 둔다.
- 출력 디렉터리는 SDK마다 다르다(`IOS`·`IOSSimulator`). object·증분 기록이 섞이지 않게 한다.
- 링크 형태는 Monolithic만 받는다. Modular(모듈마다 공유 라이브러리)는 앱 번들 안 framework 서명·배치가 필요해 거부한다(Android APK와 같은 결정). Asan·Coverage도 처음에는 거부하고 후속으로 둔다.
- Release는 ThinLTO 그대로다(Xcode `ld`·`libLTO`).

### 3.2 플랫폼 매크로와 정책

- `NativeConfigurations.PlatformMacro(IOS)` = `ROCKS_PLATFORM_IOS=1`. `Base/Compiler.h`는 컴파일 대상이 iOS(기기·시뮬레이터)일 때만 이 매크로를 받는다. `ROCKS_PLATFORM_MAC`은 계속 macOS 대상만이다.
- 함수 안 판별은 `rocks::IsIOS()`를 더한다. 시뮬레이터·기기를 가르는 매크로는 두지 않는다(ND3). 차이는 실행 중 장치 기능 조회로 처리한다.
- 정책 검사:
  - `target-macro`: 금지 목록은 그대로다(`TARGET_OS_*`·`__APPLE__`는 `Compiler.h`만).
  - `platform-boundary`: `IOS`를 native backend 디렉터리로 인정한다. iOS·macOS 공용 Objective-C++는 기존 `Apple` 디렉터리에 둔다.
  - `.mm`·`Frameworks`의 "Apple 대상" 검사(`InputValidation`)는 `MacOS`만이던 것을 `MacOS || IOS`로 넓힌다.
- 플랫폼 디렉터리 이름은 UE와 같이 `IOS`다(`LinkTypes.PlatformDirectory`).

### 3.3 모듈 규칙의 플랫폼 분기

지금 `NativePlatform`을 보는 규칙 파일은 27개다. iOS에서 정할 것:

| 모듈 | iOS |
|---|---|
| PlatformBase | `Private/IOS` + `Apple` + `Posix` + `Common`(4절) |
| Launch | macOS와 같다(일반 `main`) |
| PlatformWindow | `Private/IOS` + `Apple` + `Common`, framework `UIKit`·`QuartzCore`·`GameController` |
| MetalGraphics | `Private/Apple` + `Private/IOS`, framework `Metal`·`QuartzCore`·`Foundation`·`UIKit` |
| AudioMiniaudio | `CoreAudio`·`AudioToolbox`·`AVFoundation`(8절) |
| HttpRequest·LibCurl·MbedTls | macOS와 같은 `Posix` 경로 |
| VulkanGraphics·OpenGLGraphics·D3D* | iOS에서 Unsupported 디렉터리 |
| SplashScreen | Unsupported(앱 실행 화면은 `UILaunchScreen`이 맡는다) |
| Developer 모듈(셰이더 컴파일러·쿠커·TextureTools 등) | iOS 대상에 링크하지 않는다. 쓰려는 규칙은 입력 검증 오류(이미 있는 Release 제외 검사처럼 대상 제외 목록에 iOS를 더한다) |
| Sandbox·UiDemo | `DevelopmentShaderProvider`를 iOS에서 빼고 쿠킹 라이브러리로 연다(7절) |

- 외부 라이브러리(`ThirdParty.json`의 `platformDefines`)는 iOS 항목이 필요한 것만 더한다. 대부분 macOS와 같은 정의다.

## 4. PlatformBase iOS

| 기능 | iOS |
|---|---|
| thread·mutex·clock·파일·가상 메모리 | `Posix` + `Apple` hook 그대로(iOS도 Darwin이다) |
| 실행 파일 경로 | `_NSGetExecutablePath`(번들 안 실행 파일) |
| 기본 경로 | `UserData` = `$HOME/Library/Application Support`, `UserCache` = `$HOME/Library/Caches`, `Temporary` = `confstr(_CS_DARWIN_USER_TEMP_DIR)`, `Home` = `$HOME`(앱 컨테이너). 앱 번들 안 읽기 전용 자료는 실행 파일 디렉터리 기준이다 |
| 자식 프로세스 | Unsupported. iOS 기기는 `posix_spawn`을 허용하지 않는다. 시뮬레이터는 되지만 기기와 같은 계약을 둔다(ND4) |
| 동적 라이브러리 | 번들 밖 `dlopen`은 Unsupported. Monolithic이라 엔진은 쓰지 않는다 |
| 디렉터리 감시 | Unsupported(FSEvents는 macOS 전용) |
| 시스템 로그 | `os_log`(subsystem `com.rocks`, Rocks 수준 → `OS_LOG_TYPE_*`). 시뮬레이터·기기에서 stderr를 보는 사람이 없으므로 Android logcat과 같은 자리다(ND5) |
| URL 열기 | Unsupported(macOS와 같다 — UIKit `openURL`은 UiToolkit 27.10절 단계) |
| 크래시 수집 | POSIX 신호 처리기 그대로 |

- 시험의 플랫폼별 기대값(프로세스·감시 Unsupported)은 `if constexpr (IsIOS())`로 쓴다.

## 5. 앱 진입과 스레드 (Launch + PlatformWindow)

macOS 모델(MacPlatform 3절)을 그대로 쓴다. 메인 스레드는 UIKit, 엔진은 게임 스레드다.

- **진입:** 프로그램은 지금처럼 `ROCKS_IMPLEMENT_APPLICATION`의 `main`이다. 별도 진입 매크로(Android `ROCKS_ANDROID_APK`)는 필요 없다. `Configure`가 `mainThreadHost` hook을 넣는다.
- **hook 이름:** `platform::RunCocoaMainThreadHost`를 `platform::RunMainThreadHost`로 바꾼다. macOS는 Cocoa, iOS는 UIKit 호스트, 그 밖은 본문을 바로 부른다(ND6). Sandbox·UiDemo의 호출 두 곳도 바꾼다.
- **iOS 호스트 순서:**
  1. 메인 스레드에서 `UIApplicationMain(argc, argv, nil, @"RocksAppDelegate")`를 부른다.
  2. `application:didFinishLaunchingWithOptions:`가 게임 스레드(`platform::Thread`, "GameThread", 스택은 macOS 상수와 같다)를 띄워 본문을 돈다.
  3. `application:configurationForConnectingSceneSession:`이 scene delegate `RocksSceneDelegate`를 정한다. scene이 연결되면(`scene:willConnectToSession:`) 호스트의 "scene 준비" 표시를 세운다.
  4. 본문이 끝나면 게임 스레드는 "메인 스레드 닫힘"을 세우고 메인 큐에 끝 블록을 넣는다.
- **종료:** `UIApplicationMain`은 돌아오지 않는다. 그래서 hook이 돌아온 뒤에 돌던 Launch 정리(모듈 내리기·크래시 수집 떼기)를 호스트가 부를 길이 필요하다.
  - `MainThreadHostFunction`에 "본문 뒤 정리" 콜백을 더한다. macOS·그 밖은 호스트가 돌아온 뒤 Launch가 지금처럼 정리한다. iOS 호스트는 메인 스레드 끝 블록에서 그 콜백을 부른 뒤 본문 종료 코드로 `exit`한다(ND7).
  - 앱이 스스로 끝나는 것은 개발·시험 실행(`--self-test` 등)을 위해서다. 사용자가 띄운 엔진은 iOS 관례대로 스스로 끝나지 않는다(종료 요청 경로가 없다).
  - `applicationWillTerminate:`(앱 전환기에서 쓸어 올림 — 백그라운드에서 멈추기 전일 때만 온다)는 `launch::RequestTermination()` 뒤 게임 스레드를 제한 시간(`TerminationJoinTimeoutMilliseconds` = 4000, 이름 있는 상수) 안에서 join하고 정리 콜백·`exit`다. 넘으면 Error 로그 뒤 `exit`한다(OS가 약 5초 뒤 강제로 끝낸다).
- **명령줄:** `xcrun simctl launch <기기> <번들 ID> --engine --window`의 인자는 `argv`로 온다. 홈 화면에서 띄우면 인자가 없으므로 앱 기술의 기본 인자를 쓴다. Android의 `androidDefaultArguments`를 `appDefaultArguments`(Android APK·iOS 앱 공용)로 바꾼다. Release 빌드는 Android AD7처럼 명령줄을 받지 않고 기본 인자만 쓴다.
- **메인 스레드 호출·autorelease pool:** `RunOnMainThread`(GCD `dispatch_sync_f`)·프레임 pool·교착 규칙은 macOS와 같다. 공용 구현을 `PlatformWindow/Private/Apple`로 옮긴다.
- **scene 대기:** `Window::Create`는 게임 스레드에서 "scene 준비"를 기다린 뒤 창을 만든다. 제한 시간(`SceneConnectTimeoutMilliseconds` = 10000)을 넘으면 `TimedOut`을 돌려준다.

## 6. 창·수명·입력 (PlatformWindow `Private/IOS`)

### 6.1 창

`platform::Window`의 iOS 구현은 Android처럼 "앱의 그 창 하나"다.

- `Window::Create`는 한 번만 성공한다. `WindowDesc`의 크기·제목은 무시한다(전체 화면). `SetTitle`은 Unsupported다.
- 구성: `UIWindowScene` → `UIWindow` → `RocksViewController`(상태 막대 숨김, 홈 표시기 자동 숨김, 모든 방향) → 내용 view `RocksUiKitView`(`layerClass` = `CAMetalLayer`, `multipleTouchEnabled`).
- 크기는 픽셀이다: `bounds` × `contentScaleFactor`(= 화면 `nativeScale`). 회전·크기 변경(`layoutSubviews`·`viewWillTransitionToSize:`)이 크기를 갱신하고 `ConsumeResize`가 알린다.
- `NativeHandle()`: `window = UIView*`(내용 view), `instance = UIWindow*`다. 그래픽 backend는 그 view의 layer(이미 `CAMetalLayer`)를 쓴다. 창이 입력 view를 소유한다는 MacPlatform MD7과 같다.
- `DesktopSessionState`는 Unknown이다.

### 6.2 수명과 백그라운드 GPU gate

iOS는 백그라운드 앱이 GPU 명령을 제출하면 그 command buffer를 오류로 끝낸다(앱이 끝날 수 있다). 그래서 Android 창 파괴 gate(AndroidPlatform 4절, AD3)와 같은 handshake로 렌더를 멈춘 뒤 백그라운드로 보낸다.

| UIKit 신호(메인 스레드) | 처리 |
|---|---|
| `sceneWillResignActive:` | `HasFocus` false, `FocusLost`(모든 손가락 취소), 앱 수명 `Deactivated` |
| `sceneDidBecomeActive:` | `HasFocus` true, `Activated` |
| `sceneDidEnterBackground:` | `EnteredBackground`, 백그라운드 gate(아래) |
| `sceneWillEnterForeground:` | `EnteredForeground`, "창 있음" 세대 올림(`SurfaceAvailable`), `IsMinimized` false |
| `applicationDidReceiveMemoryWarning:` | `LowMemory` |
| `applicationWillTerminate:` | `WillTerminate`, 5절 종료 |

- **백그라운드 gate:**
  1. 메인 스레드가 창 큐에 surface 상실 요청을 넣는다(`ConsumeSurfaceLost`가 true를 돌려준다 — Android와 같은 `Window` 계약).
  2. 게임 스레드의 호스트가 렌더 lane에 drawable·swapchain을 놓게 하고 진행 중인 command buffer 완료를 기다린 뒤 `AcknowledgeSurfaceLost()`를 부른다.
  3. 메인 스레드는 gate를 기다린 뒤 돌아온다. 제한 시간은 `BackgroundGpuIdleTimeoutMilliseconds`(= 2000)다. OS가 `sceneDidEnterBackground:`에 주는 시간이 몇 초뿐이라 Android(4초)보다 짧게 둔다. 넘으면 Error 로그 뒤 진행한다.
  4. 백그라운드 동안 `IsMinimized`가 true라 호스트는 present를 건너뛴다(데스크톱 최소화와 같은 계약).
- 앱 수명 이벤트 전달은 PlatformLayer "앱 수명 이벤트"의 고정 크기 큐 그대로다. `EnteredBackground`는 gate보다 먼저 넣고, 호스트는 그 이벤트를 전한 뒤에 `AcknowledgeSurfaceLost()`를 부른다. 답한 뒤에는 OS가 앱을 얼릴 수 있다. 뒤로 간 동안 게임 루프와 소리가 멈춘다([오디오 3.62절](AudioSystem/03-Design/03.62-Au9eAppLifecycle.ko.md)).

### 6.3 터치

[터치 입력](TouchInput.ko.md) 3절 모델(손가락 번호·프레임 상태)에 다음 변환을 둔다. Android 4.2절 변환과 같은 모양이다.

- `touchesBegan:` → 각 `UITouch`에 `TouchIndexAllocator`가 번호를 배정해 `TouchBegan`. 키는 `UITouch*` 포인터다(손가락이 떨어질 때까지 같은 객체다).
- `touchesMoved:` → `TouchMoved`, `touchesEnded:` → `TouchEnded`, `touchesCancelled:` → 그 손가락들의 취소 끝.
- 위치: `locationInView:` × `contentScaleFactor`(UIKit은 이미 좌상단 원점) → client 픽셀.
- 압력: `traitCollection.forceTouchCapability == UIForceTouchCapabilityAvailable`이면 `force / maximumPossibleForce`를 0–1로 자른 값과 `hasForce`, 아니면 압력 없음 표지(가짜 값을 만들지 않는다).
- 번호 배정기의 프레임 경계는 `PumpEvents`다.
- UIKit 신호 → 이벤트 변환은 Cocoa·UIKit 없이 도는 순수 함수로 `Private/Common`에 두고 EngineTests에서 모든 플랫폼에서 시험한다.

### 6.4 하드웨어 키보드

- `pressesBegan:`·`pressesEnded:`·`pressesCancelled:`의 `UIKey.keyCode`(HID usage)를 `input::Key`로 바꾸는 표를 둔다(물리 위치 의미 — Windows 스캔코드·macOS `kVK_*` 표와 같다). 순수 함수로 `Common`에 두고 시험한다.
- modifier는 `UIKey.modifierFlags`의 차이로 down·up을 정한다. Command는 macOS처럼 UI 명령에서 Ctrl로도 부른다(MacPlatform 5.2절 "주 명령 modifier").
- 문자: Command·Control 조합이 아닌 `UIKey.characters`를 `Text` 이벤트로 넣는다. 화면 키보드·IME 조합은 PW3이다.
- 시뮬레이터에서는 Mac 키보드가 하드웨어 키보드로 온다(입력 확인 경로).

### 6.5 게임패드

`Private/Mac/MacGamepad.mm`을 `Private/Apple/AppleGamepad.mm`으로 옮겨 macOS·iOS가 함께 쓴다. GameController framework는 두 OS에 같다. 계약(슬롯 0–3, `extendedGamepad`만)은 MacPlatform 5.4절 그대로다.

## 7. Metal과 셰이더

### 7.1 MetalGraphics 나누기

- 장치·자원·프레임·업로드·픽셀 형식은 AppKit을 쓰지 않으므로 `Private/Apple`에 둔다(구현됨).
- layer 연결만 플랫폼 파일이다. `Private/Apple/MetalLayerHost.h`가 `AcquireViewLayer`·`ViewContentsScale`·`ConfigurePlatformLayer`를 선언하고, `Private/Mac/MetalLayerMac.mm`(`NSView`에 `CAMetalLayer`를 만들어 붙이고 `displaySyncEnabled`를 정함)과 `Private/IOS/MetalLayerIOS.mm`(`layerClass`가 `CAMetalLayer`인 `UIView`의 layer를 쓰고 `contentScaleFactor`를 읽음)이 정의한다.
- iOS 기기와 시뮬레이터의 차이(R1 — 시뮬레이터 장치 조회로 확인함, 2026-12):
  - BC 압축 텍스처는 iOS에서 기대하지 않는다(`supportsBCTextureCompression`). iOS 프로필은 ASTC다(7.3절). 쿠킹 보장 표는 PixelFormat 7절의 Metal·iOS 열이다.
  - `D24Unorm_S8Uint`·`X24_Stencil8`은 iOS에 없다(Mac 전용 API). iOS에서는 형식 대응이 Invalid이고 능력이 없다.
  - 시뮬레이터 GPU는 `MTLGPUFamilyApple2`·`Common1`까지만 알린다(호스트 Apple silicon GPU 위의 번역 층). 그래서 최소 계열 확인은 기기 Apple7(ND8), 시뮬레이터 Apple2다. 장치 생성이 `platform::RunsInSimulator()`로 고른다(ND3).
  - cube array는 Apple4부터다. `features.textureCubeArray`를 장치 조회(`Apple4` 또는 `Mac2`)로 채운다. 시뮬레이터는 없다.
  - 시뮬레이터는 버퍼 위 linear texture(typed buffer view)를 Private 버퍼에만 만든다. 시뮬레이터에서 `ShaderRead`·`ShaderWrite` 버퍼는 Private로 만들고 초기 데이터는 업로드 blit, `ReadBuffer`는 Shared 버퍼로 복사해 읽는다(장치 생성 때 `RunsInSimulator()`로 정한다). typed view의 texture 설명은 버퍼의 `resourceOptions`를 그대로 쓴다.
  - 32비트 float 텍스처의 선형 필터는 iOS에서 보장하지 않는다(쿠킹 표 S).
- tile GPU용 memoryless 깊이 버퍼 같은 최적화는 후속이다.

### 7.2 셰이더 형식

| 형식 | 용도 | 컴파일 |
|---|---|---|
| `METAL_IOS` | iOS 기기 | DXC → SPIR-V → SPIRV-Cross MSL(`mslPlatform: ios`) → `metal -std=ios-metalX.Y --target=air64-apple-ios17.0`·`metallib` |
| `METAL_IOS_SIM` | iOS 시뮬레이터 | 같은 MSL(`mslPlatform: ios-simulator`) → `--target=air64-apple-ios17.0-simulator` |

- 기기와 시뮬레이터 metallib는 대상이 달라 서로 열리지 않는다. 그래서 형식을 나눈다(ND9).
- MSL 버전은 `METAL_SM5`와 같은 2.4에서 시작한다(iOS 17이 넘는 하한).
- `MetalToolchain` 시스템 도구의 지문은 SDK별(`macosx`·`iphoneos`·`iphonesimulator`)로 따로 잡는다.
- 형식 처리기 `ShaderFormatMetal`이 플랫폼 값을 형식 정의(`mslPlatform`)에서 읽는다. Mac과 같은 `metal`·`metallib` 도구가 `-std`·`--target`만 바꿔 iOS를 컴파일한다. 처리기 버전은 8이다. 두 형식은 `platformClass: Mobile`이라 `capabilityTier`도 Mobile이다.

### 7.3 대상 프로필과 쿠킹

- `Engine/Config/TargetProfiles/IOS.json5`(Metal → `METAL_IOS`, 텍스처 ASTC)과 `IOSSimulator.json`(Metal → `METAL_IOS_SIM`)을 더한다.
- iOS에서는 셰이더를 실행 중에 만들 수 없다. 개발 셰이더 공급자는 ShaderCompileWorker 자식 프로세스를 띄우는데, iOS에는 자식 프로세스가 없다(4절). 그래서 엔진 셰이더는 호스트(Mac)에서 쿠킹한 라이브러리를 앱 번들에 넣는다(ND10).
  - `RocksCommandlet asset-cook --engine --profile=IOSSimulator`(Mac 호스트) → `Engine/Saved/Cooked/IOSSimulator` → 패키저가 `IosPackage.EngineContent`이면 `Engine/Config`와 함께 번들 `Engine/Saved/Cooked/<프로필>`로 복사한다. 쿠킹이 없으면 경고와 쿠킹 명령을 알린다. 실행 프로필은 `ResolveRuntimeProfile`이 실행 중 조회(`platform::RunsInSimulator()` — ND3)로 `IOS`·`IOSSimulator`를 고른다.
  - Sandbox는 이미 있는 쿠킹 엔진 셰이더 경로(ShaderSystem SSD48)로 연다.
  - UiDemo는 `StandaloneShaderHost::AttachCookedLibraries`로 엔진 쿠킹 라이브러리를 붙인다(공급자가 없는 빌드 — iOS·Release). 쿠킹 라이브러리는 타입 집합이 같을 때만 열리므로(엔진 쿠킹은 출시 타깃 Sandbox의 타입 — BuildTargets 3.10절) 그 빌드는 RendererShaders도 링크한다. 서명 검증은 EngineAssets 몫이라 이 경로는 서명하지 않은 개발 쿠킹만 읽는다(Release·서명 봉투는 Unsupported).
  - Sandbox 자체 셰이더(`/Plugin/Sandbox`)를 쓰는 그리기 self-test는 iOS에서 NOT RUN이다. 쿠킹 대상에 넣는 일은 후속이다.

## 8. 오디오·HTTP

- **오디오:** miniaudio의 Core Audio backend가 iOS를 지원한다. iOS 경로는 `AVAudioSession`(Objective-C)을 쓰므로 miniaudio 구현을 넣는 번역 단위를 iOS에서 `.mm`으로 컴파일한다. 세션 범주 기본값은 다른 앱 소리와 섞이는 `Ambient`다(무음 스위치를 따른다 — UE 기본값 대조 U1).
  - 오디오 세션 인터럽션(전화 등)은 `AudioFocusLostTransient`, 끝나면 `AudioFocusGained`로 앱 수명 큐에 넣는다(PlatformLayer 앱 수명 이벤트의 iOS 항목). 세션과 인터럽션, 마이크 입력은 [오디오 3.62.7절](AudioSystem/03-Design/03.62-Au9eAppLifecycle.ko.md)이 정한다(AU9e3에서 구현, Mac에서 빌드하고 확인할 것이 남음).
- **HTTP:** macOS와 같이 libcurl + Mbed TLS(`Private/Posix`)다. 인증서 저장소 위치는 macOS 구현과 같은 방식을 확인하고, 다르면 번들에 CA 묶음을 넣는다(R2).

## 9. 앱 번들 (Rocks.Build.Cli)

- **빌드 규칙:** 실행 파일 모듈 규칙에 `IosPackage = new("com.rocks.sandbox", 자료 디렉터리)`를 둔다. iOS 대상에서만 받고, 다른 대상·정적 라이브러리·Modular이면 입력 검증 오류다(Android `AndroidPackage`와 같은 규칙).
- **`package-ios`:** 빌드 뒤 `<Program>.app/`을 만든다.
  1. 실행 파일, `Info.plist`, 서드파티 고지 파일 `ThirdPartyNotices.txt`([Font 15.8절](Font/15-Ft7Design.ko.md)), 자료 디렉터리, 쿠킹 데이터(`Cooked/`)를 넣는다.
  2. `Info.plist` 값: `CFBundleIdentifier`·`CFBundleExecutable`·`CFBundleName`·`CFBundlePackageType`(`APPL`)·`CFBundleShortVersionString`·`CFBundleVersion`(`Build/Build.version`), `MinimumOSVersion`(17.0), `CFBundleSupportedPlatforms`(`iPhoneOS` 또는 `iPhoneSimulator`), `UIDeviceFamily`(1, 2), `UIRequiredDeviceCapabilities`(`arm64`, `metal`), `UILaunchScreen`(빈 dict), `UIApplicationSceneManifest`(scene 하나, `RocksSceneDelegate` — ND11), `UISupportedInterfaceOrientations`(모두), `UIStatusBarHidden`, `UIRequiresFullScreen`.
     `CFBundleDisplayName`은 `IosPackage.DisplayName`이고(없으면 모듈 이름), 번역은 `<언어>.lproj/InfoPlist.strings`다(Localization 6.6절).
  3. 서명:
     - 시뮬레이터: ad-hoc(`codesign --force --sign - --timestamp=none`).
     - 기기: `ROCKS_IOS_SIGNING_IDENTITY`(Apple Development 인증서)와 `ROCKS_IOS_PROVISIONING_PROFILE`(`.mobileprovision`)로 서명한다. 프로필을 `embedded.mobileprovision`으로 넣고, entitlements(`application-identifier`·`com.apple.developer.team-identifier`, Debug·Development는 `get-task-allow`)는 프로필에서 만든다. 둘이 없으면 빌드는 되고 `package-ios`가 설정 방법과 함께 실패한다.
- **`run-ios`(개발):**
  - 시뮬레이터: 기기 선택(`--ios-device <이름|UDID>`, 없으면 켜진 기기, 그것도 없으면 오류), `simctl boot`, `simctl install`, `simctl launch --console-pty <기기> <번들 ID> <인자…>`.
  - 기기: `xcrun devicectl device install app`, `devicectl device process launch --console`.
- **번들 자료:** `IosPackage.RepositoryDirectories`(저장소 루트 기준 상대 폴더)를 같은 상대 경로로 복사한다. 번들은 저장소 루트를 흉내 내므로(번들의 `Engine/`가 엔진 폴더) 엔진 폴더 기준으로 읽는 개발 자료를 그대로 찾는다. UiDemo는 `Engine/Content/Ui`, 도구 글꼴·ICU 자료(`Engine/Source/ThirdParty/IcuData`·`TestFont*`), `Programs/UiDemo/Content`를 넣는다.
- **시험 결과 회수:** `simctl launch`는 종료 코드를 돌려주지 않는다(R4). iOS 호스트가 프로세스를 끝내기 직전 `Rocks process exit code: <n>`을 stderr(`--console-pty`로 보인다)와 os_log에 남긴다. self-test 판정은 그 줄로 한다. 보고서 파일 회수는 후속이다.

## 10. 시험 실행과 검증

### 10.1 시험 실행 파일

- `-t:Test -p:RocksPlatform=ios -p:IosSdk=simulator`: Foundation·Engine 시험 실행 파일(번들 없는 실행 파일)을 `xcrun simctl spawn <기기> <경로> <인자>`로 시뮬레이터 안에서 돌린다. 시뮬레이터는 호스트 파일 시스템을 보므로 보고서를 빌드 출력에 바로 쓴다.
- 자식 프로세스를 쓰는 harness(Fatal 음성 대조)·self·meta 검사는 Android처럼 iOS에서 돌리지 않는다.
- 기기 시험 실행기는 범위 밖이다.

### 10.2 검증 표

| 검증 | 방법 |
|---|---|
| 빌드 | 시뮬레이터 Debug·Development·Release, 기기 Debug·Release 컴파일·링크. 경고 0, format·policy 통과. macOS·Windows·Android 빌드가 깨지지 않음(macOS는 이 Mac에서, Android는 macOS 호스트 교차 빌드로) |
| 단위 시험 | FoundationTests·EngineTests를 시뮬레이터에서 전부 실행. iOS Unsupported 항목은 기대값으로 통과 |
| 변환 순수 함수 | 터치·HID 키 표·수명 상태 전이를 EngineTests에서(모든 플랫폼) |
| Sandbox.app | 시뮬레이터(iPhone 17, iPad Pro 11)에서 실행: 엔진 시작·Metal 장치·"Opened world Main" 로그, 쿠킹 엔진 셰이더로 화면 그리기, `simctl io screenshot`으로 화면 확인, 터치가 Pawn까지 옴, 회전 뒤 크기 갱신, 홈 → 복귀에서 GPU 오류·gate 시간 초과 없음 |
| Sandbox self-test | `--self-test`가 시뮬레이터에서 통과(공급자가 필요한 항목은 NOT RUN), 보고서 회수 |
| UiDemo.app | self-test 통과, 갤러리 화면 그리기, 터치 스크롤·누르기 |
| 게임패드 | 시뮬레이터에 패드가 보이면 South·East 로그, 아니면 NOT RUN |
| 기기 | 사용자의 iPhone·iPad에서 사용자가 확인(서명 정보 필요). 나는 기기 빌드·서명 명령까지 |

## 11. 작업 순서

| 단계 | 내용 | 선행 |
|---|---|---|
| IP1 | Rocks.Build iOS 대상(SDK 변형·triple·출력·Monolithic 제한), `ROCKS_PLATFORM_IOS`·`Compiler.h`·`IsIOS`, 정책 검사, ThirdParty 정의. Foundation이 시뮬레이터용으로 빌드됨 | 없음 |
| IP2 | PlatformBase `Private/IOS`(경로·`os_log`·Unsupported 항목), `simctl spawn` 시험 실행기. FoundationTests 시뮬레이터 통과 | IP1 |
| IP3 | Engine 모듈 iOS 빌드: PlatformWindow·MetalGraphics의 Apple 공용 나누기, 오디오·HTTP, EngineTests 시뮬레이터 통과 | IP2 |
| IP4 | `package-ios`·`run-ios`·`Info.plist`·서명, hook 이름 변경과 정리 콜백, UIKit 호스트(`UIApplicationMain`·scene·게임 스레드). 빈 앱이 시뮬레이터에서 뜨고 로그를 남김 | IP3 |
| IP5 | PlatformWindow iOS 창·수명·백그라운드 gate, Sandbox 창 모드(빈 프레임) | IP4 |
| IP6 | `METAL_IOS`·`METAL_IOS_SIM`, 대상 프로필, 호스트 쿠킹·번들 복사, MetalGraphics iOS layer. Sandbox가 그린다 | IP5 |
| IP7 | 터치·하드웨어 키보드·게임패드 | IP5 |
| IP8 | UiDemo 쿠킹 라이브러리 경로, 시뮬레이터 실행·self-test | IP6, IP7 |
| IP9 | 기기 빌드·서명 경로, 문서 갱신(PlatformLayer 모바일·앱 수명 절, TouchInput iOS 절, `Build/README.md`) | IP8 |

- 단계마다 `feature/ios`에 커밋·푸시한다.
- 후속(범위 밖으로 남김): safe area 값(`Window::SafeAreaInsets`)과 UI 배치, 화면 키보드·IME(PW3), Sandbox 셰이더 쿠킹, 기기 시험 실행기, ProMotion 페이싱, Asan 시뮬레이터, IPA·배포.

## 12. 확인 항목

| ID | 내용 |
|---|---|
| U1 | UE 5.8 원본 대조(Windows PC 클론): 2절 파일의 줄 번호, 시뮬레이터 셰이더 형식 이름, 오디오 세션 기본 범주, 게임 스레드 스택 크기, iOS 종료 처리 |
| R1 | 시뮬레이터 Metal 제약(shared 텍스처, 지원 GPU 계열·기능)을 실제 장치 조회로 확인하고 업로드 경로를 맞춘다 |
| R2 | libcurl CA 인증서를 iOS에서 찾는 방식 |
| R3 | 시뮬레이터 셀프 시험의 메모리 사용(기기의 jetsam 한도를 넘지 않는지는 기기 확인 항목) |
| R4 | `simctl launch`가 앱 종료 코드를 돌려주지 않으므로 보고서 파일로 판정한다(9절) |

## 13. 결정

| ID | 결정 | 근거 |
|---|---|---|
| ND1 | 최소 배포 대상 iOS 17.0, arm64만 | UE 5.7 iOS 셰이더 라이브러리 문제가 iOS 17 이상에서는 생기지 않고(Epic 포럼), iOS 17은 A12 이상을 지원한다. 사용자가 다른 값을 원하면 `Toolchain.json` 한 곳만 바꾼다 |
| ND2 | SDK 변형(기기·시뮬레이터)을 같은 `IOS` 플랫폼의 빌드 선택으로 둔다. 기본은 시뮬레이터 | 소스·규칙은 같고 triple·sysroot·셰이더 형식만 다르다. 이 Mac에서 실행할 수 있는 쪽을 기본으로 한다 |
| ND3 | 시뮬레이터·기기를 코드에서 전처리기로 가르지 않는다. 필요한 곳은 실행 중 질의 `platform::RunsInSimulator()`(`Platform/Simulator.h`)나 Metal 장치 조회로 가른다. 질의의 구현만 `Base/Compiler.h`의 `ROCKS_PLATFORM_IOS_SIMULATOR`(컴파일러의 시뮬레이터 환경)를 읽는다 | 전처리기로 가르면 시뮬레이터에서 컴파일·확인한 코드가 기기 코드와 달라진다. 실행 중 질의면 두 경로가 같이 컴파일된다. 원시 대상 매크로(`TARGET_OS_SIMULATOR`)는 정책상 `Compiler.h` 밖에서 쓰지 않는다 |
| ND4 | 자식 프로세스는 시뮬레이터에서도 Unsupported | 기기 계약과 같게 두어 시뮬레이터에서 통과한 코드가 기기에서 다르게 실패하지 않게 한다 |
| ND5 | iOS 기본 로그 sink는 `os_log` | stderr를 보는 사람이 없다(Android logcat과 같은 자리). `simctl launch --console-pty`는 stderr도 보여 준다 |
| ND6 | `RunCocoaMainThreadHost` → `RunMainThreadHost` | iOS는 Cocoa(AppKit)가 아니다. 이름을 플랫폼 중립으로 두고 backend가 고른다 |
| ND7 | iOS 호스트는 본문 뒤 Launch 정리 콜백을 메인 스레드에서 부르고 `exit`한다 | `UIApplicationMain`은 돌아오지 않는다. 개발·시험 실행은 끝나야 결과를 회수할 수 있다 |
| ND8 | 최소 GPU 계열 Apple7(A14 이상) | macOS(Apple silicon) backend가 쓰는 기능을 그대로 쓸 수 있는 가장 낮은 계열로 잡는다. 실제 필요 기능을 확인한 뒤(R1) 낮출 수 있다 |
| ND9 | 기기·시뮬레이터 셰이더 형식을 나눈다(`METAL_IOS`·`METAL_IOS_SIM`) | 두 metallib는 대상이 달라 서로 열리지 않는다 |
| ND10 | iOS 엔진 셰이더는 호스트에서 쿠킹해 번들에 넣는다. iOS에는 개발 셰이더 공급자가 없다 | iOS는 자식 프로세스(ShaderCompileWorker)를 띄울 수 없다. UE도 iOS 셰이더는 호스트에서 쿠킹한다. 원격 셰이더 컴파일(호스트에 네트워크로 요청)은 버렸다 — 쿠킹 경로가 이미 있다 |
| ND11 | UIScene 수명을 처음부터 쓴다 | iOS 27 SDK로 빌드한 UIKit 앱은 scene 수명을 쓰지 않으면 실행되지 않는다(Apple TN3187, 개발자 포럼). 다중 scene은 쓰지 않는다 |
| ND12 | 앱 창은 Android처럼 하나, 전체 화면, 크기·제목 무시 | 모바일 앱은 OS가 창 크기를 정한다. `Window`의 Android 계약(AndroidPlatform AD9)을 그대로 쓴다 |
| ND13 | 백그라운드 진입은 Android 창 파괴 gate와 같은 handshake로 렌더를 멈춘 뒤 돌려보낸다(2초 제한) | 백그라운드 GPU 제출은 command buffer 오류가 되고 앱이 끝날 수 있다. 같은 `Window` 계약(`ConsumeSurfaceLost`·`AcknowledgeSurfaceLost`)을 쓰면 호스트 코드가 하나다 |

## 14. 진행

2026-12-06에 IP1–IP9를 구현했다(`feature/ios`). 확인은 이 Mac(Apple silicon, Xcode 27.2, iPhone 17 시뮬레이터)에서 했다.

| 단계 | 결과 |
|---|---|
| IP1–IP2 | iOS 대상(시뮬레이터·기기), PlatformBase `Private/IOS`, `simctl spawn` 시험 실행기. FoundationTests 시뮬레이터 통과 |
| IP3–IP5 | Engine 모듈 iOS 빌드(오디오 Ambient 범주 — PlayAndRecord 기본값은 시뮬레이터에서 CoreAudio RPC 시간 초과로 멈췄다), UIKit 호스트·UIScene·게임 스레드, 앱 번들·ad-hoc 서명·`RunIos`, 전체 화면 창, 홈 → 복귀 |
| IP6 | MetalGraphics `Private/Apple` 나누기, `METAL_IOS`·`METAL_IOS_SIM`, `IOS`·`IOSSimulator` 프로필, 쿠킹 표 Metal·iOS 열, 엔진 쿠킹 번들 복사. Sandbox `--engine --window`가 시뮬레이터에서 쿠킹 엔진 셰이더로 그린다(월드 메시는 프로젝트 쿠킹이 없어 Mac과 같이 비어 있다) |
| IP7 | 터치·두 손가락 제스처·하드웨어 키·회전(TouchInput 4.3절). 게임패드는 연결된 패드가 없어 확인하지 못했다 |
| IP8 | UiDemo 시뮬레이터 실행·self-test 통과(종료 코드 0), 터치 스크롤. Mac UiDemo self-test도 통과 |
| IP9 | 기기(`-p:IosSdk=device`) Sandbox 빌드·링크(Mach-O platform iOS, minos 17.0). 서명 정보가 없으면 패키징이 설정 방법과 함께 실패한다. 이 Mac에는 코드 서명 인증서가 없어 기기 서명·설치는 확인하지 못했다 |

시험(시뮬레이터): EngineTests 8942건이 모두 통과한다. 자식 프로세스를 쓰는 시험(Fatal 음성 대조, ShaderCompileWorker 채널, 잠금 자식)은 `ProcessSpawnExpected()`로 건너뛰고, 디렉터리 감시 시험은 Unsupported를 확인한다. iOS 경로 상한은 macOS와 같은 Darwin PATH_MAX 1024다(`MaxNativePathBytes`). Mac EngineTests·FoundationTests(정책 검사 포함)도 iOS 변경 뒤 통과한다.

Sandbox `--self-test`(시뮬레이터): 종료 코드 0, Metal 쿠킹 표 대조 PASS, Pawn 입력 PASS. Metal 그리기 self-test는 Sandbox 시험 셰이더가 공급자를 요구해 NOT RUN이다(7.3절).

남은 일: 기기 서명·설치·실행(사용자 인증서), 게임패드 실행 확인, safe area(메뉴 막대가 Dynamic Island와 겹친다), 화면 키보드·IME(PW3), Sandbox 시험 셰이더 쿠킹, self-test 보고서 파일 회수, 기기 시험 실행기.
