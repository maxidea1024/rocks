## 43. 홈 패널(ST7f 상세 설계)

상태: 개정 2(2026-12-19 — 리뷰 반영: New Project·My Projects는 Project Browser 창, 프로젝트 에디터의 Home 탭, 자동 로드 파일 뜻·끄기 조건·표지 지우기를 UE에 맞춤, 타일 조작. 개정 1 초안: 범위·UE 확인·결정·단계). 단계마다 구현 전에 세부 절을 덧붙인다.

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
| STD260 | **홈 화면은 UE `SHomeScreen`에서 웹 구획만 뺀 것이다.** 왼쪽 열은 로고(SVG), "New Project"(주 단추), "My Projects", 구획 "Home", 맨 아래 "Load on Startup" 콤보다. 오른쪽 Home 구획은 "Recent Projects" 타일 줄과 "See all projects"다. New Project·My Projects·See all projects는 UE와 같이 Project Browser 창(STD126 `ProjectsWindow`)을 홈 창의 native child로 연다. New Project는 만들기 모드("New Project" — STD263), 나머지는 열기 모드("Open Project")다. 이미 열려 있으면 앞으로 가져와 깜박인다. 수치(여백·타일 크기·글자)는 UE 값으로 ST7f1 세부 절에서 정한다 | News·Getting Started·Sample Projects·Resources & Community·소셜 아이콘 — Epic 웹 콘텐츠이고 Rocks에는 웹 보기와 사이트가 없다(11장 차이표). 빈 자리로 두기 — 누를 수 없는 항목은 두지 않는다. My Projects·만들기를 홈 안 구획으로(개정 1) — UE와 다르다 | 권장안 |
| STD261 | **타일 조작은 UE에 Rocks 최근 목록 규칙을 더한 것이다.** 타일은 그림(STD264), 이름, 판 라벨("Current" 또는 `{주}.{부}`)이다. 툴팁은 경로·판이다(Rocks 기술자에 설명 칸이 없다). 두 번 누르기와 Enter로 열고, 화살표로 고르기를 옮긴다. 오른쪽 클릭 메뉴는 "Show in Explorer"(macOS "Show in Finder")와 "Remove from List"(STD125)다. 없는 경로의 타일은 흐리고, 열 수 없고, 메뉴는 Remove from List만 켜진다. 목록이 비면 "You don't have any projects yet :("다 | 한 번 누르기로 열기 — UE는 두 번 누르기다 | 권장안 |
| STD262 | **"시작 시 로드"는 UE와 같은 파일 규칙이다.** 파일은 `<UserData>/RocksStrata/AutoLoadProject.txt`다(UTF-8 기술자 경로 한 줄, 끝 줄바꿈 무시). 파일이 **있으면** Most Recent Project, 없으면 Home Panel이다(기본 Home Panel). 홈 창 콤보와 Editor Preferences › Loading & Saving › Startup "Load on Startup"이 이 값을 보이고 바꾼다. Editor Preferences 쪽은 사용자 정의 행(`AddCustomRow` — UE `FEditorLoadingSavingSettingsCustomization`)이다. 바꾸면 셸이 파일을 고친다. Most Recent Project는 지금 프로젝트 경로를 쓰고 홈에서는 빈 파일을 쓴다. Home Panel은 파일을 지운다. 프로젝트로 시작한 셸은 파일이 있으면 지금 프로젝트 경로로 고쳐 쓴다(UE `UpdateAutoLoadProject`). 값은 설정 사용자 층에 저장하지 않는다(UE도 `UPROPERTY()`만이다). 사람 없는 실행은 이 파일을 읽지도 쓰지도 않는다(STD36) | 프로젝트별 사용자 층 — 프로젝트를 열기 전에 읽지 못한다. 프로젝트와 무관한 설정 층 새로 만들기 — 값 하나 때문에 설정 시스템 층을 늘린다. 빈 파일 = Home Panel(개정 1) — UE와 뜻이 반대이고 홈에서 Most Recent를 고른 경우가 비어 버린다 | 권장안 |
| STD263 | **자동 로드는 Launch가 한다.** `ApplicationDescription`에 `autoLoadProjectFile`(UserData 아래 상대 경로 — Strata는 `RocksStrata/AutoLoadProject.txt`)과 `autoLoadSkipArguments`(이 인자가 있으면 읽지 않는다 — Strata는 `--self-test`·`--snapshot`·`--no-recent-project`, UE `-norecentproject`·`-BUILDMACHINE`)를 더한다. UserData는 `platform::StandardDirectory::UserData`로 구한다. 조건은 위치 인자 없음, 이 칸 있음, 건너뛰기 인자 없음이다. 내용이 비어 있지 않고 그 기술자가 있으면 위치 인자처럼 그 프로젝트로 부트하고 `.InProgress`를 쓴다. `.InProgress`가 이미 있으면 Display "There was a problem auto-loading '{Project}'; auto-load is skipped until the editor starts"를 남기고 프로젝트 없이 부트한다. 자동 로드한 기술자를 읽지 못하면 종료하지 않고 Warning을 남긴 뒤 프로젝트 없이 부트한다(홈 창 — 위치 인자의 종료 코드 12와 다르다). 셸은 첫 프레임을 그린 뒤 `.InProgress`를 지운다. 홈 창·프로젝트 주 창·STD124 엔진 전용 모두 같다(UE `InitEditor`) | 셸이 시작 뒤 다시 띄우기 — 프로세스를 두 번 부트한다. 실패 표지 없이 늘 자동 로드 — 깨진 프로젝트에서 빠져나올 길이 없다 | 권장안 |
| STD264 | **프로젝트 썸네일은 UE 규칙이다.** 타일 그림은 `<프로젝트>/<이름>.png`, 없으면 `<프로젝트>/Saved/AutoScreenshot.png`, 둘 다 없으면 기본 SVG(Rocks 로고)다. 에디터를 닫을 때 `<이름>.png`가 없으면 활성 레벨 viewport를 192×192 가운데 정사각으로 잘라 `Saved/AutoScreenshot.png`에 쓴다(UE `CaptureProjectThumbnail`) | 썸네일 없음 — 타일이 모두 같은 그림이라 구분이 어렵다 | 권장안 |
| STD265 | **New Project는 Project Browser 창의 만들기 모드다(UE `SProjectDialog` — 30.7절 후속을 당긴다).** 템플릿 고르기(`Templates/Game/*`), 프로젝트 이름, 위치(폴더 대화상자)와 "Create" 단추다. 만들기는 SDK 도구 `new-project`를 자식 프로세스로 돌린다(STD124 다시 빌드와 같은 실행 기반). 성공하면 최근 목록에 넣고 STD119로 연다. 실패하면 출력 로그 대화상자를 보인다(UE `SOutputLogDialog` "Create Project"). File 메뉴에 "New Project..."를 더한다(UE File › New Project) | 빌드 CLI만 — 사람이 쓰는 기본 조작이 빠진다 | 권장안 |
| STD266 | **프로젝트를 연 주 창에도 Home 탭을 둔다(UE `FixLayoutLoadingPrimaryArea`).** 주 영역의 0번 메이저 탭이고 LevelEditor 앞이다. 잠겨 있어 닫거나 옮기지 못하고 아이콘만 보인다. 내용은 홈 화면과 같다(왼쪽 열·Recent Projects·Load on Startup). 배치 저장(20장)에 고정 탭으로 들어간다 | 홈 창에만 두기 — 프로젝트를 연 뒤 다른 최근 프로젝트로 가는 길이 메뉴뿐이다 | 권장안 |

### 43.3 구조

```text
RocksStrata.exe (위치 인자 없음)
  Launch StartProject
    ├ 건너뛰기 인자(--self-test·--snapshot·--no-recent-project) → 프로젝트 없음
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
  - 자동 로드 파일 읽기는 Launch, 쓰기는 EditorFramework다. 파일 이름·읽기 규칙은 Launch 공개 헤더의 상수·함수 하나로 두어 양쪽이 같은 규칙을 쓴다.
  - `new-project` 실행(자식 프로세스·출력 수집)은 EditorBackend의 다시 빌드 실행 옆에 둔다.
- 셸 시작 분기: 홈 창 경로는 주 창 경로보다 앞에서 갈린다. 홈 창에 필요한 것(창 집합·렌더러·글꼴·아이콘·최근 목록·프로젝트 바꾸기)만 만든다. 에셋·레벨·Tryout·패널은 만들지 않는다.

### 43.4 세부

단계마다 구현 전에 덧붙인다(ST7f1부터).

### 43.5 시험

- self-test: 사람 없는 실행에서 홈 창 경로를 강제하는 인자 `--home-test`로 홈 창을 연다.
  - 최근 목록은 30.4절 8과 같이 self-test 프로젝트 안 `Recent` 폴더의 목록을 주입한다(항목: self-test 기술자, 없는 기술자).
  - 캡처 `HomeWindow.ppm`을 본다. 확인 항목은 제목, 타일 둘, 없는 경로 타일 흐림, 콤보 값, 빈 목록 문구, My Projects가 Project Browser 창을 여는지다.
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
- 20장 배치: 고정 Home 탭(STD266).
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
| ST7f3 | New Project(STD265): Project Browser 만들기 모드, File › New Project... | 홈 창에서 템플릿·이름·위치를 골라 만들고 그 프로젝트로 뜬다 |
| ST7f4 | 주 창 Home 탭(STD266) | 프로젝트를 연 주 창의 0번 잠긴 탭이 홈 화면이고, 타일로 다른 프로젝트로 바꾼다 |
| ST7f5 | 프로젝트 썸네일(STD264) | 닫을 때 캡처가 생기고 다음 홈 화면 타일에 보인다 |

### 43.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-19 | 초안: 사용자 보고(홈 패널 먼저, 시작 시 로드 설정), UE 5.8 확인 사실, 결정 STD259–STD264, 단계 ST7f1–ST7f4 |
| 2 | 2026-12-19 | 리뷰 반영: New Project·My Projects는 홈 안 구획이 아니라 Project Browser 창(UE `NewProject`), 프로젝트 주 창의 Home 탭(STD266·ST7f4), 자동 로드 파일 뜻(있음 = Most Recent, Home Panel은 지움)·`LoadAtStartup`은 저장 안 함·기본은 모든 빌드 Home Panel, Launch 조건(`-norecentproject`·`-BUILDMACHINE` — `autoLoadSkipArguments`), `.InProgress`는 모든 시작에서 지움, 자동 로드 기술자 실패는 홈으로, 타일 조작(STD261 — 판 라벨·툴팁·두 번 누르기·키보드·오른쪽 클릭·빈 목록), Editor Preferences 사용자 정의 행, 다른 장 개정 목록, 시험의 목록 주입 |
