## 43. 홈 패널(ST7f 상세 설계)

상태: 개정 15(2027-01-03 — 큰 앱 아이콘과 탭 줄 들여쓰기, 43.4.4절 1). 개정 14(2026-12-31 — viewport 연결이 시점도 줌, 43.4.5절 6). 개정 13(2026-12-29 — 새 프로젝트 창 오류 상자의 오른쪽 여백). 개정 12(2026-12-29 — 타일의 판 라벨 자리, 판 라벨이 없는 템플릿 타일). 개정 11(2026-12-27 — ST7f5 리뷰 반영). 개정 10(2026-12-27 — 43.4.5 ST7f5 세부). 개정 9(2026-12-27 — ST7f4 구현 반영). 개정 8(2026-12-27 — 43.4.4 ST7f4 세부). 개정 7(2026-12-27 — 43.4.3 ST7f3 세부). 개정 6(2026-12-22 — ST7f2 리뷰 반영). 개정 5(2026-12-22 — 43.4.2 ST7f2 세부: 자동 로드 파일·설정 객체·콤보·첫 화면). 개정 4(2026-12-20 — ST7f1 구현 반영: 타일 파일 이름, 툴팁은 공용 모양, `--home-test` 확인은 셸, 캡처 도우미 이동). 개정 3(2026-12-19 — 43.4.1 ST7f1 세부: 셸 시작 분기, 홈 창, 홈 화면 수치(UE 값), 타일, 프로젝트 바꾸기, 시험. 개정 2 리뷰 반영, 개정 1 초안). 단계마다 구현 전에 세부 절을 덧붙인다.

사용자 보고(2026-12-19)가 범위를 정했다: "언리얼은 홈 패널이 먼저 뜬다. 최근 프로젝트를 열지 홈 패널을 열지 설정할 수 있다. 지금은 밑에 에디터가 뜨고 위에서 프로젝트를 고르면 에디터가 다시 열려 부자연스럽다."

지금(30장 STD126 개정 17)은 프로젝트 없이 사람이 실행하면 엔진 전용 주 창(레벨 편집기)이 먼저 뜨고, 그 위에 "Open Project" 창이 열린다. 이 장은 이 흐름을 UE 5.8 홈 패널로 바꾼다.

### 43.1 확인한 사실

UE 5.8(로컬 클론 `C:\github\UnrealEngine`, 경로는 `Engine/Source/` 아래):

- **프로젝트 없는 실행은 주 창 자체가 홈 화면이다.**
  - `FProjectDialogProvider`(`Editor/MainFrame/Private/MainFrameModule.cpp` 255–310행)는 `!FApp::HasProjectName()`이면 주 창 제어를 가져간다(`IsRequestingMainFrameControl`).
  - 주 창 내용은 레벨 편집기 대신 `CreateHomeScreenWidget`(`SHomeScreen`)이다. 홈 화면을 끈 설정(`HomeScreen.EnableHomeScreen` 0 — 기본 1)이면 옛 `SProjectDialog`다.
  - 창 설정(같은 함수):
    - 처음 최대화(`bInitiallyMaximized` — 홈 화면일 때), 크기 조절, 최소화·최대화 있음, `PreferredWorkArea` 가운데
    - 제목 "Unreal Engine {주.부 판}"(`HomeScreenDialogTitle`). 옛 대화상자는 "Unreal Project Browser"
  - 에디터 창 위에 따로 띄우는 창이 아니다. 작업 표시줄 단추는 이 창 하나다.
- **프로젝트를 연 에디터에도 Home 탭이 있다.**
  - `FTabManager::FixLayoutLoadingPrimaryArea`(`Runtime/Slate/Private/Framework/Docking/TabManager.cpp` 3376행~)가 주 영역 스택의 0번에 `HomeScreen` 메이저 탭을 끼우고 LevelEditor를 1번에 둔다.
  - 이 탭은 잠겨 있고 이름 없이 아이콘만 보인다(`TabManager.h` 257행). 탭 쪽 메뉴 막대는 File·Edit·Help다(`MainFrameModule.cpp` 1237–1250행, 1338행~).
- **홈 화면 구성**(`Editor/MainFrame/Private/HomeScreen/SHomeScreen.cpp`):
  - 왼쪽 열은 다음과 같다.
    - 로고(`HomeScreen.UnrealLogo`), "New Project"(주 단추, 189행), "My Projects"(223행)
    - 구획 체크박스 넷: "Home"·"News"·"Getting Started"·"Sample Projects"(108–111행)
    - "Resources & Community" 링크 다섯(Forum·Documentation·Tutorials·Roadmap·Release Notes)과 소셜 아이콘
    - 맨 아래 "Load on Startup" 콤보(371행, 항목 1284·1330행)
  - **New Project·My Projects는 구획이 아니다.** 두 단추는 `OnCreateProjectDialog`(596행) → `IMainFrameModule::ShowProjectBrowser`로 간다.
    - 이 길은 `FMainFrameActionCallbacks::NewProject`(`Editor/MainFrame/Private/Frame/MainFrameActions.cpp` 416–446행)와 같다.
    - 그 함수는 Project Browser 창(`SProjectDialog`)을 주 창의 native child로 띄운다. 제목은 만들기 모드면 "New Project", 열기 모드면 "Open Project"다.
    - 이미 열려 있으면 앞으로 가져와 깜박인다.
  - 오른쪽 Home 구획은 "Recent Projects"(492행) 타일 줄과 "See all projects"(514행 — My Projects와 같은 창), 그 아래 웹 소식이다.
  - News·Getting Started·Sample Projects·Resources는 Epic 웹 콘텐츠(`HomeScreenWeb`, 웹 브라우저 모듈)다. 인터넷이 없으면 "No Internet Connection"·"Reconnect"를 보인다.
- **프로젝트 타일**(`Editor/GameProjectGeneration/Private/SProjectBrowser.cpp`):
  - 이름 아래 엔진 판 라벨이 있다. 같은 엔진이면 "Current"(161행), 아니면 판이다(293행).
  - 툴팁은 Description·Path·Engine이다. 두 번 누르면 열고(385–386행), 오른쪽 클릭 메뉴는 "Show in {파일 관리자}" 하나다(675–679행).
  - 목록이 비면 "You don't have any projects yet :("(404행)를 보인다.
  - 그림은 `<프로젝트>/<이름>.png`, 없으면 `<프로젝트>/Saved/AutoScreenshot.png`다(730–745행).
  - 에디터를 닫을 때 `<이름>.png`가 없으면 활성 viewport를 `Saved/AutoScreenshot.png`로 캡처한다(`MainFrame/Private/Frame/MainFrameHandler.cpp` 159–174행, `UThumbnailManager::CaptureProjectThumbnail` — 192 정사각, `UnrealEd/Private/ThumbnailManager.cpp` 325행).
- **고르면 다시 띄운다.** 프로젝트를 열면 `GameProjectUtils::OpenProject` → `SwitchProject` → `RestartEditor`다(30.1절과 같은 길).
- **시작 시 로드는 파일이 있는지로 정해진다.**
  - 파일은 `FPaths::GameAgnosticSavedDir()/AutoLoadProject.txt`(`Runtime/Projects/Private/ProjectManager.cpp` 135–137행)이고, 내용은 `.uproject` 경로 하나다.
  - 값 `EAutoLoadProject`(`Editor/MainFrame/Public/Settings/HomeScreenCommon.h`)는 `HomeScreen`("Home Panel")·`LastProject`("Most Recent Project") 둘이다.
  - `UHomeScreenSettings::LoadAtStartup`은 `UPROPERTY()`뿐이라 ini에 저장되지 않는다. 시작할 때 `UEditorEngine::UpdateAutoLoadProject`(`Editor/UnrealEd/Private/EditorEngine.cpp` 5914–5953행)가 파일이 **있으면**(비어 있어도 — `LoadFileToString`은 빈 파일에도 참) `LastProject`, 없으면 `HomeScreen`으로 맞춘다.
  - 파일이 있으면 같은 함수가 지금 프로젝트 경로로 고쳐 쓴다. 파일이 없으면 installed·소스 빌드 모두 `HomeScreen`이다. "installed는 자동 로드가 기본"이라는 함수 앞 주석(5918행)은 코드와 맞지 않는다.
  - 값을 바꾸면 `UEditorSettings::bLoadTheMostRecentlyLoadedProjectAtStartup`을 거쳐 파일을 고친다(`HomeScreenSettings.cpp` 21–30행, `UnrealEd/Private/Settings/EditorSettings.cpp` 68–84행).
    - `LastProject`면 지금 프로젝트 경로를 쓴다. 프로젝트 없는 홈에서는 빈 파일이 된다.
    - `HomeScreen`이면 파일을 **지운다**(80행).
  - Editor Preferences의 Loading & Saving 절에는 사용자 정의 행(`FEditorLoadingSavingSettingsCustomization`)으로 선다(`HomeScreenSettings.h` 주석).
- **자동 로드는 Launch가 한다.**
  - 조건(`Runtime/Launch/Private/LaunchEngineLoop.cpp` 2436–2445행): 에디터 IDE 실행(`bHasEditorToken && GIsGameAgnosticExe` — 커맨드렛·`-game` 아님)이고, 프로젝트 이름이 없고, 파일 override·`-BUILDMACHINE`·`-norecentproject`가 없을 때다.
  - `LaunchUpdateMostRecentProjectFile`(1226–1257행)은 내용이 비어 있지 않고 그 경로의 파일이 있으면 그 프로젝트로 부트하고 `AutoLoadProject.txt.InProgress`를 쓴다.
  - `.InProgress`가 이미 있으면 "There was a problem auto-loading …"을 Display로 남기고 그 회차는 자동 로드하지 않는다.
  - `.InProgress`는 `UpdateAutoLoadProject` 끝(6070–6075행)에서 지운다. 이 함수는 `UEditorEngine::InitEditor`(1037행)가 부른다. 그래서 홈으로 시작한 실행도 표지를 지운다.

Rocks 코드(`feature/rocks-strata` 2026-12-19):

- Launch는 `opensProject` 앱에서 위치 인자로만 프로젝트를 정한다(`Core/Source/Runtime/Launch/Private/Application.cpp` `StartProject`).
  - 인자가 없으면 프로젝트 없이 부트하고, 기술자 읽기가 실패하면 종료 코드 12로 끝난다.
  - Launch의 의존은 Core·PlatformBase·ModuleLoader다. `--self-test`·`--snapshot`은 셸이 푸는 인자다(`EditorFrameworkModule.cpp`). `--unattended`는 없다.
- 셸은 엔진 전용 사람 실행에서 주 창을 보인 뒤 `ProjectsWindow`를 연다(30.4절 8). 사람 없는 실행은 최근 목록을 읽지 않는다(STD36).
- 최근 목록은 `<UserData>/RocksStrata/RecentProjects.json`(STD125, `Projects/RecentProjects.h`)이고, 목록 화면은 `Projects/ProjectsView`다.
- 설정 사용자 층은 프로젝트별이다(`<UserData>/<프로젝트>/Config` — [설정 시스템](../ConfigSystem.ko.md) 5.4절).
  - Editor Preferences는 `UserConfig` 멤버만 쓴다. 그 밖의 멤버는 읽기 전용 "Not a user setting"이다(`SettingsDocument.cpp`, `SettingsSession.h`).
  - Inspector에는 사용자 정의 행 `InspectorLayoutBuilder::AddCustomRow`(29장 ST6d4)가 있다.
- 판: 엔진 판은 `build::CurrentEngineVersion()`(`Core/Build/BuildInfo.h` 43행), 프로젝트 기술자의 엔진 판은 `ProjectDescriptor::EngineMajorVersion`·`EngineMinorVersion`이다.

### 43.2 결정

| 결정 | 내용 | 버린 안 | 상태 |
|---|---|---|---|
| STD259 | **프로젝트 없는 사람 실행은 홈 창으로 시작한다.** 셸은 주 창(레벨 편집기)·패널·배치를 만들지 않고 홈 창 하나만 연다. 최상위 창이고 작업 표시줄 단추가 있다. 처음 최대화하고 크기 조절·최소화·최대화가 된다. 제목은 "Rocks Strata {주.부 판}"(`build::CurrentEngineVersion` — UE "Unreal Engine {판}")이다. 프로젝트를 고르면 STD119로 그 인자를 주어 다시 띄우고 지금 프로세스는 끝낸다. 창을 닫으면 끝낸다. 사람 없는 실행(`--self-test`·`--snapshot`)의 엔진 전용 시작(22장 STD43)은 그대로다. 시험 호스트가 쓴다. 프로젝트 인자가 있는 실행의 모듈 실패(STD124 — 다시 빌드 창, "엔진 전용으로 열기")도 그대로다 | 지금(주 창 + Open Project 창 — 사용자 보고 "부자연스럽다"). 사람이 쓰는 엔진 전용 편집기 유지 — UE에 없는 구성이고 /Engine 콘텐츠는 읽기 전용이다(EC1) | 사용자 요청 |
| STD260 | **홈 화면은 UE `SHomeScreen`에서 웹 구획만 뺀 것이다.** 왼쪽 열은 로고(SVG), "New Project"(주 단추), "My Projects", 맨 아래 "Load on Startup" 콤보다. 구획 체크 행은 두지 않는다(UE는 웹 링크가 있을 때만 보인다 — 43.4.1 3). 오른쪽 Home 구획은 "Recent Projects" 타일 줄과 "See all projects"다. New Project·My Projects·See all projects는 UE와 같이 Project Browser 창(STD126 `ProjectsWindow`)을 홈 창의 native child로 연다. New Project는 만들기 모드("New Project" — STD263), 나머지는 열기 모드("Open Project")다. 이미 열려 있으면 앞으로 가져와 깜박인다. 수치(여백·타일 크기·글자)는 UE 값으로 ST7f1 세부 절에서 정한다 | News·Getting Started·Sample Projects·Resources & Community·소셜 아이콘 — Epic 웹 콘텐츠이고 Rocks에는 웹 보기와 사이트가 없다(11장 차이표). 빈 자리로 두기 — 누를 수 없는 항목은 두지 않는다. My Projects·만들기를 홈 안 구획으로(개정 1) — UE와 다르다 | 권장안 |
| STD261 | **타일 조작은 UE에 Rocks 최근 목록 규칙을 더한 것이다.** 타일은 그림(STD264), 이름, 판 라벨("Current" 또는 `{주}.{부}`)이다. 툴팁은 UE와 같이 이름 칸과 Description·Path·Engine 줄이다(43.4.1 6). 두 번 누르기와 Enter로 열고, 화살표로 고르기를 옮긴다. 오른쪽 클릭 메뉴는 "Show in Explorer"(편집기의 다른 같은 메뉴와 한 문구 — macOS 문구는 Mac 확인 단계)와 "Remove from List"(STD125)다. 없는 경로의 타일은 흐리고, 열 수 없고, 메뉴는 Remove from List만 켜진다. 목록이 비면 "You don't have any projects yet :("다 | 한 번 누르기로 열기 — UE는 두 번 누르기다 | 권장안 |
| STD262 | **"시작 시 로드"는 UE와 같은 파일 규칙이다.** 파일은 `<UserData>/RocksStrata/AutoLoadProject.txt`다(UTF-8 기술자 경로 한 줄, 끝 줄바꿈 무시). 파일이 **있으면** Most Recent Project, 없으면 Home Panel이다(기본 Home Panel). 홈 창 콤보와 Editor Preferences › Loading & Saving › Startup "Load on Startup"이 이 값을 보이고 바꾼다. Editor Preferences 쪽은 사용자 정의 행(`AddCustomRow` — UE `FEditorLoadingSavingSettingsCustomization`)이다. 바꾸면 셸이 파일을 고친다. Most Recent Project는 지금 프로젝트 경로를 쓰고 홈에서는 빈 파일을 쓴다. Home Panel은 파일을 지운다. 프로젝트로 시작한 셸은 파일이 있으면 지금 프로젝트 경로로 고쳐 쓴다(UE `UpdateAutoLoadProject`). 값은 설정 사용자 층에 저장하지 않는다(UE도 `UPROPERTY()`만이다). 사람 없는 실행은 이 파일을 읽지도 쓰지도 않는다(STD36) | 프로젝트별 사용자 층 — 프로젝트를 열기 전에 읽지 못한다. 프로젝트와 무관한 설정 층 새로 만들기 — 값 하나 때문에 설정 시스템 층을 늘린다. 빈 파일 = Home Panel(개정 1) — UE와 뜻이 반대이고 홈에서 Most Recent를 고른 경우가 비어 버린다 | 권장안 |
| STD263 | **자동 로드는 Launch가 한다.** `ApplicationDescription`에 `autoLoadProjectFile`(UserData 아래 상대 경로 — Strata는 `RocksStrata/AutoLoadProject.txt`)과 `autoLoadSkipArguments`(이 인자가 있으면 읽지 않는다 — Strata는 `--self-test`·`--snapshot`·`--no-recent-project`·`--run=`, UE `-norecentproject`·`-BUILDMACHINE`)를 더한다. UserData는 `platform::StandardDirectory::UserData`로 구한다. 조건은 위치 인자 없음, 이 칸 있음, 건너뛰기 인자 없음이다. 내용이 비어 있지 않고 그 기술자가 있으면 위치 인자처럼 그 프로젝트로 부트하고 `.InProgress`를 쓴다. `.InProgress`가 이미 있으면 Display "There was a problem auto-loading '{Project}'; auto-load is skipped until the editor starts"를 남기고 프로젝트 없이 부트한다. 자동 로드한 기술자를 읽지 못하면 종료하지 않고 Warning을 남긴 뒤 프로젝트 없이 부트한다(홈 창 — 위치 인자의 종료 코드 12와 다르다). 셸은 첫 프레임을 그린 뒤 `.InProgress`를 지운다. 홈 창·프로젝트 주 창·STD124 엔진 전용 모두 같다(UE `InitEditor`) | 셸이 시작 뒤 다시 띄우기 — 프로세스를 두 번 부트한다. 실패 표지 없이 늘 자동 로드 — 깨진 프로젝트에서 빠져나올 길이 없다 | 권장안 |
| STD264 | **프로젝트 썸네일은 UE 규칙이다.** 타일 그림은 `<프로젝트>/<이름>.png`, 없으면 `<프로젝트>/Saved/AutoScreenshot.png`, 둘 다 없으면 기본 SVG(Rocks 로고)다. 에디터를 닫을 때 `<이름>.png`가 없으면 활성 레벨 viewport를 192×192 가운데 정사각으로 잘라 `Saved/AutoScreenshot.png`에 쓴다(UE `CaptureProjectThumbnail`) | 썸네일 없음 — 타일이 모두 같은 그림이라 구분이 어렵다 | 권장안 |
| STD265 | **New Project는 Project Browser 창의 만들기 모드다(UE `SProjectDialog` — 30.7절 후속을 당긴다).** 템플릿 고르기(`Templates/Game/*`), 프로젝트 이름, 위치(폴더 대화상자)와 "Create" 단추다. 만들기는 SDK 도구 `new-project`를 자식 프로세스로 돌린다(STD124 다시 빌드와 같은 실행 기반). 성공하면 최근 목록에 넣고 STD119로 연다. 실패하면 출력 로그 대화상자를 보인다(UE `SOutputLogDialog` "Create Project"). File 메뉴에 "New Project..."를 더한다(UE File › New Project) | 빌드 CLI만 — 사람이 쓰는 기본 조작이 빠진다 | 권장안 |
| STD388 | **Project Browser 창은 하나이고 모드가 둘이다.** 다른 모드로 열면 지금 창을 닫고 새 모드로 연다(43.4.3 1) | UE처럼 열린 창을 앞으로만 가져오기 — New Project를 눌렀는데 Open Project 창이 남는다. 창 둘 — UE는 하나다 | 권장안 |
| STD389 | **만든 위치는 셸 사용자 파일이 기억한다**(`CreatedProjectPaths.json`, 43.4.3 5) | Editor Preferences 사용자 층(UE `UEditorSettings`) — 홈 창은 프로젝트별 사용자 층이 없다 | 권장안 |
| STD390 | **만들기는 만들기 → 빌드 → 열기를 창 안에서 비동기로 한다**(43.4.3 6) | UE처럼 UI를 막는 진행 창 — 처음 빌드는 몇 분이 걸려 취소와 진행 줄이 필요하다. 만들고 바로 열기 — 열자마자 모듈이 없다는 다시 빌드 창(STD124)이 뜬다 | 권장안 |
| STD266 | **프로젝트를 연 주 창에도 Home 탭을 둔다(UE `FixLayoutLoadingPrimaryArea`).** 주 영역의 0번 메이저 탭이고 LevelEditor 앞이다. 잠겨 있어 닫거나 옮기지 못하고 아이콘만 보인다. 내용은 홈 화면과 같다(왼쪽 열·Recent Projects·Load on Startup). 배치 파일에는 적지 않는다(43.4.4 1). 세부는 STD392–STD394다 | 홈 창에만 두기 — 프로젝트를 연 뒤 다른 최근 프로젝트로 가는 길이 메뉴뿐이다 | 권장안 |

| STD392 | **주 창 내용은 메이저 탭 줄이 담는다.** 탭 둘(Home, 레벨)이 고정된 도킹 영역(`DockTabMode::Fixed`)이다. 툴바·패널·상태 표시줄은 레벨 탭의 내용이 된다(43.4.4 1) | Home을 패널 영역의 탭으로 — 툴바와 상태 표시줄이 Home 위아래에 남는다. 자체 단추 줄 — 도킹 탭의 모양·키보드·접근성을 한 벌 더 만든다 | 권장안 |
| STD393 | **시작은 언제나 레벨 탭이다**(43.4.4 2) | 마지막에 보던 탭 — 프로젝트를 연 사람이 처음 할 일은 레벨 편집이다. UE도 레벨 탭이 앞에 온다 | 권장안 |
| STD394 | **단축키 목록에 범위 요소를 줄 수 있다.** `Application::AddWindowCommands(목록, 범위)`의 목록은 범위 요소가 창에 보일 때만 키를 받는다(앞에 없는 탭 안이거나 접었거나 숨겼으면 받지 않는다 — 43.4.4 4) | 탭을 바꿀 때마다 목록을 떼고 다시 달기 — 단 순서가 바뀌어 같은 키의 우선이 달라진다. 명령마다 켜짐 조건 — 빠뜨리기 쉽다 | 권장안 |

### 43.3 구조

```text
RocksStrata.exe (위치 인자 없음)
  Launch StartProject
    ├ 건너뛰기 인자(--self-test·--snapshot·--no-recent-project·--run=) → 프로젝트 없음
    ├ AutoLoadProject.txt 경로 있음·.InProgress 없음 → 그 프로젝트로 부트 + .InProgress (STD263)
    └ 그 밖 → 프로젝트 없음
  셸 (첫 프레임 뒤 .InProgress 지움)
    ├ 프로젝트 있음 → 주 창(0번 Home 탭 STD266 + LevelEditor), 파일 있으면 지금 경로로 고쳐 씀
    ├ 프로젝트 없음·사람 없는 실행 → 엔진 전용(STD43, 지금 그대로)
    └ 프로젝트 없음·사람 실행 → 홈 창만(STD259)
         Recent Projects 타일(STD261) · Load on Startup 콤보(STD262)
         New Project·My Projects → Project Browser 창(native child, STD260·STD265)
         고름 → ShellProjectSwitch(STD119) → 끝냄
```

- 모듈 배치:
  - 홈 화면 View(왼쪽 열·타일 줄·콤보)는 EditorFramework(셸, `Private/Home/`)에 둔다. 홈 창과 Home 탭이 같은 View를 담는다.
  - Project Browser 창은 지금 `ProjectsWindow`다. owner를 주 창 또는 홈 창으로 받게 하고 만들기 모드를 더한다(ST7f3).
  - 자동 로드 파일 읽기는 Launch, 쓰기는 EditorFramework다. 읽기·쓰기 규칙은 Projects 모듈의 함수 하나로 두어 양쪽이 같은 규칙을 쓴다(43.4.2 1).
  - `new-project` 실행(자식 프로세스·출력 수집)은 EditorBackend의 다시 빌드 실행 옆에 둔다.
- 셸 시작 분기: 홈 창 경로는 주 창 경로보다 앞에서 갈린다. 홈 창에 필요한 것(창 집합·렌더러·글꼴·아이콘·최근 목록·프로젝트 바꾸기)만 만든다. 에셋·레벨·Tryout·패널은 만들지 않는다.

### 43.4 세부

단계마다 구현 전에 덧붙인다(ST7f1부터).

#### 43.4.1 ST7f1 홈 창

UE 값의 출처는 `Editor/MainFrame/Private/HomeScreen/SHomeScreen.cpp`(아래 "SHomeScreen"), `Editor/EditorStyle/Private/StarshipStyle.cpp`의 `HomeScreen.*`·`ProjectBrowser.*` 스타일(8689–8717행·7449–7499행), `Editor/GameProjectGeneration/Private/SProjectBrowser.cpp`(아래 "SProjectBrowser"), `Editor/MainFrame/Private/MainFrameModule.cpp` `GetRecentProjectListWidget`·`FProjectDialogProvider`이다.

1. **셸 시작 분기(STD259).**
   - `EditorFrameworkModule::RunShell`은 글꼴을 세운 뒤(RunWindows 앞) 홈 경로를 고른다. 조건은 다음 둘 중 하나다.
     - 사람 실행(`!selfTest && !snapshot`)이고 `projectDirectory`가 비었다.
     - `selfTest && homeTest`다(8).
   - 홈 경로는 `RunHome`(`Private/Home/HomeShell.cpp`)이다. 에셋·레벨·Tryout·패널·배치·자동 저장·메뉴 등록부를 만들지 않는다. 장면 렌더 서비스(`ShellSceneRendering`)는 RunShell이 이미 만들었고 홈은 쓰지 않는다.
   - RunWindows와 함께 쓰는 셸 시작 함수(셸 스타일 등록부, 최근 목록 읽기, 레이블 factory, 시작 화면 넘기기)는 `Private/Shell/ShellBoot.h/.cpp`로 옮긴다(이동만, 동작 같음).
   - STD124 다시 빌드 창은 프로젝트 인자가 있는 실행이라 이 분기에 들지 않는다(그대로).
2. **홈 창.**
   - 창: `UiWindowSet`의 primary 창이다(닫으면 Run이 끝난다). 최상위 창(owner 없음, 작업 표시줄 단추), 직접 그린 테두리(못 쓰면 OS 테두리 — 주 창과 같다), 창 아이콘은 주 창과 같다. 주 메뉴 막대는 없다(UE 홈 창도 없다).
   - 크기: 복원 크기 1280×720(UE는 홈 화면이면 `WindowSize`를 정하지 않아 `FRootWindowLocation` 기본 1280×720 — `MainFrameModule.cpp` 284행, `RootWindowLocation.h` 37행), 작업 영역 가운데, 처음 최대화(UE `bInitiallyMaximized`).
   - 처음 최대화는 `platform::WindowDesc::initiallyMaximized`(새 칸, UE `FWindow` `InitiallyMaximized`)다. Win64는 처음 보일 때(생성 때 visible 또는 첫 `ShowAndActivate`) `SW_SHOWMAXIMIZED`로 보인다. 크기 조절·최대화가 꺼진 창과 다른 플랫폼은 무시한다. 사람 없는 실행은 숨긴 창이라 1280×720 그대로 캡처한다.
   - 제목: `Loc("Shell.Home.Title", "Rocks Strata {Version}")`, `Version`은 `build::CurrentEngineVersion()`의 `{주}.{부}`다(UE `HomeScreenDialogTitle` "Unreal Engine {0}").
   - 시작 화면은 주 창과 같이 첫 프레임 뒤 넘긴다(ShowAfterSplash).
   - 알림: RunHome이 `ui::NotificationList`를 만들어 홈 View 위 overlay로 담고 `App().SetNotificationList`로 단 뒤, 셸 알림 서비스(`EditorNotifications`)를 붙인다(주 창은 `BuildShellContent`가 만든 목록 — 같은 규칙). Show Log 동작은 없다(출력 로그 패널이 없다 — 알림은 링크 없이 띄운다). 프로젝트 바꾸기 실패 알림이 보인다.
   - 닫기 guard는 없다(저장할 것이 없다). 창을 닫으면 `ShellExit::Success`다.
3. **홈 화면 View(`Private/Home/HomeView`, STD260).** 아래 수치는 UE 값이다(논리 픽셀).
   - 뿌리: 바탕 `#101014`(SHomeScreen 133행), 가로로 왼쪽 열(폭 288) + 오른쪽 구획(남는 폭).
     - 왼쪽 열 폭: UE는 내용 폭이고 맨 아래 소셜 줄이 그 폭을 정한다. 계산은 여백 46 + 단추 다섯 × (아이콘 20 + `SButton` 기본 내용 여백 4·4 + 칸 여백 4·4) + 여백 46 + GroupBorder 여백 8·8 = 288이다(405–444행, `CreateSocialMediaButtons`). Rocks는 소셜 줄이 없으므로 이 폭으로 고정한다. 내용 폭으로 두면 열이 로고 폭(115)으로 줄어 단추 글이 잘린다(ST7f1 캡처에서 확인).
   - 왼쪽 열: 바탕 `ToolPanel.GroupBorder`(테마 Background), 여백 8. 위에서 아래로:
     - 로고 `Ui/Icons/Common/RocksLogo.svg`를 99×120 안에 맞춘 크기(UE `HomeScreen.UnrealLogo` 99×120), 위아래 여백 32, 가운데.
     - "New Project" 단추: 높이 28(`SectionButtonCheckBoxHeight`), 바깥 여백 (8,0,8,8), 스타일 `HomeScreen.CreateNewProjectButton`(보통·올림·누름 모두 AccentBlue 바탕 반경 4, 전경 검정, 여백 (0,4)). 내용은 가운데 `PlusCircle` 16(검정) + 간격 8 + 글 Regular 11(`HomeScreen.Font.NewAndCreateButton`).
       - 누르면 Project Browser 창을 만들기 모드로 연다(43.4.3). 툴팁은 "Creates a new project from a template"다.
     - "My Projects" 단추: 높이 28, 바깥 여백 (8,0,8,0), 스타일 `HomeScreen.MyFolderButton`(보통 DropdownOutline 바탕, 올림 Hover 바탕, 누름 DropdownOutline 바탕, 모두 반경 4·테두리 없음, 전경 흰색, 여백 (0,4)). 내용은 가운데 `FolderOpen` 16 + 간격 8 + Regular 11. 누르면 Project Browser 창을 연다(4).
     - 구획 체크 행은 두지 않는다. UE는 구획 체크박스를 웹 링크(`SectionLinks`)가 있을 때만 보이고(SHomeScreen 757행), Rocks에는 웹 구획이 없다. 오른쪽은 늘 Recent Projects다(UE 선택 None일 때와 같다 — 458행).
     - 맨 아래(남는 높이의 바닥): "Load on Startup" 글과 콤보는 ST7f2가 더한다.
   - 오른쪽 구획: 머리 블록(아래 여백 24) 안이 가로 0.125 / 0.75 / 0.125 칸이다(가운데만 내용). 가운데는 세로로
     - 머리 줄(여백 (0,64,0,48)): 왼쪽 "Recent Projects"(Bold 18 `HomeScreen.Font.RecentProject`, 흰색, 오른쪽 여백 8), 오른쪽 "See all projects" 단추. 스타일 `HomeScreen.SeeAllProjectsButton`은 보통 투명·`#565659` 1 px 테두리 반경 8, 올림·누름 `#404044` 바탕·흰 1 px 테두리, 전경 보통 `#EDEDED`·올림·누름 흰색, 여백 (0,4)다. 위젯 내용 여백 (16,8)이 더해져 실제 (16,12)다(UE `SButton` 여백 합 — `SButton.cpp` 195–199행). 글은 Bold 12다. 누르면 My Projects와 같다.
     - 타일 판: 바탕 `#FFFFFF0D` 반경 16, White25 1 px 테두리(`HomeScreen.RecentProjects.Background`), 안 여백 24, 경계에서 자른다. 안은 타일 줄(6)이고 UE `GetRecentProjectListWidget`과 같이 여백 8, 높이 172다.
   - 오른쪽 구획의 남는 높이는 빈 바탕이다(UE는 웹 구획 자리 — 11장 차이표).
   - 글꼴: 기본 Regular 12, 굵게 Bold 12(`HomeScreen.Font.DefaultSize`·`DefaultBoldSize`).
   - 색과 단추 스타일은 StrataStyle에 `HomeScreen.*` 키로 등록한다(UE 키 이름 — 테마 한곳에서 고친다).
4. **Project Browser 창.** My Projects·See all projects는 `ProjectsWindow::Open`이다. owner는 홈 창이다(`Attach(windows, homeWindow)` — 지금 API 그대로, 30장 STD126 개정). 이미 열려 있으면 앞으로 가져와 깜박인다(그대로).
5. **프로젝트 바꾸기.**
   - 홈은 `ShellProjectSwitch`를 저장 물음 없이 쓴다. 생성자의 `ShellExitPrompts&`를 `ShellExitPrompts*`로 바꾼다. null이면 SwitchTo·Restart는 묻지 않고 바로 띄우고, CloseForRelaunch는 확인 표지 없이 홈 창 닫기만 요청한다(물을 레벨·에셋이 없다).
   - 지금 프로젝트는 없다(`currentDescriptor` 빈 값 — 어떤 타일도 "지금 프로젝트"가 아니다).
   - 최근 목록은 RunWindows와 같은 파일을 읽는다(`<UserData>/RocksStrata/RecentProjects.json`). 사람 없는 실행은 읽지 않고 8의 시험 목록을 쓴다.
   - **판이 다른 프로젝트**(UE `SProjectBrowser::OpenProject` 943–960행): 기술자의 엔진 주.부가 이 빌드보다 새로우면 열지 않는다. Warning과 실패 알림 "Unable to open this project, as it was made with a newer version of Rocks"를 남긴다(UE는 메시지 대화상자 — Rocks는 알림, 11장 차이표). 오래된 판은 그대로 연다(Rocks에는 프로젝트 변환이 없다 — 판 확인과 STD124 다시 빌드는 열린 프로세스가 한다). 기술자를 읽지 못하면("?") 그대로 SwitchTo에 맡긴다(새 프로세스가 원인을 남긴다).
6. **타일 줄(`Private/Home/HomeTiles` — 타일 `HomeTile`, 행 원본 `HomeTileSource`, STD261).**
   - `ui::TileView`, 타일 폭 111·높이 162 고정(UE `ProjectTileWidth`+9 · `ProjectTileHeight`+9, `SetTileWidth(111, false)`), 한 줄, 스크롤 없음·휠은 넘김(UE embedded: `AllowScrolling` 거짓), 한 개 고르기, 빈 곳 누르기로 고르기를 지우지 않는다(UE `ClearSelectionOnClick(false)`). 목록은 행 바탕을 칠하지 않는다(`SetRowPainting(ListRowPainting::TextColor)` — 행 스타일 `ProjectBrowser.TableRow`는 바탕이 없다). 줄에 다 들어가지 않는 타일은 보이지 않는다(나머지는 See all projects).
   - 처음 묶을 때와 다시 읽을 때 앞서 고른 경로를 되살리고, 없으면 0번을 고른다(UE `FindProjects` 900–907행).
   - 타일(UE `SProjectTile`): 행 여백 2, 그 안 오른쪽·아래 5는 그림자 자리(UE `ProjectTile.DropShadow` 그림 — Rocks에는 그림자 그림이 없어 비운다, 11장 차이표).
     - 그림 칸 102×102: 바탕 `#474747` 위쪽 반경 4, 그림은 칸을 채운다.
     - 이름 칸(여백 3): 이름 Regular 9(칸 안 폭에서 줄바꿈 — 넘치는 줄은 판 라벨 위에서 자른다), 아래 판 라벨 Regular 9(위 여백 4, SubduedForeground). 판 라벨은 이름 길이와 관계없이 이름 칸 맨 아래에 붙는다(UE는 이름 slot이 남는 높이를 채운다).
     - 이름 칸 바탕은 보통 Header, 올림 Hover, 고름 Primary, 고름+올림 PrimaryHover이고 모두 아래쪽 반경 4다.
     - 테두리는 타일 전체를 덮는다(UE overlay): 올림 Hover, 고름 Primary, 고름+올림 PrimaryHover, 1 px 반경 4, 안은 같은 색 투명 변형이다(UE `TransparentHover`·`TransparentPrimary`).
     - 올림·고름이면 이름·라벨이 흰색, 아니면 이름 Foreground·라벨 SubduedForeground다.
   - 그림은 ST7f5 전까지 기본 그림이다(UE `UnrealDefaultThumbnailRounded` — 칸을 채운 둥근 위 모서리 그림). Rocks 기본 그림은 칸 바탕 `#474747`에 Rocks 로고 SVG를 칸 가운데 64×64로 Foreground 색으로 얹는다. UE 기본 그림은 로고가 든 래스터 한 장이고 Rocks는 벡터 로고라 크기를 정해야 한다(11장 차이표).
   - 판 라벨: 기술자를 읽어 엔진 주.부가 이 빌드와 같으면 "Current"(UE `CurrentEngineVersion`), 다르면 `{주}.{부}`, 읽지 못하면 "?"(UE와 같다). 기술자는 목록을 다시 읽을 때 한 번만 읽는다.
   - 없는 경로: 이름·라벨·로고를 White25로 흐리게, 라벨 "?", 열지 못한다. UE는 없는 프로젝트를 나열하지 않는다(SProjectBrowser 760행) — STD261의 Rocks 규칙이라 11장 차이표에 넣는다.
   - 툴팁(UE `MakeProjectToolTip` 583–636행의 내용, 모양은 Rocks 공용 툴팁): 모든 툴팁이 같은 모양이라(활성 "ToolTip" 스타일 — UiToolkit 9.1절 UW4t) UE의 검정 바탕·GroupBorder 두 칸 대신 공용 짠 툴팁(`ui::ToolTip` 제목·설명)을 쓴다(11장 차이표).
     - 제목: 프로젝트 이름.
     - 설명: "Description: …"·"Path: …"·"Engine: …" 줄이다(Engine 값은 판 라벨, 기술자를 읽지 못하면 "Unknown").
     - Description은 기술자 `Description()`이고, 비거나 읽지 못하면 그 줄을 뺀다. 없는 경로는 끝 줄 "Status: The project file no longer exists"를 더한다.
     - UE의 대상 플랫폼 아이콘 줄은 Rocks 기술자에 대상 플랫폼이 없어 뺀다(11장 차이표).
   - 조작:
     - 두 번 누르기·Enter는 연다(없는 경로는 아무것도 하지 않는다). 화살표는 고르기를 옮긴다(TileView 기본). F5는 목록을 다시 읽는다(UE `OnKeyDown` 922–926행).
     - 오른쪽 클릭은 그 타일을 고르고 메뉴를 연다. 메뉴 구획 머리는 프로젝트 이름이다(UE 669–671행).
     - 메뉴 항목 "Show in Explorer"(툴팁 "Finds this project on disk")는 `platform::RevealInFileManager`다. 없는 경로에서는 꺼진다. 실패는 Warning이다(이 함수가 없는 플랫폼은 Unsupported — 에셋 브라우저·설정 화면의 같은 메뉴와 같다, 편집기 코드에 플랫폼 갈래를 두지 않는다). macOS 문구 "Show in Finder"는 Mac 확인 단계에서 편집기 전체 메뉴와 함께 바꾼다.
     - 메뉴 항목 "Remove from List"는 목록에서 빼고 저장한다(Projects 창과 같은 규칙, 실패는 Warning).
   - 빈 목록: 판 안 가운데 "You don't have any projects yet :("(UE `NoProjects`, 위아래 여백 25).
   - 목록이 Project Browser 창에서 바뀌면(Remove from List) 홈 타일도 다시 읽는다. 홈 View는 프레임마다 `RecentProjects::Generation`을 보고 바뀌었을 때만 다시 묶는다.
7. **키 초점.** 홈 창이 열리면 타일 줄에 초점을 둔다(키보드만으로 고르고 연다). 목록이 비면 My Projects 단추다.
8. **self-test `--home-test`(43.5절).**
   - `EditorShellArgs::homeTest`, 인자 `--home-test`다(Main이 넘기기만 한다). `--self-test`와 함께만 쓴다(없으면 RunShell이 장치를 만들기 전에 Error와 InvalidArguments로 끝낸다).
   - 창 캡처 도우미(프레임 그리기·캡처·PPM 쓰기 — 셸 self-test 익명 함수)는 `Private/Shell/ShellCapture.h/.cpp`로 옮겨 셸 self-test와 함께 쓴다(이동만, 이름 `CaptureShellWindow`·`WriteShellCapture`).
   - RunHome이 self-test 프로젝트를 직접 준비하고(`PrepareSelfTestProject`) 최근 목록 폴더 `Saved/RocksStrata/SelfTestProject/Recent`에 기술자 둘(있는 self-test 기술자, 없는 기술자)을 넣는다. self-test 기술자 판 `"0.1"`은 엔진 0.1.0과 같아 "Current"다.
   - RunHome은 self-test에서 `ShellProjectSwitch`에 빈 실행 파일 경로를 준다(`CanSwitch` 거짓 — 시험의 Enter·두 번 누르기가 프로세스를 띄우지 않는다).
   - 본다:
     - 창 집합의 창이 홈 창 하나(primary)이고 홈 View를 담는다(주 창 재료를 만들지 않는 경로인지는 창 수와 primary 내용으로 판정한다).
     - 제목, 타일 둘(첫째 있음·"Current"·처음 고름, 둘째 없음·흐림·"?"), New Project 켜짐(ST7f3 — 창은 43.4.3 10이 본다).
     - 열기는 `CanSwitch`가 거짓이라 아무것도 띄우지 않는다.
     - My Projects가 Project Browser 창을 연다(창 수 +1, owner 홈 창). Escape로 닫는다.
     - 문맥 메뉴가 열린다. 없는 경로 타일은 열기·Show in Explorer가 꺼진다. 두 타일 모두 툴팁을 만든다.
     - 둘째 타일 Remove from List 뒤 타일 하나, 다 빼면 빈 목록 문구.
   - 캡처 `HomeWindow.ppm`(타일 둘 상태)과 `HomeWindowEmpty.ppm`(빈 목록)을 쓴다.
9. **다른 장 개정(43.6절 중 ST7f1 몫).**
   - 22장 STD43: 비면 엔진 전용은 사람 없는 실행만이고, 사람 실행은 STD259 홈 창이다.
   - 30장: STD119 "엔진 전용 시작도 그대로" → 홈 창(STD259). STD126: 엔진 전용 사람 실행이 Open Project 창을 여는 문장을 지우고 owner가 홈 창일 수 있음을 더한다.
   - 11장 차이표: 홈 화면 웹 구획 없음(구획 체크 행 없음·오른쪽 아래 빈 바탕), 타일 그림자 그림 없음, 기본 그림, 없는 경로 타일, 툴팁 모양(공용 툴팁·플랫폼 줄 없음), 새 판 프로젝트 알림.
   - 09장 ST7 행에 ST7f를 더한다.

#### 43.4.2 ST7f2 시작 시 로드

1. **파일 다루기는 Projects 모듈이다**(`Projects/AutoLoadProject.h`). Launch와 EditorFramework가 함께 의존하는 가장 낮은 모듈이라서다. 읽기는 파일이 있었는지와 기술자 경로를 준다. 64 KiB를 넘거나, UTF-8이 아니거나, 여러 줄이거나, NUL이 있으면 우리 파일이 아니다(오류). 쓰기는 원자 교체다. 진행 표지는 `<파일>.InProgress` 빈 파일이다.
2. **Launch 결정 순서**(`ChooseAutoLoadProject`): 건너뛰기 인자 → 파일 없음·빈 파일 → 틀린 파일(Warning) → 표지 있음(Warning, 건너뜀) → 기술자를 읽지 못함(Warning) → 표지를 쓰고 그 프로젝트로 부트. 앞 다섯은 모두 프로젝트 없이 부트한다.
   - 건너뛰기 인자는 온 글자가 같아야 한다. `=`로 끝나는 것은 값이 붙는 옵션의 머리라 접두로 견준다. Strata는 `--self-test`·`--snapshot`·`--no-recent-project`·`--run=`이다(명령 모드는 사람의 설정에 따라 다른 프로젝트를 열면 안 된다).
   - 기술자는 읽혔지만 플러그인 해석 등이 실패하면 Error 뒤 프로젝트 없이 부트한다. 사람이 준 위치 인자처럼 종료 코드 12로 끝내지 않는다.
3. **설정 객체 `StartupProject`(EditorFramework 공개)**를 셸 실행마다 하나 둔다. 홈 창과 패널(`PanelContext::startupProject`)이 같이 쓴다.
   - 사람 없는 실행은 파일에 붙지 않는다. 값은 메모리에만 있다.
   - 내용이 틀린 파일도 "있는" 것이므로 Most Recent Project다. 다음에 연 프로젝트가 고쳐 쓴다.
   - 파일을 읽지 못하면(권한 등) 콤보를 끈다. 모르는 파일을 덮어쓰지 않는다.
   - 바꾸기가 실패하면 Warning을 남기고 콤보를 앞 값으로 되돌리며 알림을 띄운다. 되돌리기 화살표도 같다.
4. **콤보는 하나를 두 곳이 쓴다**(`MakeStartupProjectCombo`). 항목은 "Home Panel"·"Most Recent Project"다. 지금 값은 목록에서 고른 행으로 보인다(UE는 체크 아이콘).
   - 홈 창: 왼쪽 열 남는 높이의 바닥이다. 글 12, 좌우 여백 16, 콤보 위 8·아래 36, 모양 `HomeScreen.ComboButton`(바탕 #FFFFFF0D, 테두리 #FFFFFF59 1 px, 반경 6, 단추 여백 (12,4), 내용 여백 (0,2)), 목록은 콤보 위로 펼친다.
   - Editor Preferences › Loading & Saving › Startup: 사용자 정의 행 "Load on Startup"이다. 되돌리기 화살표는 Home Panel로 돌린다. 설정 보기는 절마다 같은 대리 형식을 쓰므로, 보이는 절이 `LoadingSavingSettings`일 때만 행을 더한다(보기 하나에만 거는 인스턴스 배치).
5. **첫 화면**: 셸은 첫 프레임을 그린 뒤(시작 화면이 있으면 넘긴 뒤) 표지를 지운다. 홈 창과 주 창이 같다. 자동 로드 파일을 읽지 못한 실행과 게임 모듈을 붙이지 못한 실행도 지운다. 게임 모듈을 붙이지 못한 실행은 그 프로젝트를 다음 시작 프로젝트로 저절로 쓰지 않는다. 그 실행에서 사람이 Most Recent Project를 고르면 지금 프로젝트를 쓴다.
6. **다시 띄우기**: 자동 로드로 연 프로젝트는 위치 인자가 없다. Restart Now와 다시 빌드 창은 지금 기술자를 인자에 더해 띄운다. 그 사이 Home Panel로 바꿔도 같은 프로젝트가 다시 열린다.

#### 43.4.3 ST7f3 New Project

UE 기준은 `SProjectDialog`(`GameProjectGeneration/Private/SProjectDialog.cpp`)의 만들기 모드와 `FMainFrameActionCallbacks::NewProject(false, true)`다. STD265의 세부다.

1. **창(STD388).** `ProjectsWindow` 하나가 두 모드를 갖는다(UE `CreateProjectBrowserWindow` — 제목만 다른 같은 창). 만들기 모드의 제목은 "New Project", 크기는 1206×822(`GetProjectBrowserWindowSize`), 가장 작은 크기는 900×640이고 최소화·최대화 단추가 없다. 열기 모드는 지금 크기 그대로다. 가장 작은 크기는 `platform::WindowDesc::minimumWidth`·`minimumHeight`(논리 픽셀, 0이면 없음)로 준다.
   - 다른 모드의 창이 열려 있으면 그 창을 닫고 다음 갱신에서 새 모드로 연다. UE는 모드와 상관없이 열린 창을 앞으로 가져오기만 해서 New Project를 눌러도 Open Project 창이 남는다(차이표).
   - 프로젝트를 만드는 동안에는 모드를 바꾸지 않고 앞으로만 가져온다.
2. **배치(`NewProjectView`).** 바탕은 테마 Panel, 여백은 (16,8)이다.
   - 위 구획(남는 높이, 아래 여백 12)은 왼쪽부터 분류 열 304 폭, 간격 11, 템플릿 타일(남는 폭), 세로 구분선 2, 왼쪽 여백 8을 둔 세부 열 400 폭이다.
   - 분류 열은 테마 Recessed 둥근 상자(반경 4)이고 항목은 304×104다. 항목에는 그림(안 여백 2)이 있고 왼쪽 아래 (18,8)에 대문자 이름이 있다(글자는 HeadingExtraSmall, 흰색 90%). 고른 항목과 마우스를 올린 항목은 타일과 같은 테두리를 그린다.
   - 템플릿 타일은 홈 화면 타일(`HomeTile`)을 그대로 쓴다. 칸 111×162, 그림 칸 102, 그림 64로 UE 값이 같다. 판 라벨이 없으므로 그 줄과 위 여백도 없고, 이름이 이름 칸 높이를 모두 쓴다(UE `STemplateTile`). 그림은 템플릿이 준다. 이름은 대소문자 경계에서도 줄을 바꾼다.
   - 세부 열은 미리 보기 그림 400×200(아래 여백 15), 이름(HeadingExtraSmall 흰색, 아래 여백 10), 설명(폭 350 줄바꿈, 스크롤)이다.
   - 아래 구획은 위에 가로 구분선 2(창 폭 전체)를 두고 높이 145다. 여백 (25,36,0,0) 뒤 한 줄에 "Project Location" 칸 595, 폴더 단추, "Project Name" 칸 275를 둔다. 위치 칸 아래 8에 오류 상자(`NoticeBox` Error)를 둔다. 상자 안 여백은 좌우 8·위아래 4다(UE는 (8,4,4,4)라 글 끝이 테두리에 붙어 보인다 — 오른쪽만 왼쪽과 같게 넓혔다). 맨 아래 오른쪽은 상태 글·전체 오류 상자·"Create"(주 단추)·"Cancel"이다.
   - 창이 좁으면 위치 칸이 줄어든다. UE는 고정 폭 595라 900 폭에서 이름 칸이 잘린다(차이표).
3. **템플릿 찾기(`FindProjectTemplates` — EditorBackend).** `<엔진 폴더>/../Templates/Game/*` 중 `Template.json`이 있는 폴더다(소스 저장소와 설치 SDK의 자리가 같다). 폴더마다 다음을 읽는다.
   - `templateName`, `description`, 선택 칸 `displayName`(없으면 `templateName`), `category`(없으면 "Games" — UE `DefaultCategoryName`), `sortKey`(없으면 폴더 이름). 선택 칸은 [프로젝트 파일](../ProjectFiles.ko.md) 11.2절에 더하고 `Rocks.Build.Cli`의 읽기도 받는다.
   - 그림은 `Media/<templateName>.svg`(타일)와 `Media/<templateName>_Preview.svg`(미리 보기)다(UE `Media/<이름>.png`·`_Preview.png`). 없으면 Rocks 로고와 빈 칸이다. `Media`는 `ignore`에 넣어 새 프로젝트로 복사하지 않는다.
   - 읽지 못한 템플릿은 Warning을 남기고 뺀다. 하나도 없으면 전체 오류 "No project templates were found"를 보이고 Create를 끈다.
   - 분류는 템플릿이 쓴 이름의 모음이다(이름 순). 대소문자만 다른 이름은 한 분류다. 분류 그림은 에디터 아이콘 `Projects/Category<이름>`이고 없으면 `Projects/CategoryDefault`다(UE `CustomTemplate_2x`).
4. **이름과 위치 검사(`CheckNewProject` — EditorBackend).** 글자가 바뀔 때와 1초마다 본다(UE active timer 1.0). 아래 순서로 첫 문제 하나를 알린다.

   | 문제 | 문구 |
   |---|---|
   | 위치가 빔·절대 경로 아님·쓸 수 없는 폴더 이름(Windows는 빈칸이나 점으로 끝나는 이름도) | The folder path is invalid |
   | 이름이 빔 | You must specify a project name. |
   | 이름에 빈칸 | Project names may not contain a space. |
   | 첫 글자가 대문자 영문이 아님 | Project names must begin with an uppercase letter. |
   | 영문·숫자·`_` 밖의 글자 | Project names may not contain the following characters: {Characters} |
   | 3자보다 짧음 / 32자보다 긺 | Project names must be {Min} to {Max} characters long. |
   | 엔진·C++·Windows가 쓰는 이름 | The name {Name} is reserved. Please choose a different name. |
   | 템플릿 이름을 담음 | Project names may not contain the template name {Template}. |
   | 경로가 너무 긺 | A project's path must not be longer than {Max} characters. |
   | 엔진 폴더 안 | Project cannot be saved under the Engine folder. Please choose a different directory. |
   | 설치 SDK 안 | Project cannot be saved under the Rocks SDK folder. Please choose a different directory. |
   | 폴더가 있고 비어 있지 않음 | Project cannot be saved in a folder with existing files. Please choose a different directory/project name. |

   위치는 앞뒤 빈칸을 뺀 글이다. 칸에는 플랫폼의 구분자(Windows `\`)로 보이고(UE `MakePlatformFilename`), 만들 때 '.'과 '..'을 풀어 `/` 구분으로 쓴다. Windows는 이름 끝의 빈칸과 점을 없앤 폴더를 만들어 검사한 폴더와 달라지므로 거부한다.

   이름 규칙은 `new-project` 명령의 규칙([프로젝트 파일](../ProjectFiles.ko.md) 11.3절)이다. SDK 모듈 이름과 겹치는지는 명령이 마지막에 보고 실패 창에 까닭을 보인다.
5. **처음 값(STD389).** 위치는 앞서 만든 위치 가운데 아직 있는 첫 폴더다(UE `CreatedProjectPaths`). 없으면 `<문서 폴더>/Rocks Projects`다(UE `<문서>/Unreal Projects`). 폴더가 없으면 만들 때 생긴다. 창을 열기만 해서는 만들지 않는다(차이표). 문서 폴더는 `platform::StandardDirectory::Documents`를 새로 둔다(Windows `FOLDERID_Documents`, macOS `~/Documents`). `GetStandardDirectory`가 없는 플랫폼(Linux)에서는 위치 칸이 빈 채로 열린다. 폴더 단추의 대화상자는 위치에서 위로 올라가며 처음 있는 폴더에서 연다. 이름은 `MyProject`이고 쓸 수 없으면 2부터 999까지 뒤에 붙인다.
   - 만든 위치는 `<UserData>/RocksStrata/CreatedProjectPaths.json`에 최근 순으로 최대 10개를 둔다. 파일 읽기·쓰기 규칙은 최근 목록과 같다(STD125).
6. **만들기(`NewProjectJob`, STD390).** 도구를 자식 프로세스로 차례로 돌린다. 실행 기반은 다시 빌드(STD124)와 같은 `ProjectRebuild`다.
   1. `new-project --sdk <SDK> --template <폴더> --name <이름> --destination <위치> --projectfiles off`. 상태 글은 "Creating project..."다. 성공하면 최근 목록과 만든 위치에 넣는다.
   2. Windows에서는 `projectfiles --sdk <SDK> --project <폴더>`로 Visual Studio 프로젝트 파일을 만든다. 상태 글은 "Generating project files..."다. 만들기와 나눈 까닭은 이 단계가 실패하거나 취소돼도 프로젝트가 온전하기 때문이다. 한 명령이면 만든 프로젝트가 폴더에만 남고 목록에는 없게 된다.
   3. `game`으로 Editor 타깃을 지금 도는 Strata의 구성으로 빌드한다. 상태 글은 "Building {Name}..."와 마지막 출력 줄이다(UE 설치 엔진 `BuildCodeProject`).
   4. 성공하면 STD119로 연다.
   - 도는 동안 입력 칸·목록·Create가 꺼지고 Cancel과 창 닫기는 취소다. 취소한 도구가 끝난 뒤 창을 닫는다. 만들기를 취소하면 명령이 만든 파일과 폴더를 지운다. 뒤 단계를 취소하면 프로젝트는 남고 최근 목록에서 열 수 있다. 도구가 취소를 보기 전에 일을 마쳐도 취소이고, 다음 단계로 가거나 프로젝트를 바꾸지 않는다.
   - 만드는 중에 에디터를 끝내면 도구를 취소하고 최대 5초 기다린다. 그사이 다 만든 프로젝트는 최근 목록에 넣는다. 도구가 그래도 돌면 폴더 경로를 Warning에 남기고 끝낸다.
   - 실패하면 "Create Project" 창(UE `SOutputLogDialog`)에 까닭과 도구 출력 전체(뒤에서부터 최대 64 KiB, 고르고 복사할 수 있는 읽기 전용 칸, 800×400)를 보인다. UE 창은 글에 맞춰 커지지만 이 창은 크기가 고정이다. 프로젝트 파일 만들기나 빌드가 실패한 프로젝트는 최근 목록에 남는다.
7. **만들 수 없는 실행.** 명령은 설치 SDK의 것이다. 엔진 저장소에서 빌드한 Strata는 SDK가 없으므로 전체 오류 "Creating a project needs an installed Rocks SDK. This editor was started from the engine source."를 보이고 Create를 끈다. 창·템플릿·검사는 그대로 쓴다. UE는 C++ 템플릿에 컴파일러가 없을 때 같은 자리에 오류를 보인다.
8. **부르는 곳.** 홈 화면 "New Project"(주 단추를 켠다), File › "New Project..."(Open Project... 앞 — UE 순서)다. 언제나 켜져 있다.
9. **UE에서 뺀 것(차이표).** BLUEPRINT/C++ 고르기(Rocks 템플릿은 모두 C++ 모듈과 Sparks를 함께 쓴다), Target Platform·Quality Preset·Variant(그 설정이 Rocks에 없다), 플러그인 템플릿, IDE 설치 안내다.
10. **self-test.** 홈 창과 주 창에서 New Project를 열어 템플릿 하나 이상, 기본 이름, 이름 규칙 문구, SDK 없는 실행의 오류와 꺼진 Create를 보고 `NewProjectWindow.ppm`을 쓴다. 만드는 중과 실패 창은 주 창에서만 가짜 도구로 `NewProjectBusy.ppm`·`NewProjectFailed.ppm`을 쓴다. 창 모드 바꾸기도 본다.

#### 43.4.4 ST7f4 주 창 Home 탭

UE 기준은 `FTabManager`의 `FixLayoutLoadingPrimaryArea`(`Runtime/Slate/Private/Framework/Docking/TabManager.cpp`)와 `FMainFrameModule::SpawnHomeScreenWindow`(`Editor/MainFrame/Private/MainFrameModule.cpp` 1237행)다. STD266의 세부다.

1. **메이저 탭 줄(`Private/Shell/ShellMajorTabs`, STD392).** 제목 막대 바로 아래에 탭 줄 하나가 있다.
   - 첫 탭은 왼쪽 57에서 시작한다. 그 앞은 제목 막대와 탭 줄에 걸친 45×45 앱 아이콘의 자리다(UiToolkit 19.6절).
   - 0번은 Home이다. 아이콘만 보이고 닫지 못한다. 폭은 32다(UE `MaxTabSizeNoNameCantCloseWidth`). 이름 "Home"은 툴팁과 접근 이름으로 보인다.
   - 1번은 레벨이다. 아이콘은 레벨 에셋 아이콘이고, 이름은 열린 레벨의 파일 이름이다. 저장하지 않은 편집이 있으면 끝에 `*`가 붙는다(UE `SLevelEditor::GetTabTitle`·`GetTabSuffix`). 열린 레벨이 없으면 "Level Editor"다. 닫지 못한다. UE의 레벨 탭도 주 창에서는 닫기 단추가 없다.
   - 두 탭은 끌지 못하고 순서가 바뀌지 않는다. 그래서 배치 파일(20장)에 적지 않고 `ShellLayoutVersion`도 그대로다.
   - 레벨 탭 내용은 지금의 툴바·독 영역·서랍·상태 표시줄이다. 앞에 있는 탭의 내용만 트리에 있다.
   - 탭을 바꾸면 내용은 바로 바뀌고, 메뉴 막대·알림 자리·키 초점·Home 화면 만들기는 다음 프레임 맨 앞에서 맞춘다(`ShellMajorTabs::Tick`). 메뉴 항목이 탭을 바꿔도 처리 중인 막대가 사라지지 않는다. 레벨 탭으로 돌아오면 거기서 마지막으로 쓰던 요소가 키 초점을 되받는다.
   - 알림 목록은 탭 줄 위 층이라 두 탭에서 모두 보인다. Home이 앞이면 상태 표시줄 높이만큼 띄우지 않는다.
2. **시작(STD393).** 사람 실행과 사람 없는 실행 모두 레벨 탭으로 시작한다. Home 화면은 처음 앞에 올 때 만든다. 만들지 못하면 Error를 남기고 레벨 탭으로 돌아온다.
3. **Home 내용.** 홈 창과 같은 `HomeView`다. 다른 점은 넷이다.
   - 알림 목록을 갖지 않는다. 주 창의 목록을 쓴다.
   - 타일을 열면 `ShellProjectSwitch`가 저장 물음을 거친다(홈 창은 물음이 없다).
   - 이미 연 프로젝트의 타일을 열면 다시 띄우지 않고 레벨 탭으로 간다. UE는 같은 프로젝트를 다시 띄운다(11장 차이표).
   - 타일은 Home이 앞에 있을 때만 갱신한다. 앞에 올 때마다 목록을 다시 읽는다.
4. **메뉴와 단축키(STD394).**
   - Home이 앞이면 메뉴 막대는 `Shell.HomeMenu`다. UE `HomeScreen.MainMenu`와 같이 File(New Project..., Open Project..., Recent Projects, Exit), Edit(Editor Preferences..., Project Settings...), Help다. 레벨 탭으로 가면 `Shell.MainMenu`로 돌아온다.
   - File·Edit 메뉴는 레벨 항목이 없는 새 메뉴고, 프로젝트·설정 묶음은 같은 등록 함수로 두 메뉴에 단다. Help는 같은 메뉴를 쓴다.
   - 앞에 없는 막대는 가속키(Alt+글자, F10)를 놓는다. `ShellMenuBar::SetShown`이 막대를 빼고 넣는다. 다시 보일 때 등록부에서 새로 짓는다.
   - 레벨·Tryout·Sparks·패널·서랍의 창 단축키는 레벨 탭 내용이 범위다. Home에서 Ctrl+S나 Alt+P를 눌러도 레벨에 닿지 않는다. Element Tree(Ctrl+Shift+W)는 두 탭에서 모두 된다.
5. **레벨 탭이 앞으로 오는 때.** 레벨 쪽에 무언가를 보이는 동작은 레벨 탭을 먼저 앞으로 낸다(UE `FGlobalTabmanager::DrawAttentionToTabManager`).
   - 주 창 배치에 패널을 여는 모든 길(`PanelRegistry`), Reset Layout, 서랍 열기, 에셋 창의 "Browse to Asset", 레벨 열기, Tryout 시작이다.
   - 떠 있는 창에 있는 패널을 앞으로 낼 때는 탭을 바꾸지 않는다.
   - Tryout이 도는 동안 Home으로 가면 게임은 계속 돈다. 게임 화면은 그리지 않는다.
6. **보이지 않는 레벨 화면.** Home이 앞이면 레벨 viewport의 장면 프레임을 보내지 않는다. 다른 탭에 가린 viewport와 같은 규칙이다.
7. **툴킷(`ToolElements`).**
   - `DockTabLook`(`DockManager` 생성자 인자): 영역의 탭 모양을 고른다. 기본 `Panel`은 "Docking.Tab"이고 `Major`는 "Docking.MajorTab"이다. 탭 머리·탭 줄 높이·간격·바탕이 모두 이 스타일을 따른다(UiToolkit 33.26절).
   - `DockManager::SetTabNameHidden(id, hidden)`: 아이콘만 보인다(UE `FTabSpawnerEntry::IsTabNameHidden`). 폭은 닫을 수 없으면 32, 있으면 53이다. 셰이퍼가 있으면 이름을 툴팁으로 보인다.
   - "Docking.MajorTab"(UE `StarshipCoreStyle` 1902–1923행): 앞 탭 Panel(위 반경 4), 올린 탭 Panel 80%, 그 밖은 바탕 없음, 탭 줄·내용 바탕 Background, 여백 (4, 4, 10, 4), 간격 2, 최대 210×50이다. 글자는 Foreground이고 앞 탭·올린 탭은 White다.
   - 탭 줄의 탭 사이는 비어 있고, 줄 바탕은 제목 막대와 같은 색이라 이어져 보인다(UE는 제목 막대 안에 탭을 그린다).
8. **self-test.** 레벨 탭으로 시작하는지, Home 탭을 눌러 홈 화면·메뉴 셋·꺼진 단축키(Ctrl+N)를 보고 `HomeTab.ppm`을 쓴다(`RunHomeTabSelfTest`). Output Log를 열면 레벨 탭으로 돌아오는지, 단축키가 다시 듣는지 보고 `HomeTabLevel.ppm`을 쓴다. 레벨을 고치면 탭 이름에 `*`가 붙는지는 새 레벨을 만든 검사 안에서 본다(`RunLevelTabTitleSelfTest`). 가려진 viewport가 프레임을 보내지 않는 것은 단위 시험(`EditorViewportViewTests`)이 본다.
9. **단위 시험.** `ShellMajorTabsTests`(시작 탭, Home 한 번 만들기, 만들기 실패, 알림 자리, 초점, 탭 이름, 메뉴 막대), `ShellMenuBar_HiddenBarRebuildsWhenShown`, `ShellExtensionsTests`의 창 명령 범위, `PanelRegistry_OpeningAPanelRevealsItsArea`, `ToolElements_DockWindowSkipsHiddenAreas`.

#### 43.4.5 ST7f5 프로젝트 썸네일

UE 기준은 `GetThumbnailForProject`(`SProjectBrowser.cpp` 730행), `FMainFrameHandler::ShutDownEditor`(`MainFrameHandler.cpp` 159행), `UThumbnailManager::CaptureProjectThumbnail`(`ThumbnailManager.cpp` 325행)이다. STD264의 세부다.

1. **그림 파일.** 기술자 옆의 `<이름>.png`가 먼저고, 없으면 `Saved/AutoScreenshot.png`다. 둘 다 없으면 지금의 기본 그림(Rocks 로고)이다. `<이름>`은 기술자 파일 이름에서 확장자를 뺀 것이다.
2. **찍기.** 주 창 닫기 guard가 닫기를 받아들일 때 한 번 찍는다(닫기와 다른 프로젝트로 바꾸기 모두). 셸 루프가 끝난 뒤에는 떠 있는 창의 viewport가 이미 닫혀 늦다. UE도 `ShutDownEditor`에서 창을 부수기 전에 찍는다.
   - 대상은 지금 레벨 viewport(마지막으로 누른 것, 없으면 먼저 열린 것)의 렌더 타깃이다. 화면을 새로 그리지 않고 마지막에 그린 화소를 읽는다. Home 탭이 앞이어도 마지막 그림이 있다.
   - `<이름>.png`가 있으면 찍지 않는다(UE와 같다).
   - 열린 프로젝트나 레벨이 없거나 viewport가 지금 레벨을 아직 그리지 않았으면 찍지 않고 앞의 파일을 둔다. 렌더 타깃이 있는 것만으로는 그렸는지 알 수 없으므로 viewport가 화면에 보이는 그림(`EditorViewportView::ShownTarget`)만 찍는다. UE는 늘 레벨이 열려 있어 이 경우가 없다.
   - 사람 없는 실행(self-test·snapshot)은 루프를 돌지 않으므로 찍지 않는다. self-test는 같은 함수를 self-test 프로젝트로 직접 부른다.
   - 실패하면 Warning을 남기고 정상으로 끝낸다.
3. **화소.** 짧은 변을 한 변으로 하는 가운데 정사각형을 잘라, 192보다 크면 192×192로 줄인다. 알파는 모두 불투명으로 한다. 줄이기는 선형 색에서 넓이 평균을 낸다. 파일은 임시 파일에 쓰고 바꿔치기한다.
4. **줄이기는 공용이다.** `RasterCodec`에 `ShrinkRgba8`을 둔다(`RasterCodec/RasterResize.h`). 원본의 사각형 하나를 더 작은 그림으로 줄인다. 키우지는 않는다.
5. **보이기(`Private/Home/HomePictures`).** 타일을 다시 묶을 때 파일을 읽어 UI 텍스처로 올린다.
   - 수정 시각과 크기가 같은 파일은 다시 읽지 않는다. 목록에서 빠진 프로젝트의 텍스처는 놓는다.
   - 읽은 그림도 가운데 정사각형으로 잘라 192 이하로 줄인다. UE는 정사각형이 아닌 그림을 늘려 보인다. Rocks는 찌그러뜨리지 않고 자른다(11장 차이표).
   - 깨졌거나 너무 큰 파일(64 MiB 또는 한 변 8192 초과)은 Warning을 한 번 남기고 기본 그림을 보인다.
   - 그림은 그림 칸 전체(102×102)를 채우고 위 모서리만 둥글다(반경 4 — UE `OutlineSettings.CornerRadii`). 텍스처를 곱한 둥근 상자로 그린다(UiToolkit 9장 UW3a). 경로가 없는 타일은 흐리게 보인다.
   - 홈 창과 주 창 Home 탭이 같은 코드를 쓴다. 타일은 Home이 앞에 올 때마다 다시 묶이므로 바뀐 그림도 그때 보인다.
6. **viewport 연결.** `EditorFramework`는 레벨 viewport 패널을 모른다. `ShellExtensions::RegisterActiveViewport`에 LevelEditor가 지금 viewport의 렌더 타깃을 돌려주는 함수를 등록한다. 시점을 돌려주는 함수(`ActiveViewportExtension::camera`, 자료는 공개 `Rendering/SceneViewCamera.h`)도 함께 등록한다. 에이전트의 도구 `view`가 쓴다([EditorAgent 2.9절](../EditorAgent/02-AssistantChat.ko.md)).
7. **시험.**
   - `RasterResizeTests`: 넓이 평균(정수 배·정수 아닌 배), 선형 색 평균, 투명 화소의 색이 섞이지 않음, 부분 사각형, 잘못된 인자.
   - `ProjectPictureTests`: 가운데 자르기, 192 이하는 그대로, 불투명 알파, 파일 고르기 순서, 쓰고 읽기, 깨진 파일.
   - `HomePicturesTests`: 같은 파일은 다시 올리지 않음, 바뀐 파일, 빠진 프로젝트의 텍스처를 놓음, 깨진 파일.
   - self-test: 새 레벨이 열린 채 찍기 함수를 불러 `Saved/AutoScreenshot.png`가 생기는지 보고, Home 탭 타일을 `HomeTabPicture.ppm`에 캡처해 그림 칸의 화소가 파일의 그림과 같은지 견준다(칸 평균).
   - UiDemo self-test: 텍스처를 곱한 둥근 상자의 화소(전체, 뒤집기, uv 일부, 렌더 타깃 그림).

### 43.5 시험

- self-test: 사람 없는 실행에서 홈 창 경로를 강제하는 인자 `--home-test`로 홈 창을 연다.
  - 최근 목록은 30.4절 8과 같이 self-test 프로젝트 안 `Recent` 폴더의 목록을 주입한다(항목: self-test 기술자, 없는 기술자).
  - 캡처 `HomeWindow.ppm`을 본다. 확인 항목은 ST7f1이 제목, 타일 둘, 없는 경로 타일 흐림, 빈 목록 문구, My Projects가 Project Browser 창을 여는지(43.4.1 8)이고, ST7f2가 콤보 값을 더한다.
  - 콤보를 바꿔도 파일을 쓰지 않는다(STD36). 바뀐 값은 메모리에서만 본다.
- 자동 로드: Launch 시험이 일곱 경우에 고른 프로젝트와 로그를 본다.
  - 파일 있음·없음·빈 파일·없는 기술자·읽을 수 없는 기술자·`.InProgress` 있음·건너뛰기 인자
  - 셸 시험은 첫 프레임 뒤 `.InProgress`가 지워지는지, 파일이 고쳐 써지는지 본다.
- Project Browser 만들기 모드: 가짜 launcher로 띄울 명령줄과 실패 출력 대화상자를 본다. 실제 만들기는 통합 시험 한 번이다.
- 화면: 실제 실행에서 홈 창과 Home 탭을 직접 캡처해 UE 5.8 홈 화면과 나란히 비교한다(여백·타일·콤보).

### 43.6 선행·다른 문서

- 22장 STD43: "비면 엔진 전용"을 사람 없는 실행으로 좁히고, 사람 실행은 STD259를 가리킨다.
- 30장:
  - STD119의 "엔진 전용 시작도 그대로"를 STD259로 고친다.
  - STD126: 엔진 전용 사람 실행이 Open Project 창을 여는 문장을 지우고, owner가 홈 창일 수 있음과 만들기 모드(STD265)를 더한다. File › Open Project...는 그대로다.
  - 30.7절: 새 프로젝트 UI 후속을 STD265로 옮긴다.
- 20장 배치: 고정 메이저 탭은 배치 파일에 적지 않는다(43.4.4 1). 바꿀 것이 없다.
- 11장 차이표: Home 탭에서 지금 프로젝트를 여는 동작(43.4.4 3).
- UI 툴킷 33장(도킹): `DockTabLook`·`SetTabNameHidden`·창 명령의 범위(STD394 — 33.26절).
- 11장 차이표: 홈 화면 웹 구획을 뺀 행을 더한다.
- Launch(`Core/Source/Runtime/Launch`): `ApplicationDescription::autoLoadProjectFile`·`autoLoadSkipArguments`(STD263).
- 09장 ST7 행에 ST7f를 더한다.

### 43.7 한계와 후속

- News·Getting Started·Sample Projects·Resources는 Rocks 웹 콘텐츠가 생기면 다시 본다.
- 샘플 프로젝트 내려받기는 범위 밖이다.

### 43.8 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| ST7f1 | 홈 창(STD259·STD260·STD261): 셸 시작 분기, 홈 화면 View, 타일 조작, My Projects·See all projects → Project Browser 창(owner 홈 창), 고르기 → 다시 띄우기. 22·30장 개정 | 인자 없이 실행하면 홈 창만 뜨고, 타일을 두 번 눌러 그 프로젝트로 다시 뜬다. self-test 캡처와 실제 실행 캡처를 UE와 비교한다 |
| ST7f2 | 시작 시 로드(STD262·STD263): 콤보, Editor Preferences 사용자 정의 행, 파일 쓰기, Launch 자동 로드, `.InProgress` | Most Recent Project로 바꾸고 인자 없이 실행하면 그 프로젝트로 바로 뜬다. 실패 표지가 남으면 홈으로 간다 |
| ST7f3 | New Project(STD265·STD388–STD390): Project Browser 만들기 모드, File › New Project... — 코드 끝(2026-12-27, 빌드 전) | 홈 창에서 템플릿·이름·위치를 골라 만들고 그 프로젝트로 뜬다 |
| ST7f4 | 주 창 Home 탭(STD266·STD392–STD394) — 코드 끝(2026-12-27, 빌드 전) | 프로젝트를 연 주 창의 0번 잠긴 탭이 홈 화면이고, 타일로 다른 프로젝트로 바꾼다 |
| ST7f5 | 프로젝트 썸네일(STD264) — 코드 끝(2026-12-27, 빌드 전) | 닫을 때 캡처가 생기고 다음 홈 화면 타일에 보인다 |

### 43.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-19 | 초안: 사용자 보고(홈 패널 먼저, 시작 시 로드 설정), UE 5.8 확인 사실, 결정 STD259–STD264, 단계 ST7f1–ST7f4 |
| 2 | 2026-12-19 | 리뷰 반영: New Project·My Projects는 홈 안 구획이 아니라 Project Browser 창(UE `NewProject`), 프로젝트 주 창의 Home 탭(STD266·ST7f4), 자동 로드 파일 뜻(있음 = Most Recent, Home Panel은 지움)·`LoadAtStartup`은 저장 안 함·기본은 모든 빌드 Home Panel, Launch 조건(`-norecentproject`·`-BUILDMACHINE` — `autoLoadSkipArguments`), `.InProgress`는 모든 시작에서 지움, 자동 로드 기술자 실패는 홈으로, 타일 조작(STD261 — 판 라벨·툴팁·두 번 누르기·키보드·오른쪽 클릭·빈 목록), Editor Preferences 사용자 정의 행, 다른 장 개정 목록, 시험의 목록 주입 |
| 3 | 2026-12-19 | 43.4.1 ST7f1 세부: 셸 시작 분기(RunHome·ShellBoot 이동), 홈 창(primary·복원 1280×720·처음 최대화 `WindowDesc::initiallyMaximized`·제목·알림 목록), 홈 화면 UE 수치(왼쪽 열·단추 스타일·Recent Projects 머리·타일 판, 구획 체크 행 없음), Project Browser owner 홈 창, `ShellProjectSwitch` 저장 물음 없는 바꾸기·새 판 프로젝트 막기, 타일 줄(TileView 111×162·첫 타일 고름·상태 겉모습·판 라벨·UE 툴팁·F5·오른쪽 클릭·빈 목록), 키 초점, self-test `--home-test`. 리뷰 반영: 단추 상태 색(AccentBlue 셋·DropdownOutline 바탕), See all projects 여백 (16,12), 구획 체크 행 제거(STD260), 툴팁 Description(STD261), 복원 크기, self-test 빈 실행 파일 경로, 차이표 항목 |
| 4 | 2026-12-20 | ST7f1 구현 반영: 타일 파일 `HomeTiles`·`HomeTile`·`HomeTileSource`, 이름 줄바꿈은 칸 안 폭, 툴팁은 공용 모양(제목 이름 + Description·Path·Engine 줄 — 11장 차이표), `--home-test` 확인은 RunShell(장치 전), 캡처 도우미 `ShellCapture` 이동, self-test에 문맥 메뉴·꺼진 Show in Explorer·툴팁 검사 |
| 5 | 2026-12-22 | 43.4.2 ST7f2 세부: 파일 다루기는 Projects 모듈, Launch 결정 순서, `--run=`도 건너뜀(접두 견주기), 설정 객체 `StartupProject`와 공용 콤보, 첫 화면 뒤 표지 지우기, 자동 로드 프로젝트의 다시 띄우기 인자 |
| 6 | 2026-12-22 | ST7f2 리뷰 반영: 파일을 읽지 못한 실행도 표지를 지움, 지금 프로젝트 알리기와 쓰기를 나눔(게임 모듈 실패 때 사람이 고르면 씀), 되돌리기 실패도 알림, 파일 규칙은 Projects 모듈 |
| 7 | 2026-12-27 | 43.4.3 ST7f3 세부: 창 모드(STD388), UE 배치 수치, 템플릿 찾기와 `Template.json` 선택 칸, 이름·위치 검사 문구, 만든 위치 기억(STD389), 만들기 → 프로젝트 파일 → 빌드 → 열기(STD390), 소스에서 띄운 Strata의 안내 |
| 8 | 2026-12-27 | 43.4.4 ST7f4 세부: 메이저 탭 줄(STD392), 레벨 탭으로 시작(STD393), Home 메뉴, 창 단축키의 범위(STD394), 레벨 탭을 앞으로 내는 동작, 탭 스타일과 이름 숨김 |
| 9 | 2026-12-27 | ST7f4 구현 반영: 탭 모양은 `DockManager` 생성자 인자 `DockTabLook`, 메뉴·알림·초점은 다음 프레임에 맞춤, self-test와 단위 시험 목록 |
| 10 | 2026-12-27 | 43.4.5 ST7f5 세부: 끝낼 때 지금 레벨 viewport의 마지막 화소를 찍음, 공용 `ShrinkRgba8`, 타일 그림 읽기 `HomePictures`, viewport 연결 `RegisterActiveViewport` |
| 11 | 2026-12-27 | ST7f5 리뷰 반영: 닫기를 받아들일 때 찍음(떠 있는 창의 viewport 포함), 그리지 않은 viewport는 찍지 않음, 타일 그림을 텍스처를 곱한 둥근 상자로 그림, self-test가 타일의 화소를 견줌 |
| 12 | 2026-12-29 | self-test에서 New Project 창의 타일이 묶이지 않아(판 라벨이 빈 Text) 화면이 멈춤: `HomeTile`은 판 라벨이 없으면 그 줄을 접는다. 판 라벨은 UE와 같이 이름 칸 맨 아래에 둠. `HomeTileTests` 추가 |
