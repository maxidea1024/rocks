## 54. 웹 화면(WB)

- 상태: 개정 1(2026-12-31) — WB1 계약·요소·위젯, WB2 CEF 엔진(Windows x64·macOS arm64), WB3 견본·게임 HUD 연결.
- 배경: 게임 UI에서 웹 페이지(공지, 이벤트, 약관, 계정 화면 등)를 보여 주려면 UE의 `UWebBrowser`에 해당하는 위젯이 필요하다(사용자 요청 2026-12-30, UE 5.8 참고).
- 결정(WBD1, 사용자 2026-12-30): 엔진은 CEF다. 페이지를 텍스처로 받아 메뉴·툴팁·3D 위젯과 그리는 순서대로 겹친다. 대신 배포 크기가 약 400 MB 늘고 CEF 묶음을 저장소 Release에 올린다. OS 웹 뷰(WebView2·WKWebView)는 창 위에 네이티브 창을 얹는 방식이라 고르지 않았다.
- [전체 계획](../EngineImplementationPlan.ko.md) 33.9절이 채택하지 않은 "웹 에디터"와 다른 일이다. 에디터와 게임 UI는 계속 이 툴킷으로 만들고, 웹 화면은 그 안의 요소 하나다.
- 근거: UE 5.8 `Runtime/WebBrowser`(`IWebBrowserSingleton`·`IWebBrowserWindow`·`CEFWebBrowserWindow`), `Plugins/Runtime/WebBrowserWidget`(`UWebBrowser`), `ThirdParty/CEF3`, `Programs/EpicWebHelper`.

### 54.1 구조

| 모듈 | 역할 | UE |
| --- | --- | --- |
| `WebBrowser` | 페이지 엔진 계약(`BrowserEngine`·`Browser`·`BrowserObserver`)과 호스트 자리 `BrowserEngineRegistry`. UI와 그래픽을 모른다 | `IWebBrowserSingleton`·`IWebBrowserWindow` |
| `UiWebBrowser` | 요소 `WebBrowserView`, Application마다 하나인 `WebBrowserPresenter`(텍스처·프레임 타이머), 위젯 `WebBrowserWidget` | `SWebBrowserView`·`UWebBrowser` |
| `WebBrowserChromium` | CEF 구현. 모듈 Startup이 등록부에 넣고 Shutdown이 뺀다. Windows·macOS 말고는 빈 구현이라 호스트가 조건 없이 모듈을 적는다 | `CEFWebBrowserWindow` |
| `Cef`(외부 라이브러리) | C API 헤더(커밋)와 실행 파일 묶음(Release) | `ThirdParty/CEF3` |

호스트는 다음 순서로 잇는다. 등록부를 `HostServices`에 올린다. 모듈을 띄운다. 렌더러가 있는 Application에 `WebBrowserPresenter::Attach`를 부른다. 루트를 놓기 전이든 뒤든 된다. 내릴 때는 Application을 닫은 뒤 모듈을 내린다. UiDemo(`DemoWebBrowsers`, "Web Browser" 탭)와 Sandbox(`SandboxGameHud::AttachWebBrowsers`)가 이렇게 한다. Presenter가 없으면 요소는 바탕만 그린다. Rocks Strata는 위젯 형식만 등록하고 페이지는 아직 띄우지 않는다.

### 54.2 요소와 위젯

- 페이지는 요소가 처음 배치된 프레임에 만들고, 트리에서 떼면 닫는다. 그 전에 부른 `LoadUrl`·`LoadText`는 마지막 것만 기억한다.
- 페이지의 화소 수는 배치 크기 × 창 배율이고, 렌더 변환은 텍스처에 걸린다. 화면은 알파를 미리 곱한 BGRA8이다.
- 입력은 마우스·휠·터치·키·글자·IME 조합을 모두 넘긴다. IME는 페이지의 글자 칸에 초점이 있을 때만 켜고, 후보 창 위치는 페이지가 알려 준 조합 글자 자리다.
- 알림은 그 프레임의 엔진 일을 마친 뒤 일어난 순서로 부른다. 처리기 안에서 요소를 떼거나 다른 주소를 열어도 된다.
- 페이지는 `window.rocks.postMessage(text)`로 게임에 글을 보내고, 게임은 `ExecuteScript`로 스크립트를 돌린다. 받은 글은 믿지 않는 값으로 다룬다.
- 새 창은 열지 않고 `popupRequested` 알림만 준다. `alert`·`confirm`은 막는다(게임 화면을 멈추지 않게).

### 54.3 CEF 엔진

- 판: CEF 158.0.7(Chromium 158.0.8127.108), API 판 15800. C API만 쓰고 실행 중에 연다(`<실행 파일 폴더>/Cef`의 절대 경로). C++ 래퍼는 STL·예외를 쓰므로 가져오지 않는다.
- 첫 페이지를 만들 때 시작한다. 웹 화면을 쓰지 않는 게임은 파일 크기 말고 비용이 없다.
- 창 없는 그리기(OSR)와 외부 메시지 펌프를 쓴다. `Pump`가 프레임마다 게임 lane에서 밀린 일을 처리하고 기다리지 않는다. 화면이 바뀔 때만 그리며 상한은 60 FPS다.
- 렌더러 등 자식 프로세스는 `RocksWebHelper`다(UE `EpicWebHelper`). 게임 실행 파일을 다시 띄우지 않는다.
- 쿠키와 캐시는 메모리에만 둔다. 게임을 끄면 로그인이 풀린다.
- 페이지 프로세스가 죽으면 `Failed`로 알리고, 다시 읽으면 살아난다.
- libcef는 한 번 열면 프로세스가 끝날 때까지 내리지 않는다.

### 54.4 묶음

`Engine/Source/ThirdParty/Cef`는 `build` 출처의 binary 라이브러리다([빌드 타깃](../BuildTargets/03-Design/03.05-DependencyVisibility.ko.md) 3.5절). Chromium을 다시 빌드하지 않는다. `Build/Build.ps1`과 `Build/Build.sh`가 공식 minimal 배포본의 실행 파일을 `redist/Cef`로 다시 싸고 `RocksWebHelper.cpp`를 빌드해 함께 넣는다. 그래서 엔진 타깃은 도우미를 빌드하지 않고, 이 소스는 엔진 소스 정책(STL·플랫폼 경계)의 대상이 아니다. 링크가 있는 빌드는 파일을 `<out>/bin/Cef`에 복사한다.

macOS는 프레임워크와 그 실행 파일 이름을 `Chromium`으로 바꾼다. manifest 경로에 빈칸을 쓸 수 없기 때문이다.

### 54.5 시험

- `UiWebBrowser/Tests`: 가짜 엔진으로 요소·위젯의 배치, 입력, 알림 순서, 다시 붙이기를 본다.
- `WebBrowserChromium/Tests`: 진짜 CEF로 페이지를 열고 화소와 클릭·글자·Backspace 입력 결과를 본다. Windows x64와 macOS arm64에서 돌렸다.

### 54.6 남은 일

- macOS에서 실행 파일을 `.app` 묶음으로 배포하려면 Chromium이 요구하는 도우미 묶음 이름과 위치, 서명을 맞춰야 한다. 지금은 개발용 단일 실행 파일만 확인한다.
- iOS·Android는 없다. UE도 이 플랫폼에서는 OS 웹 뷰를 쓴다.
- GPU 공유 텍스처(복사 없는 화면), 디스크 쿠키 저장, 파일 선택 창, 내려받기, 소리 믹서 연결은 하지 않았다.
- Rocks Strata의 게임 시험 화면(Tryout)에는 Presenter를 붙이지 않았다.
