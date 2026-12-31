## 38. 시작 레벨·새 레벨(SL 상세 설계)

상태: 개정 9(2026-12-28 — 숫자만인 이름의 새 레벨을 고른 이름 그대로 만듦). 개정 8(2026-12-15 — SL4는 AppInfoCommandLine CL4 대기). 개정 4(2026-12-14 — SL2 세부: 경로 선택기 재료·확장·대화상자 인자, 폴더 행 공용화, 이름 검사 문구, 만들기 전 점유 확인, Tryout 판정). 개정 3(2026-12-14 — SL1 구현: `lastLevel`은 별도 struct `EditorStartupSettings`, 시작 레벨은 별도 셸 재료 `ShellStartupLevel`, 시험 이름). 개정 2(2026-12-14 — 설계 리뷰 반영: 설정 섹션 합침·맵 설정은 런타임 Engine branch, 자동 저장 복구 뒤에 시작 레벨, New Level 순서·이름 겹침, 호출 자리·건너뛰기, 별칭·lastLevel 정리, 경로 대화상자는 `ShellAssetBrowsing` 확장, 모르는 옵션은 SL4로). 개정 1(2026-12-14 — 첫 설계).

프로젝트를 열면 레벨이 하나도 열리지 않는다. Outliner·Inspector는 "No level is open"이고 Actor를 놓을 곳이 없다. UE는 프로젝트를 열면 늘 레벨이 있다. 시작 맵을 열거나, 없으면 Untitled 빈 World가 남는다. 이 장은 다음을 정한다.

- 시작 레벨을 고르는 순서와 설정.
- File › New Level.
- 레벨이 없을 때의 빈 화면.

36장 PA3(배치 메뉴)보다 먼저 한다. 배치는 열린 레벨이 있어야 하기 때문이다.

### 38.1 확인한 사실

- UE 5.8(로컬 클론 `C:\github\UnrealEngine`, 경로 약어 **UE/** = `Engine/Source`):
  1. **시작 순서.** `FUnrealEdMisc::OnInit`(UE/Editor/UnrealEd/Private/UnrealEdMisc.cpp)이 정한다.
     - 자동 저장 복구를 먼저 묻는다(369–377 — 주석 "in case we want to restore the startup map").
     - 명령줄에 맵 토큰(`-`로 시작하지 않는 토큰)이 있으면 그 맵을 연다(395–412, 부분 이름은 `FindMapFileFromPartialName`).
     - 없으면 `LoadLevelAtStartup`가 None이 아닐 때 `FEditorFileUtils::LoadDefaultMapAtStartup`를 부른다(415–430).
  2. **`LoadDefaultMapAtStartup`**(UE/Editor/UnrealEd/Private/FileHelpers.cpp 5267–5296):
     - `LoadLevelAtStartup == LastOpened`면 `[EditorStartup] LastLevel`(프로젝트별 사용자 ini)을 쓴다. 그 값이 비었을 때만 `UGameMapsSettings::EditorStartupMap`을 쓴다(차 있으면 열기에 실패해도 EditorStartupMap을 보지 않는다).
     - 읽기 전용 루트도 받는 유효한 패키지 이름일 때만 연다(`bIncludeReadOnlyRoots = true`, 5281).
  3. **`LoadLevelAtStartup`.** `UEditorLoadingSavingSettings`(Editor Preferences › Loading & Saving — 자동 저장과 같은 클래스)의 Startup 범주다. 값은 None·ProjectDefault·LastOpened이고 기본은 ProjectDefault다(UE/../Config/BaseEditorPerProjectUserSettings.ini 173).
  4. **LastLevel.** `FEditorFileUtils::LoadMap`이 열기 전에 `[EditorStartup] LastLevel`에 쓴다(FileHelpers.cpp 3292 — 실패한 맵도 기억한다).
  5. **열기 실패.** 파일이 없으면 Output Log Warning(UE/Editor/UnrealEd/Private/EditorServer.cpp 2832), 맵이 아니면 모달 "Failed to load map!"(2415), 패키지를 읽지 못하면 모달(2638)이다. 실패하면 `NewMap()`으로 Untitled를 만든다(FileHelpers.cpp 3305–3313).
  6. **맵 설정.** `UGameMapsSettings`는 런타임 모듈(EngineSettings)이고 `config=Engine`이다. `EditorStartupMap`은 `WITH_EDITORONLY_DATA`다. 설정 화면 범주는 Project다(ProjectSettingsViewerModule.cpp 197).
  7. **Untitled.** 시작 맵이 없으면 빈 World `Untitled`가 남는다(UE/Runtime/Engine/Private/World.cpp 2845). File › New Level의 `UEditorEngine::NewMap`도 `/Temp/Untitled_N`에 `Untitled` World를 만든다(EditorServer.cpp 2187–2218). 처음 저장할 때 Save As로 경로를 묻는다.
  8. **New Level.** "New Level...", 툴팁 "Create a new level, or choose a level template to start from.", Ctrl+N(UE/Editor/LevelEditor/Private/LevelEditorActions.cpp 4366). 템플릿 대화상자를 먼저 열고, 고른 뒤 저장 물음을 한다(338–346 — `CreateNewMapForEditing(bPromptUserToSave = true)`).
  9. **경로 대화상자.** 폴더만 고르는 것은 `SDlgPickPath`(UE/Editor/UnrealEd/Private/Dialogs/DlgPickPath.cpp, 450×450 — Import Content "Choose a location to import the content into", LevelEditorActions.cpp 2921–2939)다. 이름까지 받는 것은 `SDlgPickAssetPath`(450×450 — 이름이 차 있으면 "Asset {0} already exists."로 거부, DlgPickAssetPath.cpp 153–156)다. 맵 저장 기본값은 마지막 레벨 폴더 또는 `/Game/Maps`, 이름은 빈 `NewMap`이다(FileHelpers.cpp 1387·1433–1443 `CreateUniqueAssetName`).
- Rocks:
  1. 레벨은 늘 에셋이다. `EditorLevelSession::Open(AssetId)`만 있고 경로 없는 메모리 레벨은 없다. 에셋 세션 `CreateLevel(path)`는 만든 레벨을 저장하고 닫는다(24장 STD68 — 이름이 차면 복제 이름 규칙).
  2. File › Open Level...(`MainFrameOpenLevelCommand`)과 `ShellLevels::OpenLevel(AssetId)`·`CreateLevel`이 있다. `OpenLevel`은 dirty면 스스로 저장 물음을 띄우고, 실패하면 오류 대화상자를 띄운다(ShellLevels.cpp 283–304). 시작 때 레벨을 여는 길은 없다.
  3. `AutosaveSettings`(EditorBackend)가 이미 `Settings(Branch="Editor", Section="LoadingSaving")`다. 같은 섹션 둘은 등록이 AlreadyExists다.
  4. 맵 설정 struct가 없다. 템플릿(`Templates/Game/Foundation`)에도 레벨이 없다.
  5. 게임·Sandbox·Commandlet 호스트도 `Config/Game.json5`·`Engine.json5`를 읽는다. 등록되지 않은 섹션은 UnknownSection Error이고 그 문서 전체가 적용되지 않는다. 그래서 프로젝트 설정 struct는 그 파일을 읽는 모든 호스트에 등록돼 있어야 한다.
  6. 자동 저장 복구 창은 첫 프레임 뒤에 열리고 `EditorPackageSet::OpenFromCopy`로 되살린다. 이미 열린 패키지면 AlreadyExists다.
  7. `AssetIndex::FindByPath(LogicalPath)`가 경로를 id로 바꾼다. 이동은 옛 경로에 별칭을 남기고 `AssetService::ResolveAliasPath`가 푼다(22장).
  8. 경로·에셋 고르기 서비스는 `ShellAssetBrowsing`(`PanelContext::assetBrowsing` — `OpenAssetPicker`)과 Asset Browser가 `ShellExtensions`로 등록하는 `AssetPickerExtension`이다.
  9. `PanelContext`에는 명령 정의·바인딩 등록부(`commands`)만 있고 셸 MainFrame 실행 목록은 없다.
  10. RocksStrata `Main.cpp`는 아는 옵션만 `HasArgument`로 보고 나머지는 조용히 버린다. Launch `StartProject`는 `--`로 시작하지 않는 토큰을 프로젝트로 읽는다(Launch/Private/Application.cpp 583–600). 명령줄 정책 설계는 `Docs/Design/AppInfoCommandLine` 14.2–14.4절(`UnknownArgumentPolicy`·`HostCommandLineOptions`)에 있다.

### 38.2 결정

| ID | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD204 | **시작 순서는 UE와 같고, 실패하면 다음으로 넘어간다.** 자동 저장 복구가 끝난 뒤 셸이 차례로 본다: (1) 명령줄 `--level=<논리 경로>`, (2) `loadLevelAtStartup`가 LastOpened면 `lastLevel`, (3) None이 아니면 프로젝트 설정 `editorStartupLevel`. 어느 단계든 비었거나 열기에 실패하면 다음 단계로 간다. 모두 없으면 레벨 없이 시작한다(STD207) | UE처럼 LastLevel이 차 있으면 거기서 멈춤 — 지운 레벨을 기억한 채면 매번 빈 화면이 된다 | 확정(권장안) |
| STD205 | **설정 둘.** (a) Editor: `AutosaveSettings`를 `LoadingSavingSettings`로 이름을 바꾸고(UE `UEditorLoadingSavingSettings` 한 클래스) Startup 범주에 `loadLevelAtStartup`(enum `LevelLoadAtStartup` None·ProjectDefault·LastOpened, 기본 ProjectDefault, Edit·UserConfig)을 더한다. `lastLevel`은 별도 struct `EditorStartupSettings`(`Settings(Branch="Editor", Section="EditorStartup")` — UE `[EditorStartup] LastLevel`, String, UserConfig, Edit 아님 — 보이는 필드가 없어 설정 화면에 절이 서지 않는다)다. String을 `LoadingSavingSettings`에 넣으면 값으로 복사해 쓰는 `AutosaveService`가 allocator를 받아야 해서 가른다. (b) 프로젝트: 런타임 LevelAssets 모듈의 `MapsSettings`(`Settings(Branch="Engine", Section="Maps")`, DisplayName "Maps & Modes", 필드 `editorStartupLevel` — 논리 경로 String, Edit, 범주 "Default Maps")다. LevelAssets 모듈 `RegisterSettings`가 등록하므로 그 모듈을 싣는 모든 호스트가 섹션을 안다 | 맵 설정을 에디터 모듈·Game branch에 — 게임 호스트가 섹션을 몰라 Game.json5 전체가 무효가 된다 | 확정(권장안) |
| STD206 | **New Level은 경로를 먼저 받고, 물음은 그 뒤다.** File › New Level...(Ctrl+N) → 경로 대화상자(이름 모드) → 열린 레벨이 dirty면 저장 물음(UE와 같은 순서) → 열린 레벨 닫기 → `CreateLevel(path)` → 물음 없는 내부 열기. 물음을 Cancel하면 파일을 만들지 않는다. 템플릿은 Empty Level 하나다 | UE처럼 Untitled 메모리 레벨 — 에셋 세션에 저장 안 된 새 패키지·Save As가 필요하다. 후속(38.6절 1) | 확정(권장안) |
| STD207 | **레벨이 없을 때 빈 화면에 길을 둔다.** Outliner 빈 화면 글 아래에 단추 "New Level..."·"Open Level..."을 둔다(셸 명령을 실행한다 — 메뉴와 같은 켜짐). Inspector는 글만 둔다 | 글만 — 처음 쓰는 사람이 File 메뉴를 찾아야 한다 | 확정(권장안) |
| STD208 | **경로 대화상자는 `ShellAssetBrowsing` 확장이다.** `ShellAssetBrowsing::OpenPathDialog(args, done)`와 Asset Browser가 등록하는 `PathPickerExtension`(`AssetPickerExtension`과 같은 lease 방식)이다. 폴더 모드(UE `SDlgPickPath`)와 이름 모드(UE `SDlgPickAssetPath`)가 있다. 36장 PA3 Import Content는 폴더 모드를 쓴다 | 새 추상 서비스와 `PanelContext` 칸 — 같은 꼴이 이미 있다 | 확정(권장안) |
| STD209 | **모르는 명령줄 옵션은 AppInfoCommandLine 설계로 다룬다(SL4).** RocksStrata는 `HostCommandLineOptions`(14.3절 D25)에 Main·Launch·Config·Trace·Progress·TextCatalog·EngineAudio·PlatformBase가 받는 옵션을 모아 모르는 `--` 인자마다 Warning을 남긴다(`UnknownArgumentPolicy` 14.2절). `--help`는 14.4절 형식으로 목록을 찍고 0으로 끝난다. 단일 `-` 토큰(`-h`)은 Launch가 프로젝트로 읽기 전에 가른다 | Main.cpp에 표를 직접 — 다른 모듈 옵션을 빠뜨리면 거짓 Warning이 난다 | 확정(권장안) |

### 38.3 세부

1. **시작 레벨 열기(SL1).**
   - 공개 칸: `EditorShellArgs::startupLevel`(StringView — Strata `Main`이 `--level=` 값을 넣는다).
   - 재료: 셸 재료 `ShellStartupLevel`(EditorFramework `Private/Shell` — `ShellLevels`가 600줄이라 나눔)이 맡는다. 레벨 세션·에셋 세션·알림·config·파일 시스템과 여는 함수(셸은 `ShellLevels::OpenLevelQuiet`)를 받는다.
   - 자리: 셸 조립에서 알림 붙이기(`notifications.Attach`) 뒤, `ShowAfterSplash`·창 실행 전에 `ShellStartupLevel::Begin(args.startupLevel, waitForRestore)`를 부른다. 자동 저장 복구가 기다리고 있으면(`ShellAutosave::HasPendingRestore`) 여기서는 기억만 하고, 프레임 갱신이 복구 창의 결정을 보고(`AutosaveRestoreWindow::IsSettled` — 창이 닫혔고 첫 Tick이 지남: 복구·버리기·창 닫기·열 항목 없음·열지 못함 모두) `Resume`으로 연다. 복구가 레벨을 열었으면(32장 STD145) 시작 레벨은 건너뛴다(Info).
   - 건너뛰기: self-test·snapshot·headless 실행, 엔진 전용 실행(프로젝트 없음), 프로젝트 다시 빌드 실패(`projectRebuild.failed` — 게임 모듈이 붙지 않았다). 이때 `--level=`이 있으면 Warning "The startup level option is ignored ({Reason})"이다.
   - 경로 → id: `AssetIndex::FindByPath`다. NotFound면 마운트의 별칭 표(`AssetService::Aliases(mount)->Find(key)` — `ResolveAliasPath`와 같은 조회, 그것은 private이다)로 대상 id를 얻어 `FindById`로 찾는다(풀렸으면 Info, 대상이 색인에 없으면 Warning). 읽기 전용 루트(`/Engine`)도 받는다(UE와 같다 — 마운트로 가르는 곳이 없다). 경로 규칙 위반·없음·LevelAsset 아님은 실패다.
   - 열기: 열린 레벨이 없으므로 물음은 없다. 오류 대화상자 대신 진단을 돌려주는 내부 열기(`ShellLevels::OpenLevelQuiet`)를 쓴다(시작 중 모달을 띄우지 않는다 — UE는 맵이 아니면 모달이다, 38.6절 3).
   - 실패 알림: `--level=`과 `editorStartupLevel`의 실패는 Warning과 알림 "The startup level '{Path}' could not be opened."이다. `lastLevel` 실패는 Warning만 남기고 `lastLevel`을 지운다(지운 레벨이 매 시작마다 알리지 않게).
   - 명령줄 `--level=`은 `loadLevelAtStartup`와 상관없다(UE 맵 토큰과 같다).
2. **lastLevel 쓰기(SL1).**
   - `ShellStartupLevel::Tick`(프레임 갱신)이 레벨 세션 세대(`Generation`)나 색인 revision이 바뀐 프레임에 열린 레벨의 논리 경로를 만들어 config의 지금 `lastLevel`과 비교하고, 다르면 쓴다(열기·이름 바꾸기·이동 — 관찰자 대신 비교라 시작 레벨이 lastLevel이면 다시 쓰지 않고 사용자 파일 hot reload도 따른다). 복구 대기 중에는 쓰지 않는다.
   - 쓰기는 36장 `PlacementPreferences`와 같은 꼴이다(전용 태그 `"startup"` `ReplaceLayerText`·Sync·사용자 파일 저장). 실패는 Warning이다(열기는 성공이다). 사용자 층이 없으면(봉인) Info 한 번이다.
   - 사람 없는 실행(self-test·snapshot·headless)은 쓰지 않는다(STD36·STD58 — 사용자 파일을 바꾸지 않는다).
3. **설정 등록(SL1).**
   - `LoadingSavingSettings`는 EditorFramework가 지금처럼 등록한다(이름만 바뀜 — 32장 기록·stable ID 별칭). `EditorStartupSettings`도 EditorFramework가 등록한다.
   - `MapsSettings`는 LevelAssets 모듈 `RegisterSettings`가 등록한다. 설정 화면에는 Project Settings › Engine 범주 "Maps & Modes"로 보인다(UE는 Project 범주 — 38.6절 6).
   - `editorStartupLevel`은 EditorOnly가 아니다(게임 빌드에도 필드가 있다 — 게임 호스트가 같은 파일을 읽을 때 UnknownProperty가 나지 않게). 에셋 고르기 없는 글 상자다(38.6절 7).
4. **New Level(SL2).**
   - 명령 `MainFrameNewLevelCommand`(도메인 MainFrame 6), 글 "New Level...", 툴팁 "Create a new level."(템플릿 고르기가 없어 UE 툴팁 뒷부분을 뺀다), 단축키 Ctrl+N. File 메뉴에서 Open Level 앞이다.
   - 켜짐: 경로 대화상자를 열 수 있고(`CanOpenPathDialog`) Tryout이 돌지 않을 때다. Open Level도 Tryout 중에는 꺼진다(같은 규칙으로 맞춘다). Tryout 판정은 `ShellTryout::NeedsFrames`(세션 또는 시작 요청이 있음)다. `ShellTryout`이 레벨 재료 뒤에 만들어지므로 `ShellLevels::SetTryout(const ShellTryout*)`로 건다(Tryout 재료가 만들 때 걸고 소멸 때 뗀다).
   - 흐름(STD206): 경로 대화상자(이름 모드, 제목 "New Level", 기본 폴더 = 열린 레벨이 `/Game` 아래면 그 폴더, 아니면 `/Game/Maps`가 색인에 있으면 그것, 없으면 `/Game` — 열린 레벨 경로를 읽지 못하면 Warning; 기본 이름 = 그 폴더 기준 `FindFreePath`로 비운 `NewLevel`) → OK에서 고른 경로 점유 확인 → 열린 레벨이 dirty면 `ConfirmDiscard`(Cancel이면 끝) → 점유 재확인 → `EditorLevelSession::Close(true)`(실패는 Error와 오류 대화상자 "The open level could not be closed ({Error}).") → `CreateLevel(<폴더>/<이름>)` → `OpenLevel(report.id)`(레벨을 닫은 뒤라 물음이 없다 — 실패는 오류 대화상자, 사용자가 고른 동작이다).
   - 점유 확인은 `EditorAssetSession::IsPathAvailable(path, report)`(경로 자체만 — 색인·별칭·집합·디스크, `FindFreePath`와 같은 판정)다. `FindFreePath`의 첫 후보 비교는 쓰지 않는다(숫자만인 이름은 첫 후보가 `<이름>_2`다). 대화상자는 색인만 보므로 OK 때(UE `SDlgPickAssetPath` OK의 `DoesPackageExist` — 저장 물음 앞) 한 번, 물음 뒤 한 번 본다. 차 있으면 Warning과 오류 대화상자 "The path '{Path}' is already in use.", 조회 실패면 Error와 "The path '{Path}' could not be checked ({Error}, {Diagnostic})."이고 만들지 않는다.
   - 대화상자에서 입력한 이름이 차 있으면 OK가 꺼지고 상자 아래 오류 글이 보인다(UE `SDlgPickAssetPath`와 같다 — 조용히 다른 이름으로 만들지 않는다). 문구는 Asset Browser 이름 바꾸기와 같다(세부 5).
   - 코드 자리: `ShellLevels`가 600줄을 넘어 New Level 흐름은 같은 클래스의 `ShellLevelsNewLevel.cpp`에 둔다.
   - 되돌리기: Create 단계 하나(에셋 세션 기록)다. 연 뒤 Create를 되돌리면(휴지통 삭제) 24장 STD61대로 깨끗한 열린 레벨은 닫히고 dirty면 Busy다.
5. **경로 대화상자(SL2 — STD208).**
   - 공개 재료(EditorFramework `Shell/`):
     - `PathPickerMode`(Folder·AssetName).
     - `PathPickerConfig`: 모드, 처음 폴더·이름(Initialize 동안만 빌린다), `onChanged(StringView path, bool ready)`(고른 폴더 또는 `<폴더>/<이름>`과 OK 가능 여부 — 처음 값도 Initialize 끝에 한 번 알린다), `onConfirmed()`(이름 상자 Enter).
     - `PathPickerExtension`(공장 `PathPickerFactory(const AssetPickerArgs&, PathPickerConfig&&)` + lease): 재료는 에셋 선택기와 같은 `AssetPickerArgs`다. `ShellExtensions::RegisterPathPicker`·`HasPathPicker`·`MakePathPicker`(선택기와 같은 꼴 — 하나, 토큰을 놓으면 공장을 놓는다).
     - `ShellPathDialogArgs`: 제목·모드·기본 폴더·기본 이름.
   - `ShellAssetBrowsing::OpenPathDialog(const ui::Element& owner, const ShellPathDialogArgs& args, PathDialogCallback&& done)`: owner가 붙은 창 위에 연다(`OpenAssetPicker`와 같다). done은 OK일 때만 고른 경로로 부른다(Cancel·닫기는 부르지 않는다). 이미 열려 있으면 AlreadyExists, 재료·확장이 없으면 NotReady, 그 밖은 선택기·대화상자 오류다. `CanOpenPathDialog()`(재료·확장이 있고 열려 있지 않음)가 켜짐 판정이고 `IsPathDialogOpen()`이 열림 상태다.
   - Asset Browser가 `PathPickerExtension`을 `ShellExtensions`로 등록한다(`AssetPickerExtension`과 같은 lease — Asset Browser 모듈이 내려가면 New Level·Import Content가 꺼진다).
   - 창: 셸 모달 창(`CustomDialog` — 단추 OK·Cancel, OK는 `ready`일 때만 켬), client 450×450(`PathDialogSize` — UE `SDlgPickPath`·`SDlgPickAssetPath`).
   - 내용(Asset Browser `Picker/AssetPathPicker`, `AssetBrowserRowHost` 구현):
     - 쓸 수 있는 마운트(`/Game`) 뿌리 하나 아래 폴더 트리다. 행은 Asset Browser 폴더 행(`AssetBrowserFolderRow`)을 그대로 쓴다 — 행이 보는 본체를 `AssetBrowserView`에서 `AssetBrowserRowHost`로 넓힌다(같은 모델·아이콘·뿌리 이름 "Content"). 이름 편집·끌어 놓기는 없다.
     - 처음 폴더를 고르고 그 조상을 펼친다. 색인에 없는 폴더면 Info와 함께 가장 가까운 조상(없으면 `/Game`)을 고른다.
     - 이름 모드면 아래에 "Name" 이름 상자(처음 이름, 열 때 초점·전체 선택)와 오류 글 줄이다. 폴더 모드면 둘 다 없다.
     - 폴더 두 번 누르기는 펼치기·접기다(UE `STableRow` 기본 `ToggleExpansion` — `SPathView`·`SDlgPickPath`는 두 번 누르기를 따로 받지 않는다).
     - 닫힌 대화상자의 선택기는 창이 빠질 때까지 배치될 수 있다(색인 Revision 다시 짓기 알림). `ShellAssetBrowsing`은 열 때·닫힐 때 오르는 세대로 그 알림·확정을 무시한다(done이 새 대화상자를 여는 쓰임 — PA3).
     - OK 가능: 폴더가 골라졌고, 이름 모드면 이름이 `AssetBrowserActions::ValidateNewName`(이름 바꾸기 검사와 같은 규칙·문구 — 빔 "The name cannot be empty.", '/' "The name cannot contain '/'.", 경로 규칙 "The name is not a valid asset name.", 같은 폴더에 같은 비교 키의 폴더·에셋 "An asset or folder with this name already exists here.")을 통과할 때다. 오류 글은 이름이 비지 않았을 때만 보인다(빈 이름은 OK만 끈다).
     - 색인 Revision이 바뀌면 배치 때 모델을 다시 만들고 고른 폴더를 경로로 다시 찾는다(사라졌으면 가장 가까운 조상).
6. **빈 화면 단추(SL3).**
   - `PanelContext::mainFrameCommands`(`SharedPtr<const ui::CommandList>` — `ShellLevels::MainFrameCommandList()`, 셸 수명)를 더한다.
   - Outliner 빈 화면 글 아래에 단추 둘이 그 목록의 `MainFrameNewLevelCommand`·`MainFrameOpenLevelCommand`를 실행한다. 켜짐은 명령을 따른다. 목록이 없으면(셸 밖 시험) 단추를 두지 않는다. 폭이 모자라면 단추가 줄을 바꾸고 줄마다 가운데에 모인다.
   - 재료: `PanelServices::mainFrameCommands`도 같은 값을 든다(`EditorFrameworkModule`이 `levels.MainFrameCommandList()`로 채우고 `PanelRegistry`·`ToolPartsGallery`가 그대로 넘긴다). `MakeOutlinerPanel`은 `Initialize` 전에 `OutlinerView::SetMainFrameCommands`로 준다.
   - 모양: 빈 자리는 세로 줄(안내 글 "No level is open" 가운데, 그 아래 단추 줄 — 단추 줄 위와 단추 사이 간격은 `CustomDialog.ButtonGap` 테마 값)을 패널 가운데에 둔다. 단추 글은 명령 정의의 `label`("New Level..."·"Open Level..."), 툴팁은 `description`이다(메뉴와 같은 문구 — 새 Loc 키가 없다). 누르면 `Execute(id)`, 켜짐은 `BindEnabled`로 `IsEnabled(id)`를 묻는다(Tryout 중 꺼짐 — 세부 4).
   - 목록은 있는데 정의가 없으면(셸 명령 등록 계약 위반) Error 로그(명령 id) 뒤 그 단추만 빠진다. 셸 안(레벨 세션이 있음)인데 목록이 없으면 Warning이다. 목록은 `Initialize` 전에만 받는다(뒤에 주면 Warning 뒤 무시).
   - 빈 자리 자체는 맞음 대상이 아니다(`SelfHitTestInvisible` — UE `SVerticalBox` 기본). 단추만 누름을 받는다.
   - self-check: 목록이 있으면 단추 둘과 켜짐 묶음이 있는지 보고, 빈 자리가 보일 때만 속성을 지금 갱신해 켜짐 값을 명령과 비교한다(속성 갱신은 보이는 트리만 돈다 — 가려진 단추의 값은 낡았다).
   - 코드는 `OutlinerViewEmpty.cpp`(`OutlinerView::BuildEmptyArea`)다.
7. **모르는 옵션(SL4 — STD209).** `HostCommandLineOptions`에 옵션을 모으는 일은 AppInfoCommandLine 14장 설계를 따른다. 표: Main(`--self-test`·`--snapshot`·`--frame-stats`·`--no-splash`·`--self-test-type=`·`--graphics=`·`--level=` 등 Main.cpp 상수 전부), Config(`--set=`·`--device-profile=`), TraceControl(`--trace=`), Progress(`--progress=`·`--no-progress`·`--parent-control`), TextCatalog(`--culture=`), EngineAudio(`--no-sound`·`--mute-audio`·`--allow-commandlet-audio`·`--benchmark`). crash helper 모드(`--rocks-crash-helper`)는 표 검사 전에 갈린다.
8. **프로젝트 전환(SL1).** 다른 프로젝트로 다시 띄울 때 `BuildProjectSwitchArguments`는 `--level=`을 넘기지 않는다(옛 프로젝트의 레벨이다). 같은 프로젝트 다시 시작은 원래 인자를 둔다(UE `RestartEditor`와 같다).

### 38.4 시험

- **EditorTests:**
  - `ShellStartupLevel_Order`: 명령줄 > LastOpened의 lastLevel > editorStartupLevel, None이면 명령줄만, 두 번째 Begin은 무시.
  - `ShellStartupLevel_FailuresFallThrough`: 없는 경로·레벨 아닌 에셋·경로 규칙 위반은 Warning 뒤 다음 단계, 실패한 lastLevel은 지워짐(사용자 폴더가 없으면 메모리 값), 모두 없으면 열린 레벨 없음, config 없으면 명령줄만.
  - `ShellStartupLevel_FollowsAliases`: 이름을 바꾼 레벨을 옛 경로로 연다.
  - `ShellStartupLevel_WaitsForRestore`: 복구가 기다리면 미루고 Resume에 열고, 복구가 레벨을 열었으면 건너뜀. 복구 창의 결정(열린 동안 미결정·닫은 뒤 결정)은 셸 self-test 복구 창 검사가 본다.
  - `ShellStartupLevel_RemembersLastLevel`: 레벨을 열면 lastLevel이 그 경로(사용자 파일 저장 — 새 문맥이 읽음), 열린 레벨 이름을 바꾸면 새 경로, 다른 레벨을 열면 그 경로, 사람 없는 실행(파일 시스템 없음)은 쓰지 않음.
  - `/Engine` 레벨: 시험 세션의 엔진 패키지는 읽기 전용이라 단위 시험에서 엔진 레벨을 만들 수 없다. 경로 해석에 마운트 분기가 없어 `/Game`과 같은 길이다(세부 1).
  - `AssetPathPicker_*`(AssetBrowser 시험): 폴더 모드 처음 폴더 ready, 없는 폴더는 가장 가까운 조상, 이름 모드 잘못된 이름·차 있는 이름 오류 글과 ready 거짓, 빈 이름은 오류 글 없이 거짓, `/Engine`이 보이지 않음, 폴더를 바꾸면 경로가 따라감, Enter가 onConfirmed.
  - `ShellExtensions_PathPicker`: 등록·중복 AlreadyExists·토큰 놓기·공장 없음 NotFound.
  - `SettingsCatalog_StartupLevelSections`: "Maps & Modes"가 Project Settings Engine 범주, "Loading & Saving"이 Editor Preferences이고 Startup 범주에 Load Level at Startup, `EditorStartupSettings`는 절이 없음.
  - `ProjectSwitchArguments_KeepOptionsAndReplaceTheProject`: 전환 인자에 `--level=`이 없음.
- **self-check·snapshot(SL2·SL3):**
  - 레벨 없이 시작한 셸의 Outliner 빈 화면 단추 둘(SL3), File 메뉴 New Level 자리(Open Level 앞).
  - `AssetPathPicker_RevisionRebuild`(새 폴더는 배치 뒤 고를 수 있고, 고른 폴더가 사라지면 조상으로 옮기며 알림), EditorAssetImport의 `IsPathAvailable`(경로 자체·숫자만인 이름·규칙 위반).
  - New Level 경로 대화상자(SL2): 명령 켜짐, 한 번만 열림(두 번째 AlreadyExists), 활성 모달 창에 그려짐, 캡처 `NewLevelDialog.ppm`, Escape가 닫고 레벨을 만들지 않음.
  - New Level 만들기(SL2, self-test 프로젝트에서만 — 레벨을 만든다): 이름 상자(처음 초점·비운 `NewLevel`)에서 Enter가 OK로 닫고 그 경로에 만들어 연다. `ShellLevels`는 셸 밖 단위 시험 틀이 없어 흐름은 self-test가 본다(dirty 물음 순서는 `ConfirmDiscard`를 Open Level과 같이 쓴다).
  - Tryout 중 New Level·Open Level 꺼짐(SL2, Tryout self-test).
- **화면 확인(직접):** 빈 화면 단추·대화상자 snapshot.

### 38.5 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| SL1 | 설정 둘(STD205 — `LoadingSavingSettings` 이름 바꾸기·Startup 필드, LevelAssets `MapsSettings`), 시작 순서(STD204·세부 1 — 복구 뒤, 건너뛰기, 별칭), lastLevel(세부 2), `EditorShellArgs::startupLevel`·`--level=`, 프로젝트 전환 인자(세부 8) | EditorTests |
| SL2 | `ShellAssetBrowsing::OpenPathDialog`·`PathPickerExtension`(STD208·세부 5), File › New Level(STD206·세부 4), Open Level Tryout 꺼짐 | EditorTests, self-check, snapshot |
| SL3 | `PanelContext::mainFrameCommands`, Outliner 빈 화면 단추(STD207·세부 6) | self-check, snapshot |
| SL4 | 모르는 옵션 Warning·`--help`(STD209·세부 7 — AppInfoCommandLine 14장). **대기**: AppInfoCommandLine CL1–CL4(MetaCompiler `Command` 생성·런타임 파서·`CommandLineTools`·HostConfig `HostCommandLineOptions`)가 구현되지 않았다. 착수 시점은 그 설계 18절대로 사용자가 정한다 | LaunchTests·EditorTests |

순서: SL1 → SL2 → SL3 → 36장 PA3 → PA4 → SL4. Import Content 경로 고르기(PA3)는 SL2 대화상자를 쓴다. SL4는 AppInfoCommandLine CL4 뒤에 한다. 그때까지 `Main.cpp`는 지금처럼 아는 옵션만 보고 나머지를 버린다(38.1절 Rocks 10). 표를 `Main.cpp`에 미리 두지 않는다(STD209 대안 — 다른 모듈 옵션을 빠뜨리면 거짓 Warning이 난다).

### 38.6 UE와 다른 점

1. **New Level은 Untitled 메모리 레벨이 아니다.** UE는 `/Temp/Untitled_N` 메모리 레벨을 만들고 처음 저장할 때 경로를 묻는다. Rocks는 레벨이 늘 에셋이라 먼저 경로를 묻고 파일을 만든다. 시작 맵이 없을 때도 UE는 Untitled가 남지만 Rocks는 레벨 없이 시작하고 빈 화면 단추(STD207)를 둔다. Untitled(에셋 세션의 저장 안 된 새 패키지·Save As)는 후속이다.
2. **실패하면 다음 단계로 간다.** UE는 LastLevel이 차 있으면 EditorStartupMap을 보지 않고, 열기에 실패하면 Untitled를 만든다. UE는 열기 전에 LastLevel을 써서 실패한 맵도 기억한다. Rocks는 연 뒤에 쓰고, 실패한 lastLevel은 지운다.
3. **시작 중에는 모달 대신 알림이다.** UE는 맵이 아니거나 읽지 못하면 모달을 띄운다. Rocks는 Warning과 알림이다(lastLevel은 Warning만).
4. **지원하지 않는 UE 시작 기능.** 부분 맵 이름(`FindMapFileFromPartialName`), `-AutomatedMapBuild`, `OnEditorLoadDefaultStartupMap` 거부 위임은 없다.
5. **명령줄 레벨은 `--level=`이다.** UE는 `-`로 시작하지 않는 위치 토큰을 맵으로 읽는다. Rocks의 첫 위치 인자는 프로젝트 경로라 옵션으로 구분한다.
6. **Maps & Modes는 Engine 범주다.** UE는 Project 범주(`config=Engine`)다. Rocks 설정 화면 범주는 branch로 정해지고(31장 STD128) Project 범주가 없다. 범주 덮어쓰기(`SettingsSectionDesc`)는 Project 범주를 둘 때 함께 한다. `editorStartupLevel`은 UE와 달리 EditorOnly가 아니다(세부 3).
7. **`editorStartupLevel`은 글 상자다.** UE는 World만 고르는 에셋 고르기(`AllowedClasses`)다. 경로 필드용 에셋 고르기 메타는 후속이다.
8. **New Level 기본값.** UE 기본 이름은 `NewMap`이고 템플릿 대화상자가 먼저다. Rocks는 Asset Browser 새 레벨과 같은 `NewLevel`이고 템플릿은 Empty Level 하나다. Basic(빛·하늘·바닥)은 기본 도형 메시(36장 PA7b) 뒤에 더한다.
9. **템플릿에 시작 레벨이 없다.** UE 템플릿은 EditorStartupMap을 둔다. Foundation 템플릿에 레벨과 `editorStartupLevel`을 두는 것은 레벨 에셋을 템플릿에 실을 수 있게 된 뒤다(새 프로젝트는 빈 화면 단추로 시작한다).
10. **경로 대화상자 확인 단추는 OK이고 Enter가 확정이다.** UE `SDlgPickAssetPath`의 확인 단추는 "Save"이고 이름 상자 Enter는 이름 commit만 한다. Rocks는 New Level·Import Content가 같은 대화상자를 쓰므로 OK이고, 이름 상자 Enter가 OK와 같다(켜져 있을 때만).

### 38.7 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-14 | 설계: 시작 순서·설정 둘·New Level·빈 화면 단추·경로 대화상자·모르는 옵션(STD204–STD209), 단계 SL1–SL3 |
| 2 | 2026-12-14 | 설계 리뷰 반영: `LoadingSaving` 섹션 겹침 → `AutosaveSettings`를 `LoadingSavingSettings`로 합침, 맵 설정을 런타임 LevelAssets·Engine branch로(게임 호스트의 UnknownSection), 자동 저장 복구 뒤에 시작 레벨(UE 순서·`OpenFromCopy` 충돌), 호출 자리·건너뛰기 조건·내부 열기, `EditorShellArgs::startupLevel`·전환 인자에서 `--level=` 뺌, 별칭 풀기·lastLevel 경로 갱신·실패 시 지움·사람 없는 실행 쓰지 않음, New Level 순서(대화상자 → 물음)·이름 겹침 거부·기본값, 경로 대화상자를 `ShellAssetBrowsing` 확장으로·UE `SDlgPickPath`·`SDlgPickAssetPath` 450×450, `PanelContext::mainFrameCommands`, 모르는 옵션은 AppInfoCommandLine 설계로 SL4, 38.6절 2–9 |
| 3 | 2026-12-14 | SL1 구현: `lastLevel`을 `LoadingSavingSettings` 대신 별도 struct `EditorStartupSettings`(Editor/EditorStartup — UE `[EditorStartup]` 절과 같음)에 둠(값 복사 struct에 allocator가 들지 않게), 시작 레벨·lastLevel은 셸 재료 `ShellStartupLevel`(세부 1·2 — 관찰자 대신 세대·revision 비교, 별칭은 `Aliases` 조회), 복구 결정은 `AutosaveRestoreWindow::IsSettled`, 시험 이름(38.4) |
| 4 | 2026-12-14 | SL2 세부: 경로 선택기 공개 재료(`PathPickerMode`·`PathPickerConfig`·`PathPickerExtension`·`ShellPathDialogArgs`), `OpenPathDialog`에 owner 인자(`OpenAssetPicker`와 같음)·`IsPathDialogOpen`, 내용은 Asset Browser `AssetPathPicker`(폴더 행을 `AssetBrowserRowHost`로 공용화), 이름 검사는 이름 바꾸기와 같은 문구(`ValidateNewName`), 만들기 전 `FindFreePath`로 점유 재확인, Tryout 판정 `NeedsFrames`·`SetTryout`, New Level 코드는 `ShellLevelsNewLevel.cpp` |
| 5 | 2026-12-14 | SL2 리뷰 반영: 점유 확인은 `IsPathAvailable`(숫자만인 이름 — `FindFreePath` 첫 후보가 `_2`), OK 때·물음 뒤 두 번, 조회 실패 문구 따로, 기본 폴더(열린 레벨이 `/Game` 아래일 때만·`/Game/Maps` 색인 확인), 닫기 실패 오류 대화상자, 폴더 두 번 누르기는 펼침(UE), 폴더 모드는 오류 줄 없음, 닫힌 선택기 알림 세대로 무시, 38.6절 10 |
| 6 | 2026-12-14 | SL3 세부: `PanelServices::mainFrameCommands`, 빈 화면 단추 글·툴팁은 명령 정의 문구, 정의가 없으면 Error 뒤 그 단추만 빠짐, self-check 단추 수, 코드는 `OutlinerViewEmpty.cpp` |
| 7 | 2026-12-14 | SL3 리뷰 반영: 간격 문구(`CustomDialog.ButtonGap`), 빈 자리 `SelfHitTestInvisible`, self-check는 보일 때만 켜짐 값 비교, 목록은 `Initialize` 전에만, 로그에 명령 id, 셸 안 목록 없음 Warning |
| 8 | 2026-12-15 | SL4 대기: AppInfoCommandLine CL1–CL4(파서·`HostCommandLineOptions`)가 없어 SL4는 CL4 뒤로 미룸(38.5) |
| 9 | 2026-12-28 | 숫자만인 이름의 새 레벨이 `2024_2`로 만들어지던 결함을 고침: `CreateLevel`이 복제 이름 규칙의 첫 후보를 썼다. `AssetNameChoice::Exact`를 넘겨 고른 이름 그대로 만들고, 이미 쓰면 `AlreadyExists`다 |
