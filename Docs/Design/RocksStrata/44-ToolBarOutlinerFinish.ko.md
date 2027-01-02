## 44. 툴바·아웃라이너·상태바 마감(UD 상세 설계)

상태: 개정 21(2027-01-02 — 44.4.7 뷰포트 툴바를 UE 뷰포트 전용 스타일과 순서로). 개정 20(2027-01-02 — 44.4.6 탭과 창 여백을 UE 값으로). 개정 19(2027-01-02 — Outliner 행의 UE 값). 개정 18(2027-01-01 — 44.4.1 5 살아 있는 겹침 `MenuEntryDesc::liveOverlay`). 개정 17(2026-12-24 — 44.4.1 1 선택지 콤보 `MenuEntryDesc::settingsCombo`). 개정 16(2026-12-24 — 44.4.5 11–13: 좁은 상태 표시줄, 정렬·잘림·여백 마감, 그래프 노드 띠). 개정 15(2026-12-24 — 44.4.5 화면 다듬기: 서랍 도킹·Settings는 아이콘만, 글자 단추 좌우 여백 8, 말줄임, 탭 아이콘, 빈 콤보 글). 개정 14(2026-12-23 — 지운 Actor를 되살리면 편집기 숨김도 돌아온다). 개정 13(2026-12-23 — 44.4.4 UD4 구현 결정과 리뷰 반영: 줄 요소를 따로 두지 않음, 배치 전 접기, 두 서랍 사이 초점). 개정 12(2026-12-23 — UD3 리뷰 반영: 긴 제안 목록 스크롤, 서랍 초점 되돌리기, 거부한 이력 보관. UD4 서랍 내용은 접을 때 옮김). 개정 11(2026-12-23 — 44.4.4 UD4 세부: 사이드바 탭, UD3c 정정). 개정 10(2026-12-23 — UD3a·UD3b 구현 결정: 이력 파일, 콘솔 키 글자, 구획 요소). 개정 9(2026-12-23 — 44.4.3 UD3 세부: 상태바 구획, 콘솔 입력, Dock in Layout). 개정 8(2026-12-23 — 44.4.2 UD2 구현 결정: 숨김 통지 경로, 끌어 칠하기의 World 줄, 보이기 명령의 켜짐 조건, viewport가 받는 선택 명령). 개정 7(2026-12-22 — 툴바 단추 여백과 viewport 툴바 구분선을 앞당김, STD298). 개정 6(2026-12-22 — 44.4.2 UD2 세부: 렌더 요청 없이 `IsVisible`에서 숨김, 내용 아닌 구조 단계로 기록). 개정 5(2026-12-22 — 툴바·상태바 높이와 묶음 구분선, 사이드바 탭 UD4). 개정 4(UD1 구현 중 정정). 개정 3(44.4.1 UD1 세부). 개정 2(리뷰 반영: UE 사실 정정, 선행 보강, 빠진 기본 조작). 개정 1은 초안(범위·UE 확인·결정 STD267–STD274·단계 UD1–UD3·렌더 요청 SP-RN3)이다. 단계마다 구현 전에 세부 절을 덧붙인다.

사용자 보고(2026-12-19, UE 5.8 스크린샷과 함께)가 범위를 정했다.

- "툴바 단추를 이렇게 깔끔하게. 아래쪽 화살표도 별로이고 단추 간격도 별로다. 디테일 차이다."
- "플레이 관련된 것은 묶음처럼 마감 처리를 해 주면 좋다."
- "자물쇠 아이콘: 안 잠기면 우리는 고리를 살짝 끊는데, 다른 프로그램은 고리 자체를 옆으로 튼다. 지금은 구분이 안 된다."
- "아웃라이너에 액터별로 표시 여부 등 부가 설정 단추가 있어야 한다."
- "하단 상태바가 두껍고 정리가 안 되어 있다. 머티리얼 에디터 서랍에서 출력 로그 도킹을 켜면 주 뷰의 출력 로그가 도킹되고 흐름이 이상하다."
- (2026-12-22) "상태바나 툴바의 높이를 컴팩트하게 하고, 특히 상태바는 묶음별로 세로 구분선으로 정리해야 한다." 함께 준 UE 스크린샷은 주 툴바의 모드 콤보 뒤·추가 묶음 뒤·플레이 묶음 뒤, 상태바의 서랍 단추 뒤·콘솔 입력 뒤 구분선을 가리킨다.
- (2026-12-22) "탭이 좌우측에 접혔다 펼쳐지는(사이드바) 기능이 있나? 언리얼은 이런 구성이 가능하다."

### 44.1 확인한 사실

UE 5.8(로컬 클론 `C:\github\UnrealEngine`, 경로는 `Engine/Source/` 아래):

- **주 툴바 스타일은 "AssetEditorToolbar"다.** "SlimToolBar"에 라벨을 끈 것이다(`Runtime/SlateCore/Private/Styling/StarshipCoreStyle.cpp` 2364–2465행).
  - 아이콘 20, 바탕 Panel·여백 (4, 6), 단추 SimpleButton 여백 (8, 4, 8, 4), 단추 칸 여백 (4, 0), 구분선 Recessed·여백 (4, -5)
  - 콤보는 SimpleComboButton이다. 아래 화살표는 `Starship/CoreWidgets/ComboBox/wide-chevron-down` 16×16, 화살표 여백 (1, 0, 2, 0)이다(1603–1611·2376–2377행).
  - Rocks `DefaultSlimToolBarStyle`(`UiCore/Private/Styles/ToolBarStyle.cpp`)은 이 값과 같다. 화살표 SVG(`Engine/Content/Ui/Icons/CoreWidgets/ComboBox/WideChevronDown.svg`)는 UI 세션이 만든 것이다(UE Slate 콘텐츠 SVG는 클론에 없다).
- **툴바 블록이 덮어쓰기 스타일에서 읽는 칸**(`Developer/ToolMenus` 아래 `SToolBarButtonBlock.cpp` 401·508행, `SToolBarComboButtonBlock.cpp` 253–384행): ButtonStyle(바탕·여백·전경색), ButtonPadding, ComboButtonStyle, ComboButtonPadding, IconSize, LabelPadding·IconPadding, bShowLabels, ToggleButton이다.
  - 구분선은 따로 된 블록이고 툴바 스타일을 쓴다(`SToolBarSeparatorBlock.cpp` 54행). 그래서 backplate 스타일의 구분선 여백은 항목 덮어쓰기로는 적용되지 않는다.
  - 테마·밀도가 바뀌면 블록이 스타일을 이름으로 다시 찾는다(`ToolBar::ApplyStyles`).
- **플레이 묶음은 backplate 스타일이다**(`Editor/EditorStyle/Private/StarshipStyle.cpp` 6173–6290행).
  - 항목마다 `FToolMenuEntry::StyleNameOverride`로 고른다(`Editor/UnrealEd/Private/Kismet2/DebuggerCommands.cpp` 575–690행 `FPlayWorldCommands::BuildToolbar`):

    | 항목 | 스타일 |
    |---|---|
    | Play(RepeatLastPlay) | `Toolbar.BackplateLeftPlay` |
    | Resume·Pause(한 칸, 하나만 보임) | `Toolbar.BackplateLeft` |
    | SingleFrameAdvance | `Toolbar.BackplateCenter` |
    | Stop | `Toolbar.BackplateCenterStop` |
    | LateJoin | `Toolbar.BackplateCenter` |
    | PlaySimulate·PossessEject(한 칸) | `Toolbar.BackplateCenter` |
    | PIECombo "Play Options"(툴팁 "Change Play Mode and Play Settings") | `Toolbar.BackplateRightCombo` |

  - 바탕은 모두 `FSlateRoundedBoxBrush(Dropdown)`이다. 모서리는 Left (4, 0, 0, 4), Center 0, Right (0, 4, 4, 0)이고 normal·hovered·pressed·disabled가 같은 바탕이다. 올림은 전경색으로만 보인다.
  - 여백:
    - Left: 단추 여백 (8, 2, 6, 2), 칸 여백 (10, 0, 0, 0), 구분선 여백 (0, 0, 8, 0)
    - Center: 단추 여백 (2, 2, 6, 2), 칸 여백 0
    - Right: 단추 여백 (2, 2, 8, 2), 칸 여백 (0, 0, 4, 0), 구분선 여백 (4, -5, 8, -5)
    - RightCombo: 단추 여백 (7, 2, 6, 2), 콤보 칸 여백 (1, 0, 8, 0), 구분선 여백 (8, 0, 8, 0)
  - RightCombo의 아래 화살표는 `Starship/Common/ellipsis-vertical-narrow` 6×24, 화살표 여백 (1, 0, 2, 0)이다.
  - 색:
    - Play 전경은 `AccentGreen`이다. 올림은 HSV 채도 ×0.5, 눌림은 명도 ×0.5다.
    - Stop 전경은 `AccentRed`이고 같은 규칙이다.
- **Play Options 메뉴**(`DebuggerCommands.cpp` 815–900행 `GeneratePlayMenuContent`):
  - 모드 묶음: Selected Viewport·Mobile Preview·New Editor Window·Standalone 등이다. 누르면 그 모드로 **바로 Play를 시작**하고 마지막 모드로 기억한다(`PlayInViewport_Clicked` 401행). 체크는 마지막 모드 표시다.
  - 안내 글 묶음 "LevelEditorPlayTip"(822행): 구분선 + "Launching a game (preview or on device) with a different mode will change your default 'Play' mode in the toolbar".
  - "Spawn player at..."(839행): Current Camera Location·Default Player Start.
  - "Multiplayer Options": Number of Players·Net Mode 등.
  - 설정 묶음 "LevelEditorPlaySettings"(888행)는 머리글이 없고 "Advanced Settings..."(`PlayInSettings`) 하나다. Editor Preferences의 Level Editor › Play 절을 연다.
  - 콤보는 play 중에 꺼진다(`CanShowNonPlayWorldOnlyActions`).
- **Add 콤보 아이콘은 두 겹이다**(`LevelEditorToolBar.cpp` 1480행, `StarshipStyle.cpp` 5238–5239행): 바탕 `MainToolbar/PlaceActorsBase` 20과 겹침 `MainToolbar/ToolBadgePlus` 20(`AccentGreen`)이다. 두 SVG는 클론에 있다(`Engine/Content/Editor/Slate/Starship/MainToolbar/`). 바탕 그림은 오른쪽 아래(9–20)를 비워 두고 배지가 그 자리를 채운다.
- **숨기기 명령**(`Editor/LevelEditor/Private/LevelEditorActions.cpp` 4578–4590행):
  - Toggle Selected Hierarchy Visibility = H, Show Selected Hierarchy = Shift+H, Show All = Ctrl+H(Mac Cmd+H).
  - 키 없는 명령: Show Only Selected, Show Selected, Hide Selected, Toggle Selected Visibility, Hide Selected Hierarchy.
- **아웃라이너 열**(`Editor/SceneOutliner/Private/`):
  - Actor 브라우저 기본 열은 Gutter "Visibility"(늘 보임, 순서 0), Item Label, Type이다(`SceneOutlinerModule.cpp` 228–242행).
  - "Unsaved"(순서 1)는 파티션 World에서만 기본으로 보인다. "Revision Control"은 버전 관리가 켜지고 외부 Actor 레벨일 때만 보인다. "Pinned"는 월드 파티션 Actor 고정 열이다(`SceneOutlinerPinnedColumn.cpp`). 사용자 스크린샷의 눈·★·핀 세 열은 파티션 레벨(Lvl_FirstPerson)의 모습이다.
  - Gutter(`SceneOutlinerGutter.cpp`):
    - 열 머리는 고정 폭 24, 머리 안쪽 여백 (4, 0, 0, 0), 아이콘 `Level.VisibleIcon16x`, 툴팁 "Visibility"다(320–335행).
    - 칸 툴팁은 "Toggles the visibility of this object in the level editor."다(347행).
    - 아이콘은 보임·숨김 × 올림·아님의 넷이다(`Level.VisibleIcon16x`·`VisibleHighlightIcon16x`·`NotVisibleIcon16x`·`NotVisibleHighlightIcon16x`).
    - 색(`GetForegroundColor` 236–254행):
      - 보이고, 행에 마우스가 없고, 선택되지 않았으면 투명이다. 숨긴 것만 늘 보인다.
      - 눈 위에 마우스가 있고 선택되지 않았으면 ForegroundHover다.
      - 그 밖에는 전경이다.
    - 누르기(`HandleClick` 155–188행)는 기록 "Set Item Visibility"를 연다. 누른 행이 선택에 들어 있으면 선택된 항목 모두에 적용하고, 아니면 그 항목에만 적용한다. 두 번 누르기도 같다.
    - 누른 채 끌면 지나가는 행에 같은 값을 칠한다(`FVisibilityDragDropOp`). 놓거나 캡처를 잃으면 기록을 닫는다.
    - 자식에게도 같은 값을 준다(`OnSetItemVisibility` 285–300행). 자식은 **Outliner 트리 자식**, 곧 부착 Actor다. Actor 쪽 `IsTemporarilyHiddenInEditor(true)`는 ChildActorComponent 부모만 본다. Rocks의 자식은 Outliner에 줄이 없고, 부모가 숨으면 그리지 않는다([EngineRuntime 47.5절](../EngineRuntime/47-ChildActor.ko.md)).
    - 폴더·레벨 행은 자식 중 하나라도 보이면 보임으로 친다(28행).
    - 열 정렬은 종류 우선, 다음 보임이다.
  - Actor 항목(`ActorTreeItem.cpp` 370–385행):
    - 바꾸기는 `SaveToTransactionBuffer(Actor, false)` 뒤 `SetIsTemporarilyHiddenInEditor`다. `Modify`를 부르지 않으므로 패키지가 dirty가 되지 않는다(임시·transient 값). 되돌리기는 된다.
    - 지운 Actor는 보이는 것으로 친다.
- **숨긴 Actor는 그리지 않는다.** `USceneComponent::ShouldRender`(`Runtime/Engine/Private/Components/SceneComponent.cpp` 3509–3518행)가 에디터 World에서 `!bHiddenEdTemporary && !Owner->IsHiddenEd()`를 직접 본다(`IsVisibleInEditor`는 bVisible만 본다). 숨기면 `MarkComponentsRenderStateDirty`로 proxy를 다시 만들고, 숨긴 컴포넌트는 proxy가 아예 없으므로 picking에서도 빠진다. 게임 World는 `UsesGameHiddenFlags`라 PIE에서는 보인다.
- **상태바**(`Editor/StatusBar/Private/SStatusBar.cpp` 571–640행, 스타일 `StarshipCoreStyle.cpp` 1957–1976행):
  - 높이는 `StatusBar.Height` 32다(`SBox` HeightOverride).
  - 가로로 구획이 놓이고 구획마다 Panel 바탕(`Brushes.Panel`)이다. 구획마다 좌우 여백 1을 두므로 이웃 구획 사이 틈은 **2픽셀**이고(바깥 끝만 1) 그 틈으로 바탕(Background)이 보인다.
    - 서랍 단추: **단추마다 따로 된 구획**이다(Content Drawer·Output Log — `SWidgetDrawer.cpp` 443행 단추 여백 (2, 0), 587행 슬롯 여백 (1, 0)).
    - 콘솔 입력: Output Log 서랍의 CustomWidget인 `FOutputLogModule::MakeConsoleInputBox` → `SConsoleInputBox`("Cmd" 콤보 + 입력 상자)이고, 따로 된 구획이다(`StatusBarSubsystem.cpp` 568행 안쪽 여백 (6, 0)).
    - 메시지 구획(채움, 안쪽 여백 (6, 0), 가운데 맞춤)
    - 오른쪽 툴바 구획(`MakeStatusBarToolBarWidget`)
    - 진행 막대 구획(안쪽 여백 (6, 0))
    - 패널 서랍 소환 단추
  - 단추 스타일 `StatusBar.StatusBarButton`은 NoBorder, 전경 Foreground, 여백 (2, 2, 2, 2)·눌림 (2, 3, 2, 1)이다. 콤보는 SimpleComboButton이다.
  - 콘솔 입력은 PIE가 돌면 PIE World로, 아니면 에디터로 명령을 보낸다.
  - 에셋 에디터 창도 같은 상태바를 단다(`SStandaloneAssetEditorToolkitHost.cpp` 228–240행 — `GetStatusBarCreationOptions` 기본 `Default`). 사용자도 UE 머티리얼 에디터에서 확인했다(2026-12-19).
- **Output Log "Dock in Layout"**(`Developer/OutputLog/Private/SOutputLog.cpp` 2461·2495–2520행):
  - 서랍의 필터 설정을 내보낸 뒤 활성 탭의 탭 관리자로 `OutputLog` 탭을 연다.
  - Output Log는 **전역 nomad 탭 하나**다(`OutputLogModule.cpp` 172행). `FTabManager::InvokeTab_Internal`(`Runtime/Slate/Private/Framework/Docking/TabManager.cpp` 1705–1781행)은 살아 있는 탭이 있으면 그 탭을 앞으로 가져온다(그 창을 앞으로 올리고 탭을 깜빡인다). 자기 배치에 그 탭 자리가 없으면 nomad 탭이라 전역 탭 관리자, 곧 주 창에 연다. 머티리얼 에디터 배치에는 OutputLog 자리가 없으므로 **머티리얼 에디터 서랍에서 눌러도 주 창에 붙고 주 창이 앞으로 온다.**
  - 탭이 어디든 이미 있으면 단추 글이 "Focus On Docked"로 바뀐다(2461행).

Rocks 코드(`feature/rocks-strata` 2026-12-19):

- 주 툴바(`EditorFramework/Private/Shell/ShellToolBar.cpp`)의 Play 묶음은 Play·Resume·Pause·Skip·Stop 명령 항목이다(35.14절 4). Play Options 콤보는 없다.
- 메뉴 항목 기술(`MenuEntryDesc`)에 스타일 덮어쓰기 칸이 없다. 툴바(`ToolElements/ToolBars/ToolBarBuilder`)는 툴바 하나에 스타일 하나다.
- `ColorRef`(`UiCore/ColorRef.h`)는 테마 슬롯이나 고정값만 가진다. "테마 색의 채도 ×0.5"처럼 테마를 따라가는 파생 색을 나타낼 수 없다. 스타일 등록 자리는 `UiCore/Private/StyleSet.cpp` `AddEditorStyles`다.
- 잠금 해제 아이콘 `Engine/Content/Ui/Icons/Common/Unlock.svg`(커밋된 판)는 잠금(`Lock.svg`)과 몸통이 같고 고리 오른쪽 다리만 없다. worktree에는 STD271 모양으로 바꾼 판이 커밋 전으로 있다.
- Actor에 에디터 임시 숨김 상태가 없다. 아웃라이너 열은 Item Label·Type이다(24장 STD63 — "보이기 눈은 viewport 뒤"). 열 머리(`HeaderRow`)는 글자만 받는다. 정렬(STD64 `ApplySort`)은 Label·Type만이다.
- 편집 기록부는 Transaction마다 패키지를 dirty로 만든다(15장, 19.3절). UE `SaveToTransactionBuffer(bMarkDirty=false)`에 해당하는 "dirty 없는 기록"이 EditorBackend에 없다. transient·EditorOnly 필드가 기록되는지도 확인되지 않았다.
- 렌더 장면의 에디터 표시는 SP-RN2(렌더러 49장 개정 494 — `SetEditorSelection`, 이 worktree에는 아직 없음)가 선택 표시만 다룬다.
- 콘솔 실행 경로는 `ConfigContext::ExecuteConsoleLine`이 있으나 Strata 어디에도 `OutputLog` `onCommand`가 이어져 있지 않다(21장 STD39 "콘솔 입력 줄은 두지 않는다").
- Output Log 서랍의 Dock in Layout은 20장 STD161("공통 머리 줄, 설정 복사 안 함 — 한계")대로 주 창 패널을 열기만 하고 주 창을 앞으로 올리지 않는다. 그래서 에셋 에디터 창에서 누르면 보이는 변화가 없다(사용자 보고의 "흐름이 이상하다").
- Tryout에는 플레이어 시작 위치(카메라 위치·Player Start)와 여러 인스턴스가 없다(35장). Editor 쪽 Tryout 설정 절이 없고, 설정 화면을 특정 절로 여는 공개 API도 없다(`SettingsView::ShowSection`은 private).

- **사이드바 탭**(`Runtime/Slate/Private/Framework/Docking/STabSidebar.cpp`, `SDockingTabStack.cpp`, `SDockingArea.cpp`, `TabManager.cpp`):
  - 탭 오른쪽 클릭 메뉴 Options 묶음의 "Hide Tabs" 다음이 "Dock to Sidebar"다(`SDockingTabStack.cpp` 748행). 메이저 탭·잠긴 탭·탭 관리자가 막은 탭에는 항목이 없다(1297행). 저장할 수 있는 탭이고 독 영역에 탭이 둘 이상일 때만 켜진다(1290행).
  - 어느 쪽에 붙는지는 독 영역을 좌우 반으로 나눠 탭과 겹치는 넓이가 큰 쪽이다. 같으면 오른쪽이다(`SDockingArea.cpp` 477행).
  - 사이드바는 창 가장자리의 세로 단추 줄이다. 단추마다 아이콘 16(여백 (0, 5)), 세로로 돌린 이름(넘치면 말줄임), 고정 단추가 있다. 고정 단추는 고정됐거나 hover이거나 활성일 때만 보인다. 단추 크기는 패널 탭 크기의 가로세로를 바꾼 것이고, 모자라면 고르게 줄어든다. 탭이 없으면 사이드바가 사라진다.
  - 단추를 누르면(누르는 순간) 그 탭이 서랍으로 미끄러져 나온다. 활성 탭 단추를 다시 누르거나 초점이 밖으로 가면 닫힌다. 고정한 탭은 닫히지 않는다. 고정은 사이드바마다 하나다.
  - 서랍 폭은 창 폭에 대한 비율이고 끌어서 바꾼다. 처음 비율은 옮기기 전 탭 폭이다.
  - 단추 오른쪽 클릭 메뉴는 "Undock from Sidebar"(원래 자리로)와 "Close Tab"이다.
  - 배치 파일은 탭마다 `SidebarTab` 상태·쪽·비율·고정을 저장한다(`TabManager.cpp` 581–585행). 고정한 탭은 다시 열 때 바로 펼친다.

### 44.2 결정

| 결정 | 내용 | 버린 안 | 상태 |
|---|---|---|---|
| STD267 | **메뉴 항목 스타일 덮어쓰기(UE `StyleNameOverride`).** `MenuEntryDesc`에 `styleName`을 더한다. 툴바 채우기는 그 이름의 `ToolBarStyle`을 활성 스타일 집합에서 찾아 그 칸만 그 스타일로 짓는다. 읽는 칸은 UE 블록과 같다: 단추 스타일(바탕·여백·전경색), 단추 여백, 콤보 단추 스타일, 콤보 여백, 아이콘 크기, 라벨·아이콘 여백, 라벨 보임, 토글 단추. 구분선은 UE처럼 툴바 스타일을 쓴다(구분선 여백 덮어쓰기는 하지 않는다). 테마·밀도가 바뀌면 이름으로 다시 찾는다. 이름이 없으면 Warning 한 번 뒤 툴바 스타일이다. `ToolBarBuilder`에 칸별 스타일 이름을 받는 추가 함수를 둔다(UI 툴킷 — UE `FMultiBlock::StyleNameOverride`, 동적 채우기 `fill.toolBar`도 같은 함수를 쓴다, UI 세션에 알림) | 셸이 그 칸만 따로 그린 위젯을 끼우기 — 명령·켜짐·툴팁 연결을 다시 만든다 | 권장안 |
| STD268 | **backplate 스타일 여섯을 UE 값으로 등록한다.** `Toolbar.BackplateLeft`·`LeftPlay`·`Center`·`CenterStop`·`Right`·`RightCombo`(44.1 값 그대로, Play 초록·Stop 빨강)다. 에디터 스타일 집합에 둔다(UE `StarshipStyle` — 에디터 몫). 올림·눌림 색은 테마를 따르는 파생 색으로 둔다: `ColorRef`에 테마 슬롯 + HSV 배율(채도·명도)을 더한다(`ColorRef::FromThemeScaled` — UI 툴킷, UI 세션에 알림) | 스타일을 지을 때 색을 굳히기(UE) — 테마를 바꾸면 Play 초록이 옛 테마 값으로 남는다. 테마 바뀔 때 스타일 다시 짓기 — 스타일 집합 전체를 다시 지어야 한다 | 권장안 |
| STD269 | **플레이 묶음은 UE 순서·스타일이다.** Play(LeftPlay) · Resume/Pause(Left — 세션이 돌 때 Play 자리) · Skip(Center — UE SingleFrameAdvance) · Stop(CenterStop) · "Play Options" 콤보(RightCombo, ⋮, 툴팁 "Change Play Mode and Play Settings")다. 콤보는 Tryout이 돌 때 꺼진다. 메뉴는 Tryout이 가진 것만 UE 순서로 둔다: 모드 묶음 "Selected Viewport"(누르면 바로 Tryout 시작, 마지막 모드 체크 표시), 안내 글 묶음(구분선 + UE 문구). "Spawn player at..."·"Multiplayer Options"·"Advanced Settings..."는 Tryout에 플레이어 시작 위치·여러 인스턴스·Tryout 설정 절이 없어 두지 않는다. 없는 모드(Mobile Preview·New Editor Window·Standalone·Simulate·VR)도 넣지 않는다(11장 차이표 — Tryout이 갖추면 같은 자리에 더한다. "Advanced Settings..."는 Editor Tryout 설정 절과 설정 화면을 절로 여는 공개 API가 생길 때다) | 콤보 없이 — UE 묶음의 오른쪽 마감이 없다. 빈 설정 절을 여는 "Advanced Settings..." — 열 것이 없다 | 권장안 |
| STD270 | **Add 콤보 아이콘은 바탕 + 초록 겹침이다(UE `FSlateIcon` overlay).** 툴바 단추 아이콘에 겹침 아이콘 칸(`MenuAction::overlayIcon`, 색 `AccentGreen`)을 더하고 Add 콤보가 쓴다. 넘침 메뉴(툴바 폭이 모자랄 때의 메뉴)에서도 같이 그린다. SVG는 직접 만든다: UE `PlaceActorsBase`·`ToolBadgePlus`는 치수 기준(바탕은 오른쪽 아래 9–20을 비움)으로만 쓰고 복사하지 않는다 | 한 장 SVG에 초록을 박기 — 테마 색을 따르지 않는다 | 권장안 |
| STD271 | **잠금 해제 아이콘은 고리를 옆으로 연 모양이다.** 몸통은 왼쪽으로 1.5 옮기고, 고리는 오른쪽으로 비켜 왼쪽 다리만 몸통 안에 꽂힌다(흔한 "열린 자물쇠" 모양 — 사용자 보고). 잠금 아이콘과 같은 선 굵기 1.5·모서리 1이다. UI 세션의 자체 제작 아이콘(UW4s)이므로 바꾼 뒤 알린다 | 고리 다리만 끊기(지금) — 16픽셀에서 잠금과 구분되지 않는다 | 사용자 요청 |
| STD272 | **아웃라이너 눈(Visibility) 열을 UE Gutter 그대로 둔다(24장 STD63의 "viewport 뒤" 해소).** 열 머리 고정 폭 24·머리 아이콘 눈·열 메뉴 이름 "Visibility", 칸 아이콘 넷·색 규칙·누르기(선택 전체 또는 그 항목)·끌어 칠하기·자식(부착 Actor) 전파·폴더 행 규칙·기록 "Set Item Visibility"·정렬(종류 다음 보임)을 44.1대로 한다. 상태는 Actor의 에디터 전용 임시 숨김(`temporarilyHiddenInEditor` — transient, 저장하지 않음)이다. 기록은 되나 패키지를 dirty로 만들지 않는다(EditorBackend "dirty 없는 기록" 선행). Outliner는 이 바뀜을 보고 다시 그린다. 지운 Actor를 되돌리기로 되살리면 지울 때의 숨김도 돌아온다(저장하지 않는 값이라 삭제 기록이 따로 쥔다 — UE는 같은 객체를 되살려 남는다). 레벨을 다시 열면 모두 보임으로 돌아간다. Tryout 복제에서는 숨김이 빠진다(EditorOnly 빼기, 35장 STD176 — UE PIE와 같다). 숨긴 Actor의 컴포넌트는 에디터 viewport에 그리지 않고 picking·사각형 선택에서 뺀다(렌더 요청 SP-RN3). "Unsaved"·"Pinned"·"Revision Control" 열은 Rocks에 파티션 World·외부 Actor·버전 관리 연결이 없어 두지 않는다(11장 차이표 — 생기면 같은 조건으로 더한다) | 컴포넌트 `visible` 값 바꾸기 — 저장 값을 dirty로 만들고 게임에도 남는다. 셋 다 지금 두기 — 누를 일이 없는 열이다 | 권장안 |
| STD275 | **숨기기 명령을 UE 이름·키로 둔다.** Toggle Selected Hierarchy Visibility(H), Show Selected Hierarchy(Shift+H), Show All(Ctrl+H), Show Only Selected, Show Selected, Hide Selected, Toggle Selected Visibility, Hide Selected Hierarchy다. 레벨 편집 명령 문맥(viewport·Outliner)에 등록하고, UE처럼 viewport·Outliner 문맥 메뉴의 Visibility 묶음에서 부른다. 모두 STD272와 같은 기록·같은 상태를 쓴다 | 눈 열만 — 기본 조작 키가 빠진다 | 권장안 |
| STD273 | **상태바는 UE 구성·치수다.** 높이 32, 구획(서랍 단추마다 · 콘솔 입력 · 메시지 채움 · 오른쪽 툴바 · 진행)마다 Panel 바탕, 구획 좌우 여백 1(이웃 틈 2픽셀), 단추 스타일 `StatusBar.StatusBarButton`이다. 콘솔 입력("Cmd" 콤보 + 입력 상자 — UE `SConsoleInputBox`)은 Output Log 서랍의 덧붙임 위젯이고 Rocks 콘솔 명령 실행(`ConfigContext::ExecuteConsoleLine` — CVar 콘솔)에 잇는다. Tryout이 돌면 Tryout 세션 문맥으로, 아니면 셸 문맥으로 보낸다(UE PIE 규칙). 21장 STD39("콘솔 입력 줄은 두지 않는다")를 고친다. 주 창과 에셋 에디터 창이 같은 상태바를 쓴다(지금처럼, UE와 같음) | 지금(46픽셀, 한 덩어리 바탕) — 사용자 보고 "두껍고 정리가 안 되어 있다" | 사용자 요청 |
| STD274 | **"Dock in Layout"은 UE 흐름 그대로 한 Output Log 탭을 앞으로 가져온다(UE `OnDockInLayoutClicked` + nomad 탭).** 서랍 필터 설정을 넘긴 뒤 주 창의 Output Log 패널을 연다. 이미 열려 있으면 그 패널을 앞으로 가져온다. 어느 경우든 **주 창을 앞으로 올리고 패널 탭을 깜빡인다**(UE `DrawAttention`). 서랍은 닫는다. 패널이 이미 있으면 단추 글은 "Focus On Docked"다. 에셋 에디터 창은 자기 Output Log 패널을 두지 않는다(UE 한 인스턴스 규칙). 20장 STD161(설정 복사 안 함)을 고친다 | 서랍을 단 창의 배치에 붙이기 — UE와 다르고 Output Log가 창마다 여럿 생긴다. 지금(주 창 패널만 열고 창은 그대로) — 에셋 에디터에서 누르면 보이는 변화가 없다(사용자 보고) | 권장안(UE) |
| STD280 | **툴바와 상태바는 UE 높이이고 묶음마다 세로 구분선이 있다.** 주 툴바·에셋 에디터 툴바는 스타일 값(아이콘 20 + 단추 여백 4·4 + 바탕 여백 6·6)의 합 40을 넘지 않는다. 더 크면 늘린 원인(칸 최소 높이·바깥 여백)을 없앤다. 주 툴바 구분선은 UE처럼 메뉴 묶음 경계에서 나온다: 저장 \| 모드 \| 추가 묶음 \| 플레이 묶음. 상태바는 높이 32이고 STD273의 구획 틈(2픽셀, 바탕 색)이 구분선이다. 서랍 단추마다·콘솔 입력 뒤·오른쪽 툴바의 묶음마다·진행 앞에 선다. 빈 구획은 틈도 남기지 않는다 | 상태바에 선을 따로 그리기 — UE는 구획 틈이고, 선과 틈이 겹치면 두 줄이 된다 | 사용자 요청 |
| STD281 | **탭을 좌우 사이드바로 접는다(UE `STabSidebar`).** 메뉴·쪽 정하기·단추·서랍·고정·폭·저장을 44.1의 UE 동작대로 `DockManager`에 넣는다(UI 툴킷 15장 G7의 사이드바 몫). 주 창과 에셋 에디터 창이 함께 쓴다. 고정 단추는 SVG(`Icons.Pinned`·`Icons.Unpinned`)다. 배치 파일에 칸이 늘므로 형식을 올린다 | 상태바 서랍(`DrawerBar`)만 쓰기 — 아래쪽 전용이고 독 탭을 옮겨 담지 못한다 | 사용자 요청 |
| STD298 | **툴바 콤보 단추는 옆 단추와 여백이 같고, viewport 툴바도 묶음마다 세로 구분선이 있다.** `SlimToolBar` 콤보의 단추 여백은 (8, 4), 칸 여백은 좌우 4다. viewport 툴바 묶음은 모드 넷 \| 좌표계 \| Camera·View Modes \| Show·Performance and Scalability·Settings다. 높이는 그대로 28(단추)·40(툴바)이다 | UE 값(단추 여백 (2, 1), 칸 여백 0) — 올림 바탕이 아이콘과 화살표에 붙어 답답하다. 구분선 없이 간격만 — 묶음이 읽히지 않는다 | 사용자 요청(2026-12-22 "좌우로 마진이 너무 없음", "각 그룹별 세로 구분선") |

### 44.3 구조

```text
ShellToolBar (EditorFramework)
  Play 묶음: MenuEntryDesc.styleName = Toolbar.Backplate*  (STD267·STD269)
  Play Options 콤보: Selected Viewport · 안내 글  (STD269)
  Add 콤보: MenuAction.overlayIcon = ToolBadgePlus(AccentGreen)  (STD270)
MenuRegistryFill → ToolBarBuilder: 칸별 ToolBarStyle(이름 — 테마 바뀌면 다시 찾음)  (UI 툴킷)
에디터 스타일 집합: Toolbar.Backplate* 여섯, ColorRef 파생 색  (STD268)

OutlinerView (LevelEditor)
  열: Visibility(24) · Item Label · Type
  눈 누르기·끌기, 숨기기 명령(H·Shift+H·Ctrl+H …)
    → EditCommands dirty 없는 기록 "Set Item Visibility" → Actor temporarilyHiddenInEditor
    → RenderSceneSubsystem 에디터 숨김(SP-RN3) · picking·사각형 선택 제외

StatusBar (EditorFramework 셸 — 주 창·에셋 에디터 창)
  [Content Drawer] [Output Log] [Cmd ▾ 입력] [메시지 ……] [툴바] [진행]
  Cmd 입력 → ExecuteConsoleLine(Tryout 문맥 또는 셸 문맥)
  Output Log 서랍 Dock in Layout → 주 창 Output Log 패널 + 주 창 앞으로·탭 깜빡임
```

### 44.4 세부

단계마다 구현 전에 덧붙인다(UD1부터). UD2 세부에는 숨긴 Actor를 Outliner에서 고를 때의 gizmo·선택 표시를 UE 동작으로 확인해 적는다.

#### 44.4.1 UD1 세부(개정 4)

**1. 칸별 스타일(UI 툴킷 — STD267).**
- 블록마다 칸 스타일 이름(복제해 쥔 문자열, 비면 툴바 스타일)을 둔다. 들여쓰기 마커(`noIndent`)처럼 빌더·툴바가 블록과 같은 길이의 목록으로 쥔다(`ToolBar::InitArgs::styleNames`). `ToolBarBuilder::SetNextBlockStyle(StringView)`는 다음에 더하는 블록 하나에 이름을 준다(버튼·토글·콤보·위젯 — 구분선은 받지 않고 이름을 그대로 다음 블록에 넘긴다, UE 구분선은 툴바 스타일).
- `ToolBar`는 칸마다 쓰는 스타일을 칸 정보(`BlockCell`)에 쥔다. 이름이 있으면 활성 스타일 집합에서 `ToolBarStyle`을 찾는다. 못 찾으면 블록 번호·이름을 적은 Warning 한 번(같은 이름은 다음 스타일 바뀜까지 다시 남기지 않는다) 뒤 툴바 스타일로 짓는다.
- 칸 스타일에서 읽는 것: 단추 스타일·토글 스타일·콤보 스타일, 칸 여백(버튼 `buttonPadding` 좌우, 콤보 `comboButtonPadding`), 아이콘 크기·여백, 라벨 스타일·여백, 라벨 보임(`showLabels` — 칸의 덮어쓰기(`SetNextBlockLabelVisibility`, 51.6절), 툴바의 덮어쓰기, 이 값의 차례다, UE `bShowLabels`·`LabelVisibility` 순서). 넘침 메뉴 항목은 칸 스타일을 쓰지 않는다(UE 메뉴 항목과 같다).
- `ApplyStyles`는 툴바 스타일과 함께 칸 이름도 다시 찾고, 어느 하나라도 바뀌면 다음 프레임에 그 블록들을 다시 짓는다(테마·밀도 바뀜 — 명시 스타일 툴바도 칸 이름은 다시 찾는다).
- 메뉴 등록부: `MenuEntryDesc::styleName`(Action·Command·SubMenu, 비면 없음)을 툴바 채우기가 `SetNextBlockStyle`로 넘긴다. 메뉴 채우기는 무시한다.
- `MenuEntryDesc::settingsCombo`(SubMenu 전용, 기본 false)를 주면 툴바 채우기가 `AddComboButton` 대신 `AddSettingsComboButton`을 부른다(UE `FToolMenuEntry::InitComboButton`의 `bSimpleComboBox` — `SToolBarComboButtonBlock.cpp` 105·210·255행). 앞 단추에 맞닿은 세로 말줄임만 보이고, 글은 접근 이름과 넘침 메뉴의 하위 메뉴 이름이다. 켜짐은 아래와 같다. SubMenu가 아닌 항목에 주면 `AddEntry`가 InvalidArgument다. 메뉴 채우기는 무시한다. 메시 편집기의 재임포트 펼침이 쓴다(MeshEditor 10.13절 7).
- SubMenu 항목의 `action.canExecute`를 툴바 콤보 켜짐에 쓴다(Play Options가 Tryout 중에 꺼진다 — UE `CanShowNonPlayWorldOnlyActions`). 지금은 SubMenu가 icon·toolTip만 쓴다.

**2. 파생 테마 색(UI 툴킷 — STD268).** `ColorRef`에 `saturationScale`·`valueScale`(기본 1)을 더하고 `static Result<ColorRef> FromThemeScaled(ThemeSlot, float saturationScale, float valueScale)`를 둔다. 배율이 유한하지 않거나 음수면 InvalidArgument다. `Resolve`는 테마 색(선형)을 HSV로 바꿔 채도·명도에 배율을 곱하고 0..1로 자른 뒤 되돌린다(UE `LinearRGBToHSV` → `HSVToLinearRGB`, 알파 그대로). 배율이 둘 다 1이면 지금과 같은 값이다.

**3. backplate 스타일 여섯(에디터 스타일 집합 — STD268).** `AddEditorStyles`에 `Toolbar.BackplateLeft`·`LeftPlay`·`Center`·`CenterStop`·`Right`·`RightCombo`를 `ToolBarStyle`로 등록한다. 바탕은 `SlimToolBar`를 복사해 아래만 바꾼다(44.1 값):
- 단추 네 상태 바탕: `Dropdown` 둥근 상자, 모서리(왼쪽 위·오른쪽 위·오른쪽 아래·왼쪽 아래) Left (4, 0, 0, 4) · Center 0 · Right (0, 4, 4, 0).
- 단추 여백: Left (8, 2, 6, 2), Center (2, 2, 6, 2), Right (2, 2, 8, 2), RightCombo (7, 2, 6, 2). 칸 여백(`buttonPadding`): Left (10, 0, 0, 0), Center·Right 0(Right의 칸 오른쪽 4는 UE 값 (0, 0, 4, 0)).
- LeftPlay·CenterStop 전경: normal `AccentGreen`·`AccentRed`, hovered `FromThemeScaled(·, 0.5, 1)`, pressed `FromThemeScaled(·, 1, 0.5)`. disabled는 SlimToolBar 값.
- RightCombo: 콤보 단추 바탕은 Right 모서리, 콤보 칸 여백 (1, 0, 8, 0), 아래 화살표는 새 SVG `Common/EllipsisVerticalNarrow`(6×24, 자체 제작 — 세로 점 셋), 화살표 여백 (1, 0, 2, 0).
- 구분선 여백 값은 스타일에 적어 두되 쓰이지 않는다(1 — UE와 같다).

**4. 플레이 묶음(EditorFramework `ShellToolBar` — STD269).**
- 항목 스타일: Play → `LeftPlay`, Resume·Pause → `Left`, Skip → `Center`, Stop → `CenterStop`, 새 SubMenu "PlayOptions"(라벨 "Play Options", 툴팁 "Change Play Mode and Play Settings", 아이콘 없음 — 라벨은 툴바가 숨기므로 화살표만 보인다) → `RightCombo`.
- Play Options 메뉴(새 메뉴 `Shell.MainToolBar.PlayOptions` — 셸 메뉴 이름 규칙): 묶음 "Modes"(머리글 "Modes")의 "Selected Viewport"(툴팁 "Play this level in the active level editor viewport", 아이콘 Play, 누르면 Tryout 시작 요청 — 켜짐은 Play와 같은 `CanPlay`, 체크 항목 — UE `PlayInViewport`가 `EUserInterfaceActionType::Check`이고 지금은 모드가 하나라 늘 체크), 묶음 "Tip"(동적 묶음 — 구분선 + 흐린 안내 글 위젯, UE `WrapTextAt(250)`·여백 `(16, 3)`). 콤보 켜짐은 Tryout 세션이 없을 때다(`!HasSession`).
- 문구는 셸 툴바 Loc 키 `Shell.ToolBar.*`로 둔다(같은 파일의 기존 키와 같은 접두). 이름 상수는 `ShellMenuNames.h`(`ShellToolBarPlayOptionsEntry`·`ShellPlayOptionsMenuName`·묶음 둘·항목 하나)에 둔다.
- 셸 self-test는 Play 묶음 끝의 콤보, 칸 스타일 이름(`ToolBar::BlockStyleName`)과 실제 칸 스타일(`BlockStyle` — 툴바 스타일과 다름), Add 겹침, 콤보 켜짐을 본다.

**5. 겹침 아이콘(UI 툴킷 — STD270).** `MenuAction`에 `overlayIcon`(VectorImageKey)과 `overlayColor`(ColorRef, 기본 전경)를 더한다. 툴바 단추·콤보와 메뉴 항목(넘침 메뉴 포함)이 아이콘 위에 같은 크기·같은 자리로 겹쳐 그린다. Add 콤보는 바탕 `Toolbar/AddContent`(기존 파일을 바꾼다 — 20×20 정육면체, 왼쪽 면 흰색·윗면과 오른쪽 위 반투명, 오른쪽 아래 비움, UE `PlaceActorsBase` 치수 기준)와 겹침 `Toolbar/AddContentBadge`(새 파일 — 오른쪽 아래 둥근 끝 더하기, `AccentGreen`, UE `ToolBadgePlus` 치수 기준)를 쓴다. 두 SVG는 직접 그린다(UE 파일을 복사하지 않는다). 시험용 접근자 `MenuRow::OverlayIcon`·`OverlayColor`를 둔다.

겹침이 상태를 알리는 배지면 `MenuEntryDesc::liveOverlay`(2027-01-01)를 준다. 단추가 프레임마다 물어 그림만 바꾸고, 빈 그림이면 겹침이 없다. 항목을 다시 등록해 배지를 바꾸면 안 된다: 등록부가 바뀌면 주 툴바, 상태 막대, 모든 에셋 에디터의 툴바가 다시 지어지고 그때 열려 있던 메뉴가 닫힌다. Assistant 단추가 그렇게 하고 있어서 에이전트가 일을 시작하고 끝낼 때마다 툴바가 깜박였다. 툴바를 다시 지을 때 첫 프레임에 기본 모양이 보이던 것은 UiToolkit 32장의 "첫 모양"에서 고쳤다.

**6. 확인.** snapshot 주 툴바를 4배로 잘라 UE 5.8 스크린샷과 나란히 본다: 바탕판 모서리·높이, Play 초록·Stop 빨강, 칸 사이 틈(Left 앞 10), ⋮ 화살표, Add 겹침, 잠금·잠금 해제 16픽셀 구분.

#### 44.4.2 UD2 세부(개정 6·8)

**1. 숨김 상태(World).** `Actor`에 `ROCKS_NATIVE() bool temporarilyHiddenInEditor_`를 둔다. 자리는 모든 빌드에 있다(리플렉션 선언은 조건 블록 안에 둘 수 없다 — RMC2501). 읽고 쓰는 `IsTemporarilyHiddenInEditor`·`SetTemporarilyHiddenInEditor`는 `#if ROCKS_WITH_EDITOR_DATA` 안에 있어 쿠킹 빌드에서는 늘 거짓이다.
- 리플렉션 필드가 아니다. 저장·복제·Tryout 복제·Details에 저절로 나오지 않는다(STD272의 "transient"를 가장 좁게 지킨다).
- setter는 값이 바뀌면 이 Actor의 SceneComponent마다 보임 바뀜(`NotifyVisibilityChanged`)을 알린다. 부착 자식은 건드리지 않는다(전파는 편집기 몫 — UE도 항목마다 준다).

**2. 그리지 않기(SP-RN3 취소).** `SceneComponent::IsVisible`이 편집 World(`WorldKind::Editor`)에서 소유 Actor의 숨김을 본다(UE `ShouldRender`와 같은 자리).
- 메시·광원·안개·모양 선·아이콘이 모두 이 함수를 읽으므로 장면에서 빠진다. 그려지지 않으니 picking·사각형·외곽선에서도 빠진다. 렌더러의 숨김 표시(SP-RN3)는 필요 없다.
- 게임·Tryout World는 이 값을 보지 않는다. 라이트맵 굽기도 보지 않는다(Ignis는 `GetVisibleFlag`를 쓴다).

**3. 기록(EditorBackend).** 숨김은 문서 내용이 아니다. 선택 단계(`SelectionStep`)와 같은 꼴의 구조 단계 `ActorVisibilityStep`으로 기록한다.
- `ChangesContent` 거짓(문서 revision 그대로), `VisitPackageAnchors` 없음(패키지 깨끗), 객체를 붙잡지 않는다. 담는 것은 바뀐 Actor 목록과 뒤 값이다(앞 값은 그 반대 — 이미 그 값인 Actor는 넣지 않는다).
- 적용할 때 없는 Actor는 건너뛴다(UE는 지운 Actor를 보이는 것으로 친다).
- 명령은 `WorldCommands::SetActorsHidden(header, actors, hidden)`이다. 하나도 바뀌지 않으면 기록 없이 성공이다. 열린 Transaction 안이면 그 안의 단계가 된다(끌어 칠하기 하나 = 기록 하나 "Set Item Visibility").
- 문서는 숨김이 바뀔 때마다 `WorldDocument::VisibilityRevision`을 올린다. 바뀜은 `DocumentListener::OnVisibilityChanged`(기본 구현은 빈 함수)로도 알린다. Outliner는 이 통지로 눈 칸과 정렬을 다시 맞추고(트리를 다시 짓지 않는다), 선택 외곽선은 viewport를 다시 그리게 한다.

**4. 눈 열(Outliner).** 열 순서는 [Visibility 24 고정][Item Label][Type]이다.
- 머리는 아이콘(`HeaderColumnArgs::content` — 16×16 `Icons/Common/Visible.svg`)이고 `label`은 "Visibility"(열 메뉴 이름), 툴팁 "Visibility", 숨길 수 없다(`hideable` 거짓 — UE Gutter는 늘 보임).
- 칸은 새 요소 `OutlinerVisibilityCell`이다: 16×16 SVG `Visible`·`Hidden`(UE의 올림 아이콘 둘은 같은 그림에 색만 다르게 한다 — Rocks SVG는 색을 입힌다). 색 규칙은 44.1의 `GetForegroundColor`와 같다.
- 누름은 선택으로 가지 않는다. 누른 행이 선택에 있으면 선택 모두, 아니면 그 항목이다. 값은 누른 항목의 반대다. 부착 자손에게도 준다.
- 누른 채 지나가는 행에 같은 값을 칠한다. 뗌·capture 잃음에서 기록을 닫는다. 칸이 capture를 쥐고 본체가 포인터 자리의 행을 찾는다(끌어 놓기 기능을 쓰지 않는다 — 놓을 곳 표시가 필요 없다).
- World 줄은 자식 중 하나라도 보이면 보임이고(레벨이 비면 보임), 누르면 모든 Actor에 준다. 다른 행에서 누른 채 지나갈 때는 칠하지 않는다(한 번 스치면 레벨 전체가 바뀐다).
- 전파와 World 줄은 UE처럼 트리의 자식을 쓴다. 검색으로 걸러진 자식에는 주지 않는다.
- 빠르게 끌어 건너뛴 행은 지나간 선을 따라 채운다. 포인터가 눈 열을 벗어난 동안은 칠하지 않는다(UE `OnDragEnter`는 눈 칸에서만 온다).
- 정렬: 머리를 누르면 숨긴 것 먼저(오름차순)다(UE `SortItems` — 보임 bool의 `<`). 같은 값은 이름 순이다. 끌어 칠하는 동안은 다시 정렬하지 않고 뗀 뒤에 한 번 한다(행이 포인터 밑에서 움직이지 않게).

**5. 명령(레벨 편집 셋 — STD275).** 여덟을 UE 이름·툴팁으로 등록한다. 키는 H(Toggle Selected Hierarchy Visibility), Shift+H(Show Selected Hierarchy), Ctrl+H(Show All)다. viewport·Outliner가 함께 받는다. Outliner 문맥 메뉴와 viewport 문맥 메뉴의 "Visibility" 하위 메뉴에 넣는다(viewport 문맥 메뉴가 없으면 Outliner만 — ST9d).
- 계산은 `LevelVisibility`(종류 여덟), 키와 메뉴의 매핑은 `MapLevelCommands` 하나다. Outliner와 레벨 viewport가 함께 쓴다. 이로써 viewport에 빠져 있던 선택 명령(Escape·Ctrl+D 계열·Ctrl+Shift+A)과 Ctrl+A도 함께 들어간다.
- 기록 제목은 명령 이름이다. Hide 둘은 같은 기록에서 선택을 비운다(UE). Toggle은 고른 것이 모두 숨었을 때만 보인다.
- 켜짐: Hide는 대상에 보이는 것이, Show는 숨긴 것이 있을 때다. Hierarchy는 자손까지 본다. Toggle과 Show Only Selected는 고른 Actor가 있어야 한다. UE의 Show Only는 선택 없이도 켜져 모두를 숨기지만, 실수로 빈 화면이 되므로 막는다. Show All은 늘 켜진다.
- viewport에서 gizmo를 끄는 동안은 선택·보이기·지우기 키를 받지 않는다. 받으면 그 편집이 gizmo 기록에 들어가 놓을 때 함께 되돌려진다.
- 메뉴는 Actor Options의 Select Immediate Children과 Attach To 사이 "Visibility"이고, 안은 Selection(여섯)과 World(둘) 두 묶음이다.

**6. 숨긴 Actor의 선택.** 숨겨도 선택은 그대로다. gizmo는 보인다(UE와 같다 — 선택한 것을 옮길 수 있다). 외곽선은 그릴 것이 없어 사라진다. F(Frame Selected)는 숨긴 Actor도 맞춘다. Select All·Invert·Select All of Same Class는 숨긴 Actor를 새로 고르지 않는다(UE). 자식·자손 고르기는 숨김을 보지 않는다.

나눔: UD2a(1–3과 시험), UD2b(4), UD2c(5).

#### 44.4.3 UD3 세부(개정 9)

UE 확인(개정 9):

- 콘솔 입력은 Output Log 서랍 설정의 `CustomWidget`이다. 단추 바로 뒤에 따로 된 Panel 바탕 구획으로 서고 안쪽 여백은 (6, 0)이다(`Editor/StatusBar/Private/StatusBarSubsystem.cpp` 548–590행).
- `~` 키(`OpenConsoleCommandBox`)는 세 상태를 돈다: 콘솔 입력에 초점 → Output Log 서랍 열기 → 닫기. `Alt+~`는 서랍만 여닫는다(같은 파일 593행의 툴팁).
- 콘솔 입력은 [아이콘 + 실행기 이름 콤보, 오른쪽 여백 4][입력 상자 300–600]이다. 제안은 이름에 글자가 든 콘솔 항목이고, 그 글자로 시작하는 것이 먼저다(`SOutputLog.cpp` 188–298·376–432행).
- 이력은 최근 것이 끝이다. 같은 줄은 끝으로 옮긴다. 64줄까지 두고 파일에 남긴다(`ConsoleManager.cpp` 3518행).
- 빈 입력에서 Escape를 누르면 콘솔 입력을 떠난다. 글자가 있으면 지운다.

**1. 상태바 구획(UD3a).** 상태바는 높이 32의 가로 줄이고 바탕은 Background다. 구획은 Panel 바탕 `Frame`이고 좌우 바깥 여백은 1이다.
- 구획 순서: 서랍 단추마다 하나 · 콘솔 입력 · 메시지(채움) · 오른쪽 툴바 · 진행. 메시지·콘솔·진행의 안쪽 여백은 (6, 0), 단추와 툴바는 0이다.
- 구획은 줄 높이를 다 채운다. 내용은 세로 가운데다.
- 내용이 접힌 구획(진행 없음, 툴바 항목 없음)은 구획째 접는다. 틈이 남지 않는다.
- 서랍 단추의 구획은 `DrawerStyle`의 `section`(바탕)·`sectionMargin`·`sectionPadding`이다. 비우면 지금처럼 바탕 없는 단추다. 서랍 곁 요소는 `DrawerDesc::makeBarContent`가 만든다. 단추 바로 뒤에 같은 구획 모양으로 선다.
- 값은 `StrataStyle`에 둔다: `StatusBarHeight` 32, `StatusBarSectionMargin` (1, 0, 1, 0), `StatusBarSectionPadding` (6, 0, 6, 0). `StatusBarPadding`(8, 3)은 없앤다. 두꺼웠던 까닭은 이 여백과 툴바 자리의 최소 높이다.
- 주 창과 에셋 에디터 창은 같은 `BuildShellStatusBar`를 쓴다.
- 주 툴바는 지금 높이 40이고 저장 · 추가 · 플레이 사이에 구분선이 있다. 모드 콤보 구분선은 모드 콤보(지형 세션)와 함께 들어온다. UD3a는 높이와 구분선을 self-test로 고정한다.

**2. 콘솔 입력(UD3b).** 새 요소 `ConsoleInput`(EditorFramework `Console/`)이다. 실행·제안·이력은 셸에 하나인 `ConsoleSession`이 맡는다. `ConsoleSession`·`ConsoleHistory`·`ConsoleLogSink`는 2027-01-01에 Runtime 모듈 `ConsoleUi`로 옮기고 `ShellConsole`을 `ConsoleSession`으로 바꿨다([게임 안 콘솔](../GameConsole.ko.md) 2장).
- 모양: [아이콘 16 + "Cmd" 콤보][입력 상자]다. 입력 상자는 `SuggestionTextBox`를 그대로 쓰고 폭은 300–600이다. 제안 목록은 위로 연다(`SuggestionTextBox::Args`에 자리 칸을 더한다).
- 실행기는 "Cmd" 하나다. 콤보 메뉴에는 체크된 "Cmd" 한 줄이 있다(UE와 같다). Sparks 실행기는 REPL이 생기면 더한다.
- 실행: Tryout이 돌면 그 세션의 `ConfigContext`, 아니면 셸의 `ConfigContext`에 `ExecuteConsoleLine`을 부른다. 입력한 줄은 `Cmd: <줄>`로, 출력은 줄마다 `LogConsole` Info로 남긴다. 거부한 줄은 Warning이다. 셸의 `ConfigContext`가 없으면 구획을 두지 않는다.
- 제안: 이름에 글자가 든 콘솔 설정·명령이다. `ConfigContext`에 `FindConsoleNames(text, out)`를 더한다(대소문자 무시, 글자로 시작하는 것 먼저, 그다음 이름 순, 출시 규칙에서 숨긴 것 제외).
- 이력: `ConsoleHistory` 하나를 모든 창과 Output Log 탭이 함께 쓴다. 최근 것이 끝이고 같은 줄은 끝으로 옮기며 64줄까지다. `<UserData>/RocksStrata/ConsoleHistory.json`(`version`·`lines`)에 저장한다(개정 10 — 최근 프로젝트와 같은 도구 쓰기 파일이다. 줄마다 바뀌는 기록이라 사용자 설정에 넣지 않는다). 읽지 못한 파일은 덮어쓰지 않는다. 형식이 틀린 파일은 다음 저장이 `ConsoleHistory.rejected.json`으로 남긴 뒤 쓴다(개정 12). 저장하지 못하면 이번 실행에서만 쓴다(까닭은 로그). 사람 없는 실행은 파일에 붙지 않는다.
- `~`는 활성 창에서 콘솔 입력 초점 → Output Log 서랍 → 닫기를 돈다. 글자 입력 중인 상자(콘솔 입력 말고)에서는 글자로 간다. 명령은 `Strata.MainFrame`의 "Open Console Command Box"다. 서랍 단추 툴팁에 두 키를 적는다. 키 이름은 지금 단축키에서 만들고 단축키가 바뀌면 다시 짓는다(개정 12).
- 콘솔 키는 명령에 걸린 단축키다(사용자가 바꾸면 따라간다). 그 누름 바로 뒤에 오는 글자 하나는 상자에 넣지 않는다. 그 밖의 `~`는 보통 글자다(개정 10 — UE도 정확히 그 단축키의 글자만 막는다).
- 초점은 입력으로 옮기기 전(명령 또는 상자 누름) 요소를 기억했다가 되돌린다. 그 요소가 없으면 초점을 비운다.
- 서랍도 같다(개정 12). `DrawerBar`가 열기 전 초점을 기억하고, 닫을 때 초점이 서랍 안에 남아 있으면 되돌린다. `~`·Esc·`Alt+~`·단추 어느 쪽으로 닫아도 같다. 콘솔 입력에서 `~`로 서랍을 열 때는 콘솔 전 요소로 먼저 돌아가므로, 닫으면 그 요소로 간다.
- 제안 목록은 최대 높이 250을 넘으면 스크롤한다. ↑·↓로 고른 행은 목록 안에 보인다(개정 12).
- 독 탭의 Output Log 패널은 아래에 같은 콘솔 입력을 둔다(`OutputLog::Args::onCommand`). 서랍의 Output Log에는 두지 않는다. 상태바에 이미 있다.

**3. Dock in Layout(UD3c, STD274).**
- 순서: 서랍 Output Log의 필터(분류·수준·검색 글)를 뽑는다 → 주 창 패널을 연다 → 패널이 새로 열렸으면 필터를 넘긴다 → 주 창을 앞으로 올리고 탭을 깜빡인다 → 서랍을 닫는다. 이미 열린 패널의 필터는 바꾸지 않는다(UE도 새 탭에만 넘긴다).
- 창 올리기는 `NativeWindow::BringToFront`, 깜빡임은 `DockManager`의 탭 주의 표시다(없으면 더한다 — UE `SDockTab::DrawAttention` → `FlashTab`).
- 단추 글은 패널이 어느 창에든 열려 있으면 "Focus On Docked"다. 글과 툴팁이 다른 단추 둘을 두고 패널이 열려 있는지에 따라 하나만 보인다(개정 12 — 단축키나 다른 창에서 패널을 여닫아도 따라간다). 깜빡임은 탭 바탕 위, 글자 아래에 그린다.
- Content Drawer의 단추는 글이 바뀌지 않는다(UE Content Browser 서랍은 새 탭을 더 열 수 있다). 창 올리기와 깜빡임은 같다.

나눔: UD3a(1), UD3b(2), UD3c(3).

#### 44.4.4 UD4 세부(개정 11)

UE 확인(개정 11):

- 서랍은 가로 0.15초 미끄럼이고 최대 폭은 덮개의 반이다. 최소 폭은 사이드바 폭 − 4다(`STabSidebar.cpp` `OpenDrawerInternal`, `STabDrawer.cpp`).
- 처음 폭 비율은 옮기는 순간의 탭 묶음 폭 / 창 폭이다. 되돌리면 비율과 고정을 잊는다(`RestoreTabFromSidebar`·`RemoveTab`).
- 고정은 사이드바마다 하나다. 고정한 탭이 앞에 있으면 밖을 눌러도 남는다. 다른 탭 서랍을 열면 고정 서랍은 접히고, 그 서랍이 닫히면 고정 서랍이 다시 나온다(`SummonPinnedTabIfNothingOpened`).
- 탭은 원래 묶음의 목록에 `SidebarTab` 상태로 남는다. 묶음의 탭이 모두 사이드바로 가도 자리는 남는다(`SDockingTabStack.cpp` 1127–1157행).
- 서랍 안에서 연 메뉴와 자식 창은 밖으로 치지 않는다. 모달 창이 떠 있는 동안에는 닫지 않는다(`STabDrawer::OnGlobalFocusChanging`).

**1. 자리(UD4a).** 사이드바 탭은 자기 묶음 노드에 남는다. `Node::tabs`는 탭 줄에 보이는 탭만 담는다.
- 보이는 탭이 없고 사이드바 탭만 있는 묶음은 지우지 않는다. 크기는 0이고, 분할의 다른 쪽이 그 자리를 다 쓴다. 분할선도 없다.
- (개정 12) 순번·비율·고정은 노드가 아니라 탭이 쥔다(`DockManager::Tab`). 탭이 어느 묶음인지 이미 알므로 노드에 두 번째 목록을 두지 않는다.
- 되돌리면 같은 묶음의 옛 순번에 들어가고 앞 탭이 된다. 순번이 넘치면 끝이다. 분할 비율은 그대로라 폭도 돌아온다.
- 닫힌 자리(UiToolkit 33.19절)로 대신하지 않는다. 한 묶음의 탭을 모두 접으면 기준 탭이 없어 첫 묶음으로 가 버린다.
- 보이는 탭이 하나도 없는 영역에 끌어 놓거나 새 탭을 열면 첫 묶음에 들어간다.

**2. API.** `DockManager`에 `CanDockToSidebar`·`DockToSidebar`·`UndockFromSidebar`·`SidebarSide`·`SetSidebarPinned`·`IsSidebarPinned`·`DismissSidebarTab`을 둔다.
- 접을 수 있는 조건: 열린 탭, `Major`가 아님, `Fixed` 영역이 아님, 이미 사이드바에 있지 않음, 영역의 열린 탭이 둘 이상이다.
- 쪽은 묶음 가로 가운데가 영역 가운데보다 왼쪽이면 왼쪽, 아니면 오른쪽이다. 사각형 하나와 좌우 반의 겹친 넓이 비교(UE)와 결과가 같다.
- (개정 13) 묶음의 자리와 폭은 분할 비율에서 셈한다. 배치된 사각형을 쓰지 않으므로 배치를 막 복원했거나 묶음을 막 되돌린 때에도 같은 쪽·같은 폭이다.
- 사이드바 탭은 `IsOpen`이 참이다. `IsActive`는 서랍이 열렸을 때만 참이다. `OpenTab`·`ActivateTab`은 서랍을 연다. `FlashTab`도 서랍을 연다. 그래서 Window 메뉴와 "Focus On Docked"가 그대로 된다.
- `Dock`·`TransferTabTo`로 옮기면 사이드바에서 빠진다. 옮기다 실패하면 원래 묶음에 되돌린 채로 둔다(개정 13).

**3. 사이드바 줄.** 줄 요소를 따로 두지 않는다. 단추(`DockSidebarButton`, ToolElements `Docking/`, 비공개)와 서랍은 `DockManager`의 직접 자식이다(개정 13 — 줄이 할 일이 배치뿐이다). 탭이 없으면 폭 0이다. `TabHeader`는 접은 탭이면 단추를 돌려준다.
- 폭은 탭 모양의 높이다(가로 탭의 가로세로를 바꾼 것). 첫 단추 위는 39를 비우고(UE `SetOffset(35)`의 35 + 4) 단추 사이와 독 내용 사이에는 틈이 없다(개정 20). 단추 길이는 탭 최대 폭이고, 모자라면 고르게 줄인다.
- 단추는 위부터 아이콘 16, 세로 글자, 고정 단추 16이다. 칸마다 위아래 여백 5(고정 단추 아래만 4)이고, 단추 안 위아래 여백은 3과 4다(개정 20 — UE `STabDrawerButton`). 글자는 넘치면 말줄임이다. 툴팁은 탭 이름이다.
- 글자는 90도 돌린 `TextLabel`이다. 왼쪽 줄은 위에서 아래로, 오른쪽 줄은 아래에서 위로 읽고, 그쪽 서랍이 열리면 줄 전체가 뒤집힌다(개정 20 — UE `UpdateAppearance`. 사용자가 UE와 정확히 맞추라고 했다).
- 누르는 순간 서랍을 연다. 열린 탭의 단추를 다시 누르면 닫는다. 고정한 탭의 단추는 닫지 않는다.
- 고정 단추는 고정했거나, 올렸거나, 지금 쓰는 탭일 때만 보인다. 자리는 늘 둔다. SVG는 직접 그린 `Common/Pinned`·`Common/Unpinned`다.
- 단추 바탕: 보통은 없음, 올림과 열림은 Panel 사각형이다. 열리면 Hover 색 1픽셀 테두리를 두르고 바깥쪽 두 모서리만 반지름 5다(개정 20 — UE `Docking.Sidebar.Border_Square*`).

**4. 서랍.** `DrawerOverlay`에 여는 쪽(`DrawerEdge` Bottom·Left·Right)을 더해 함께 쓴다. 높이 이름은 길이(`Extent`)로 바꾼다.
- 덮는 자리는 두 사이드바 사이의 독 영역 전체다. 위·옆 여백은 0이다. 둥근 모서리는 사이드바 반대쪽만이다.
- 폭 비율은 독 영역 폭에 대한 몫이다. 0.5를 넘지 않고 최소 폭은 120이다. 안쪽 가장자리 5픽셀 띠를 끌어 바꾼다.
- 탭 내용은 접을 때 서랍으로 옮기고, 되돌릴 때 독 영역이 다시 쥔다(개정 12). 다시 짓지 않으므로 스크롤·선택이 남는다. 서랍은 닫혀 있으면 배치하지도 그리지도 않는다.
- 쪽마다 한 번에 하나만 열린다. 열면 서랍이 키보드 초점을 받는다.
- 닫힘: 서랍·그 서랍에서 연 메뉴·같은 쪽 단추와 그 단추의 메뉴 밖 누름, Esc, 단추 다시 누름이다. 단추 아래 빈 줄은 밖이다. 고정한 서랍은 이 셋으로 닫히지 않는다. 고정한 서랍 안의 Esc는 바깥 요소로 넘긴다(개정 13). 판정은 상태바 서랍과 같은 누름 관찰자다(20.15절).
- 고정한 탭이 있는 쪽에서 다른 서랍이 닫히면 고정 서랍을 다시 연다.
- (개정 13) 닫으면 초점은 열기 전 요소로 돌아간다. 왼쪽 서랍에서 오른쪽 서랍으로 건너간 뒤 왼쪽이 닫히면, 오른쪽은 왼쪽이 기억한 요소를 넘겨받는다.
- (개정 13) 보이는 서랍(닫히는 중 포함) 아래의 탭 머리·분할선은 누름을 받지 않는다. 끌어 온 탭도 서랍에 가려진 묶음에 놓이지 않는다.

**5. 메뉴(UD4b).** 탭 문맥 메뉴의 "Hide Tabs" 다음에 "Dock to Sidebar"를 둔다. `Major` 탭과 `Fixed` 영역에는 항목이 없다. 탭이 하나뿐이면 꺼진다.
- 사이드바 단추의 문맥 메뉴는 "Options" 묶음의 "Undock from Sidebar"와 "Close Tab"이다. 닫을 수 없는 탭에는 "Close Tab"이 없다. 문구와 툴팁은 UE와 같다.
- 탭 줄을 숨긴 묶음의 탭도 접을 수 있다(API). 되돌리면 탭 줄이 보인다.

**6. 배치 저장(UD4b).** JSON 형식을 2로 올린다. 1도 읽는다. 사용자가 저장한 배치를 버리지 않는다.
- 묶음에 `sidebar` 배열을 둔다. 칸은 `tab`·`side`(`left`·`right`)·`order`(줄 안 순서)·`index`(옛 순번)·`fraction`·`pinned`다. 없으면 쓰지 않는다.
- 보이는 탭이 없는 묶음은 `tabs`가 비고 `activeTab`이 null이다. 이때 `sidebar`는 비면 안 된다. 형식 3부터는 닫힌 탭(`closed`)만 있어도 된다(UiToolkit 33.19절 1).
- 손상 판정: 모르는 쪽 이름, 유한하지 않거나 0 이하·1 이상인 비율, 65535를 넘는 `order`·`index`, 같은 탭이 두 번, 한 쪽에 고정 둘이다. 등록하지 않은 탭은 다른 탭처럼 빼고 알린다. 접을 수 없게 된 탭(영역 방식이나 역할이 바뀜)은 Warning 뒤 자기 묶음의 탭 줄에 둔다(개정 13).
- 고정한 탭은 복원 뒤 첫 배치에서 애니메이션 없이 편다. 고정하지 않은 서랍은 접힌 채다.

**7. 탭 아이콘(UD4c).** 탭 머리와 사이드바 단추가 함께 쓰는 아이콘이다. `DockManager::SetTabIcon(id, VectorImageKey)`와 `PanelDesc::icon`을 더한다. 없으면 자리도 두지 않는다. 셸 패널(Viewport·Outliner·Details·World Settings·Output Log·Message Log·Asset Browser·설정 창)과 에셋 에디터 탭에 준다. 없는 그림은 SVG로 그린다.

나눔: UD4a(1–4), UD4b(5·6), UD4c(7과 셸 self-test: Outliner를 접고 펴고 고정해 캡처한다).

#### 44.4.5 화면 다듬기(개정 15·16)

사용자 보고(2026-12-24): "히든 아이콘이 찌그러졌다", "아웃라이너의 톱니도 세로로 길다", "Dock in Layout은 아이콘 단추로, 톱니 Settings는 톱니만으로 알아본다", "단추 좌우 여백이 너무 없는 경우가 있다". 모든 self-test 캡처를 확대해 보고 고친 것이다.

1. **서랍의 도킹 단추는 아이콘이다.** 셸 서랍 위의 따로 된 머리 줄을 없애고, Dock in Layout·Focus On Docked(아이콘 `Toolbar/DockInLayout`·`Toolbar/FocusOnDocked`, 이름과 설명은 툴팁·접근성)를 패널 내용의 도구 줄 오른쪽 끝에 둔다(UE도 내용 도구 줄에 둔다).
   - 셸은 `PanelContext::barEnd`(없을 수 있음)로 요소를 주고, 패널이 자기 도구 줄에 넣는다(Output Log는 `OutputLog::Args::barEnd`, Asset Browser는 `AssetBrowserView::SetBarEnd`). 넣지 않은 패널이면(만든 뒤 부모가 없음) 셸이 내용 위에 줄 하나를 만들어 둔다.
2. **Settings는 톱니뿐이다.** 주 툴바와 Asset Browser의 Settings 단추는 글자도 아래 화살표도 없다. 이름은 툴팁과 접근성에 남는다. 화살표는 `ToolBarBuilder::SetNextBlockDownArrow(false)`와 `MenuEntryDesc::downArrow`로 끈다.
3. **글자가 있는 바탕 없는 단추는 좌우 8이다.** UE SimpleButton 여백 (2, 1)은 아이콘 단추에 맞는 값이라 글자를 넣으면 올림 바탕이 글자에 붙는다. 스타일 `SimpleLabelButton`(여백 (8, 1), 눌림 (8, 2, 8, 0))을 더하고, 바탕 없는 콤보도 같은 여백을 쓴다. 아이콘 단추는 `SimpleButton` 그대로다.
4. **아이콘은 정사각형으로 그린다.** 도구 줄의 아이콘 단추는 줄 높이에 맞춰 늘이지 않고 가운데에 둔다. 눈 아이콘(보임·숨김)은 둥근 눈 모양으로 다시 그린다.
5. **칸보다 긴 글은 "…"로 줄인다.** `ui::EnableEllipsis`가 표지·넘침 정책·자르기·전체 글 툴팁을 한 번에 건다. 콤보의 고른 값, Asset Browser 이름·형식·경로, World 줄 이름에 쓴다. 자기 툴팁이 있는 레이블(World 줄)은 표지와 정책만 건다.
6. **고름이 없는 콤보는 까닭을 보인다.** `TextComboBox`·`SearchableComboBox`의 `emptyText`(`SetEmptyText`)다. Inspector 콤보는 값이 다르면 "Multiple Values", 클래스 칸의 값이 후보 밖이면 그 클래스 이름, 에디터 언어가 비면 지금 쓰는 언어를 보인다.
7. **SlimToolBar 넘침 단추는 옆 단추와 같은 모양이다.** UE의 밝은 상자와 구분선은 빈 묶음이 하나 더 있는 것처럼 보여 쓰지 않는다.
8. **대화 상자**: 둘레 여백은 8이다(UE 4 — 글과 단추가 테두리에 붙는다). 제목을 주지 않은 `MessageDialog`의 제목은 "Message"다(UE FMessageDialog). 체크 상자의 글자는 상자에서 4 띄운다(`CheckBox::AddLabel`).
9. **그 밖**: 아이콘이 없던 탭(Element Tree·Keyboard Shortcuts·Members·Parts·Reference Viewer)에 아이콘, 흐린 글자는 `SubduedForeground`, Rebuild 창 안쪽 여백, Projects 창 바탕 Panel, Keyboard Shortcuts 둘레 여백 4, SoundGraph 왼쪽 열 몫 0.25, 메시 슬롯 이름 칸 최소 폭 40(72는 좁은 Details에서 오른쪽이 잘렸다).
10. **확인**: 단위 시험(`UiFramework_TextComboBoxShowsEmptyTextWithoutASelection`, `UiFramework_EnableEllipsisSetsUpTheLabel`, `ToolElements_SearchableComboBoxShowsEmptyTextWithoutASelection`, `ConsoleUi_OutputLogPutsTheBarEndInItsTopBar`)과 self-test 캡처 전부를 확대해 직접 본다.

11. **좁은 상태 표시줄(`ShellStatusRow`).** 남는 폭은 상태 글이 받는다. 폭이 모자라면 상태 글을 말줄임하고, 80보다 좁게 남으면 숨긴다(`BarSection::InitArgs::minVisibleContentWidth` — "Ready"가 한 글자 조각으로 남지 않게). 그래도 모자라면 도구 막대를 통째로 뺀다(일부만 남기면 넘침 단추가 왼쪽 콘솔 입력을 덮고 누름을 가로챈다). 마지막으로 진행 영역을 줄인다(이름은 말줄임, 막대는 비율대로). 콘솔 입력이 든 서랍 단추 줄은 줄지 않는다. 일반 에셋 창의 기본 폭은 760이다: 도는 작업이 없으면 다 들어가고, 작업이 돌면 진행 영역이 남은 폭에 맞춰 준다.
12. **정렬·잘림·여백.** 개정 15 뒤의 캡처 107장을 확대해 보고 고쳤다.
    - 정렬: Inspector 고급 행의 화살표는 범주 행과 같은 크기다(이름 왼쪽이 맞는다). 메뉴 위젯의 이름은 묶음 제목과 왼쪽을 맞춘다. Restore Assets의 경로·시각·표시는 세로 가운데다.
    - 잘림: 읽기 전용 값(Guid 등)과 탭 이름은 "…"로 줄인다(UE `SDockTab`도 Ellipsis). 스킨 메시 Details의 기본 몫은 정적 메시와 같다(UE v5 0.2는 기본 창 폭에서 줄이 잘린다).
    - 여백: 단축키 칸 글 왼쪽 8, 진행 펼침 목록 둘레 8, 진행 창 Cancel 위 16, Open Project 단추 사이와 둘레 8, 툴바 위젯 이름 왼쪽 6.
    - 바탕: 목록 머리는 마지막 열 오른쪽도 열 바탕으로 칠한다. 일반 에셋 창의 내용은 Panel 바탕이다.
    - 글: Actor의 활성 칸은 "Actor Enabled"다(루트 컴포넌트의 "Enabled"와 나란히 보인다). 코드 문구를 고르지 않은 콤보는 "None"이다. 툴바 위젯 이름은 옆 단추 글자와 같은 색이다. 머티리얼 미리보기는 셰이더가 서기 전에 "Preparing preview..."를 보인다(`EditorPreviewViewport::SetPreparing`).
13. **그래프 노드의 가는 띠.** 제목 띠는 테두리보다 나중에 그린다(테두리가 띠의 첫 픽셀을 덮어 축소하면 띠가 사라졌다). 축 색 막대는 축소한 화면에서도 1 장치 픽셀보다 얇아지지 않는다.

#### 44.4.6 탭과 창 여백(개정 20)

사용자(2027-01-02): "언리얼을 보면 … 탭 위에 여백을 둠", "언리얼은 탭버튼 위에 살짝 그라데이션도 있네", "그냥 정확하게 언리얼이랑 일치시켜". 값은 모두 UE 5.8.4 소스에서 읽었다.

1. **창 여백.** 툴바 아래 2, 내용 둘레 (4, 2, 4, 2), 상태 표시줄 위 2다(`SLevelEditor.cpp` 1841·1853행, `SStandaloneAssetEditorToolkitHost.cpp`). 탭 줄 위와 상태 표시줄 위에 바탕색 줄이 4씩 보인다. 셸 함수 `PlaceShellContent` 하나를 주 창과 에셋 편집기 창이 함께 쓴다. 아래 서랍은 이 여백 위에 겹쳐 상태 표시줄 위 끝까지 내려오고, 옆 서랍은 내용 둘레 여백 밖에 있다.
   - 창 틀의 내용 여백 `WindowStyle::contentPadding`(4, 2, 4, 4)은 없앴다. UE `SWindow`에는 없고, 이 여백 때문에 상태 표시줄(32) 아래에 빈 줄 4가 붙어 36으로 보였다(2027-01-02 화면 측정). 2026-11-26에 내용이 외곽선에 붙어 선이 두 겹으로 보인다고 해서 넣었던 것이고, 이제 내용 둘레 여백이 그 몫을 한다. 툴바와 상태 표시줄은 UE처럼 창 틀에 닿는다.
2. **탭 안.** 위아래 여백 (3, 4)×0.85, 아이콘 16에 둘레 1(메이저 4), 아이콘 칸 뒤 5, 이름 위아래 2, 닫기 칸 16×17.5다. 패널 탭 높이는 25에서 잘린다.
3. **탭 너비.** 이름이 보이는 탭은 모두 `min(160, (W + 2)/N − 2)`다. 이름이 긴 탭을 1.5배까지 넓히던 규칙을 없앴다.
4. **지금 쓰는 탭.** 앱 전체에서 하나다(`FGlobalTabmanager::SetActiveTab`). 묶음 안을 아무 단추로나 누르거나, 초점이 묶음 안으로 오거나, 탭을 앞으로 가져오거나 새로 놓으면 그 묶음의 앞 탭이 된다. 끌기 시작, 서랍 닫힘, 탭이 사라짐은 비운다. 메이저 탭은 되지 않는다. 툴바처럼 탭이 아닌 곳을 눌러도 그대로다.
   - 맨 위 1픽셀에 {투명, Primary, 투명} 가로 그라데이션을 그린다. 사이드바 단추는 바깥쪽 세로 1픽셀이다. UI 그라데이션 금지의 예외이며 사용자가 직접 요청했다.
   - 글자색 순서는 지금 쓰는 탭 → 올림 → 앞 탭 → 보통이다.
   - 초점은 새 `Element::OnFocusMovedWithin`으로 안다. `OnFocusWithinChanged`는 한 영역 안의 두 묶음 사이를 오간 초점을 알리지 않는다.
5. **탭 메뉴.** Close, Close Tabs to the Left, Close Tabs to the Right, Close Other Tabs를 더한다. 뒤의 셋은 문서 탭과 메이저 탭끼리만 켜진다(`CloseDocumentAndMajorTabs`). 탭 줄의 빈 곳을 오른쪽으로 누르면 앞 탭의 메뉴다. 메이저 탭도 메뉴를 열고 Hide Tabs만 꺼진다.
6. **뒤쪽 탭 사이 구분선은 없다.** 스타일 이름(`InactiveTabSeparator`)은 있으나 UE가 그리지 않는다.
7. 확인: ToolElements 시험(같은 너비, 모양이 머리를 채움, 지금 쓰는 탭 하나, 메뉴 항목), 셸 자체 시험, 배율 100·125·150% 화면을 1픽셀 단위로 잼.

#### 44.4.7 뷰포트 툴바(개정 21)

사용자 지시(2027-01-02): "뷰포트 내의 툴바는 컴팩트해야 한다(언리얼 참고)", "그냥 정확하게 언리얼이랑 일치시켜". 지금까지 뷰포트 툴바는 주 툴바와 같은 `SlimToolBar` 스타일이었다. UE는 뷰포트만 따로 `ViewportToolbar` 스타일을 쓴다(`StarshipStyle.cpp` 2619–2995행 `SetupNewViewportToolbarStyles`).

1. **높이는 32다.** 아이콘 16, 단추 안쪽 위아래 4, 막대 위아래 4이다. 주 툴바(아이콘 20, 막대 위아래 6)보다 8 낮다.
2. **값**(모두 UE 소스 값):

   | 항목 | 접힌 단추(`ViewportToolbar`) | 펼친 단추(`ViewportToolbar.Raised`) |
   |---|---|---|
   | 바탕 | Dropdown 둥근 상자 5, 올림 Hover, 누름 Header | 투명, 올림과 누름은 왼쪽과 같음 |
   | 글자 색 | ForegroundHeader, 올림·누름 ForegroundHover, 꺼짐 Hover2 | Foreground, 나머지는 왼쪽과 같음 |
   | 안쪽 여백 | (6, 4), 누름도 같음 | 네 변 4 |
   | 칸 여백 | (4, 0) | (2, 0, 4, 0) |
   | 아래 화살표 | 6×6, 왼쪽 여백 4 | 6×6, 왼쪽 여백 2 |
   | 켜진 토글 | 바탕은 그대로, 아이콘만 AccentBlue | 같음 |
   | 블록 올림 바탕 | 없음 | Dropdown 둥근 상자 5 |

   구분선은 Hover 1픽셀이고 좌우 여백 4이다. 넘침 단추는 Dropdown 단색이고 여백 (6, 4), 칸 (4, −4, −4, −4), 앞 구분선 2픽셀이다.
3. **변형**
   - `ViewportToolbar.TransformTools`: 펼친 단추 사이 여백 0, 펼친 묶음 뒤 빈칸 20(다른 묶음은 16).
   - `ViewportToolbarViewportSizingSubmenu`: 왼쪽만 둥근 바탕, 단추 여백 0, 세로 말줄임 6×20(좌우 5), 칸 (4, 0, 1, 0). 그 `.Raised`(최대화)는 오른쪽만 둥글고 여백 (7, 4, 6, 4), 칸 (0, 0, 4, 0)이다.
   - `ViewportToolbarWarning.Raised`: Warning 바탕(올림은 색 1.5배, 누름은 불투명도 0.5)에 ForegroundInverted 글자다.
4. **분할 콤보.** 누르면 켜고 끄는 토글과 그 선택지를 여는 콤보가 한 블록이다(UE `SToolBarComboButtonBlock`의 split). 왼쪽은 왼쪽만 둥근 토글(`splitToggleButton`), 오른쪽은 오른쪽만 둥근 콤보(`splitComboButton`)이고, 어느 쪽이든 올리면 블록 전체에 `blockHovered` 바탕이 깔린다. 글자는 오른쪽 콤보에 있고 비면 화살표만 남는다. 누르기만 하는 동작(좌표계 순환)이면 오른쪽은 `settingsComboButton`(세로 말줄임)이다. 둘은 함께 잘리고 함께 숨는다.
5. **펼침.** 묶음마다 접힌 콤보 하나가 먼저 서고, 그 메뉴에서 자주 쓰는 항목이 바로 뒤에 펼쳐진다. 펼친 항목은 넘침 메뉴에 넣지 않는다(접힌 콤보 안에 그대로 있다). 묶음 끝에는 빈칸이 있고, 빈칸은 펼친 항목이 모두 숨으면 사라진다.
6. **넘침 순서**(UE `SClippingHorizontalBox`, `PrioritizedResize`): 우선순위가 높은 블록부터 자리를 받는다. 카메라 1100, Transform 1000, Snapping 900, 보기 모드·표시·성능·설정 800, 펼친 항목과 구분선 0, 빈칸 −100이다. 크기 조절과 최대화는 잘리지 않는다. 같은 우선순위는 왼쪽부터다. 한 블록이 넘치면 뒤 순서는 모두 잘린다. 넘침 메뉴에 넣을 것이 잘렸을 때만 넘침 단추가 선다. 잘린 자리는 왼쪽으로 당기고, 남는 폭은 왼쪽 묶음과 오른쪽 묶음 사이의 늘어나는 칸이 받는다.
7. **순서**
   - 왼쪽: Transform(펼침: Select, Translate, Rotate, Scale, 구분선, 좌표계), Snapping(펼침: 표면, 위치, 회전, 크기 — ST9c5).
   - 오른쪽 끝에 붙음: 카메라(펼침: 카메라 속도), 보기 모드, 표시, 성능(펼침: 실시간이 꺼졌을 때만 경고 단추), 설정.
   - 묶음 사이 구분선은 없다. STD298이 넣은 묶음 구분선은 UE의 옛 그림을 따른 것이라 뷰포트 툴바에서만 거둔다(주 툴바는 그대로).
   - UE의 크기 조절(배치 고르기)과 최대화는 뷰포트를 여러 개 두는 기능이 생길 때 넣는다. 지금은 칠 내용이 없는 단추가 되기 때문이다.
8. 에셋 미리보기와 Tryout 동안의 툴바도 같은 스타일이다.

**Rocks 쪽 모양.** `ClippingRow`는 항목마다 `ClippingRowRule`(우선순위, 잘림 허용, 늘어남, 넘침 메뉴에 나옴)을 받는다. `ToolBarBuilder`는 `SetBlockResize`(뒤의 블록 모두에 적용되고 `BeginSection`이 되돌린다), `SetNextBlockVisibility`, `AddStretch`, `AddRaisedSpacer(isVisible)`, `AddSplitComboButton`을 더하고, 콤보의 살아 있는 글자·아이콘·보이기를 `ToolBarComboOptions`로 받는다. 접힌 메뉴에서 분할 콤보와 같은 일을 하는 줄은 `MenuBuilder::AddCommandSubMenu`다(누르면 명령, 머물면 선택지). viewport 툴바는 `AppendEditorViewportTransform`, `AppendEditorViewportSnapping`, `AppendEditorViewportToolbar`를 차례로 부른다. 값은 `UiCore/Private/Styles/ViewportToolBarStyle.cpp`에 있다.

### 44.5 시험

- EditorTests:
  - 메뉴 채우기가 `styleName`의 스타일을 그 칸에만 쓰는지, 구분선은 툴바 스타일인지, 없는 이름이면 Warning과 툴바 스타일인지 본다.
  - 테마를 바꾼 뒤 backplate 칸이 새 테마의 스타일·파생 색으로 다시 지어지는지 본다.
  - 겹침 아이콘이 툴바와 넘침 메뉴에 그려지는지 본다.
  - Play Options 콤보가 Tryout 중에 꺼지는지, "Selected Viewport"가 Tryout을 시작하는지 본다.
  - 툴팁(Play Options·눈 열 머리·눈 칸)과 키보드 초점 이동을 본다.
- Outliner 시험:
  - 눈 누르기가 그 항목만, 선택 안 항목이면 선택 모두를 바꾸는지 본다.
  - 자식에 전파되는지, 기록 하나·되돌리기·패키지 깨끗을 본다.
  - 끌어 칠하기가 기록 하나인지 본다.
  - 폴더 행 규칙, 정렬, 숨기기 명령 여덟(키 셋 포함)을 본다.
  - 레벨을 다시 열면 모두 보이는지, Tryout 복제에 숨김이 빠지는지 본다.
- 상태바 시험: 구획 수·높이 32·틈 2, Cmd 입력이 Tryout 중이면 Tryout 문맥으로 가는지, Dock in Layout이 주 창 패널을 열고 주 창을 앞으로 올리는지, 패널이 있으면 단추 글이 "Focus On Docked"인지 본다.
- 화면: snapshot과 실제 실행에서 주 툴바·아웃라이너·상태바를 캡처해 UE 5.8 스크린샷과 나란히 비교한다(바탕판 모서리·간격·화살표·눈 색 규칙·상태바 틈).

### 44.6 선행·다른 문서

- UI 툴킷(UI 세션에 알리고 Strata가 구현한다 — 작은 변경):
  - `ToolBarBuilder` 칸별 스타일 이름(테마 바뀌면 다시 찾기), `MenuAction` 겹침 아이콘(툴바·넘침 메뉴).
  - `ColorRef::FromThemeScaled`(테마 슬롯 + 채도·명도 배율).
  - `HeaderRow` 아이콘 열 머리와 열 메뉴 이름.
- EditorBackend: dirty 없는 기록(UE `SaveToTransactionBuffer(bMarkDirty=false)`)과 transient·EditorOnly 필드 기록 확인. 문서 revision이 오르지 않는 바뀜도 Outliner가 다시 그리도록 알림을 정한다(24장 STD64).
- (취소 — 44.4.2 2) 렌더 SP-RN3: 에디터 숨김 표시(`SetEditorHidden(ObjectHandle, bool)` — SP-RN2 선택 표시와 같은 자리, 에디터 view만, 게임·Tryout view는 무시). picking 결과에서도 뺀다. SP-RN2가 push된 뒤 요청한다.
- Actor(`Engine/Source/Runtime` World·Components): `temporarilyHiddenInEditor_`는 native 값이고 접근 함수만 `#if ROCKS_WITH_EDITOR_DATA` 안에 있다(44.4.2 1 — Components 세션에 알림).
- 고칠 문서: 24장 STD63(눈 열)·STD64(정렬에 보임)·STD69(견본 눈은 이 장으로), 21장 STD39(콘솔 입력), 20장 STD161(설정 넘김·주 창 앞으로), 11장 차이표(빠진 열·Play 모드·Spawn player at·Multiplayer Options·Advanced Settings), 35장(Play Options 메뉴), 26장(숨기기 명령).

### 44.7 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| UD1 | 툴바 마감(STD267–STD271): 칸별 스타일, backplate 여섯·파생 색, 플레이 묶음·Play Options, Add 겹침 아이콘, 잠금 해제 아이콘 | snapshot 주 툴바가 UE와 같은 바탕판·간격·색이다. 직접 캡처해 비교한다 |
| UD2 | 아웃라이너 눈 열·숨기기 명령(STD272·STD275): dirty 없는 기록, Actor 임시 숨김, Gutter 열, SP-RN3 연결 | 눈·H 키로 숨기면 viewport에서 사라지고 picking되지 않으며 되돌리기가 된다. 레벨은 깨끗하다 |
| UD3 | (단추 여백·viewport 툴바 구분선 STD298은 ST9c2c와 함께 먼저 끝냄) 툴바·상태바(STD273·STD274·STD280): 툴바 높이·묶음 구분선, 상태바 32 높이·구획·콘솔 입력, Dock in Layout 주 창 앞으로 | 주 툴바 높이가 40 이하이고 묶음 구분선이 사용자 스크린샷과 같은 자리에 있다. 주 창·머티리얼 에디터 창 상태바가 UE와 같은 높이·구획이다. 머티리얼 에디터 서랍의 Dock in Layout이 주 창을 앞으로 올리고 Output Log 탭을 보인다 |
| UD4 | 사이드바 탭(STD281): Dock to Sidebar·Undock from Sidebar, 세로 단추, 서랍 열기·닫기·폭 끌기, 고정, 배치 저장(44.4.4). 머티리얼 에디터 Palette(ME3)의 선행이다 | 주 창에서 Outliner·Details를 오른쪽 사이드바로 접고 단추로 펼친다. 밖을 누르면 접히고, 고정하면 남는다. 다시 띄워도 같은 모습이다 |

### 44.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-19 | 초안: 사용자 보고 여섯(툴바 디테일, 플레이 묶음, 잠금 해제 아이콘, 아웃라이너 부가 열, 상태바 두께, 에셋 에디터 Dock in Layout), UE 5.8 확인 사실(AssetEditorToolbar·backplate·StyleNameOverride·PIECombo·Add overlay·Gutter·Unsaved·Pinned), 상태바·Dock in Layout, 결정 STD267–STD274, 단계 UD1–UD3, 렌더 요청 SP-RN3 |
| 2 | 2026-12-19 | 리뷰 반영: Dock in Layout은 UE nomad 탭 규칙(주 창에 붙고 주 창이 앞으로 — STD274를 UE 흐름으로 바꿈), 숨김 렌더 경로(`ShouldRender`), 상태바 구획 틈 2픽셀·단추마다 구획·`SConsoleInputBox`, Play Options 실제 메뉴(바로 시작·안내 글·Spawn player at·Multiplayer·play 중 꺼짐), 화살표 경로, 자식 = 부착 Actor·폴더 행 규칙, Add SVG는 치수 기준만, STD267 읽는 칸·구분선 제외·테마 다시 찾기, `ColorRef` 파생 색, dirty 없는 기록 선행, 숨김 수명·Tryout 제외, 숨기기 명령 STD275, Cmd 입력 문맥·STD39 개정, `HeaderRow` 아이콘 머리, 고칠 문서·시험 보강 |
| 3 | 2026-12-19 | 44.4.1 UD1 세부: `ToolBarBlock::styleName`·`SetNextBlockStyle`·칸 스타일 찾기(Warning·테마 바뀜 다시 찾기), SubMenu 켜짐, `ColorRef::FromThemeScaled`(InvalidArgument·0..1 자름 — UI 세션 의견), backplate 여섯 값, Play Options 메뉴(Selected Viewport·안내 글), `MenuAction::overlayIcon`·`overlayColor`, 확인 방법 |
| 4 | 2026-12-19 | UD1 구현 중 정정: 메뉴·Loc 이름은 셸 규칙(`Shell.MainToolBar.PlayOptions`·`Shell.ToolBar.*`), Selected Viewport는 UE대로 체크 항목·아이콘 Play·켜짐 `CanPlay`, 안내 글 UE 값(줄바꿈 250·여백 (16, 3)), Add 아이콘은 기존 `Toolbar/AddContent`를 바탕으로 바꾸고 배지 `Toolbar/AddContentBadge`를 더함, 시험 접근자(`ToolBar::BlockStyleName`·`BlockStyle`, `MenuRow::OverlayIcon`·`OverlayColor`). 칸 스타일 이름은 `ToolBarBlock::styleName` 대신 블록별 이름 목록(`ToolBar::InitArgs::styleNames`)이다. 리뷰 반영: 칸 대기는 예약이 걸렸을 때만 비교·다시 붙으면 버림, 안내 글 여백 Frame 바탕 없음, backplate 여백 이름 상수 |
| 5 | 2026-12-22 | 사용자 요청: 툴바·상태바 높이와 묶음별 세로 구분선(STD280 — UD3에 넣음), 좌우 사이드바 탭(STD281·UD4 — UE `STabSidebar` 확인 사실) |
| 6 | 2026-12-22 | 44.4.2 UD2 세부: 숨김은 Actor의 native 값, `SceneComponent::IsVisible`이 편집 World에서 봄(렌더 요청 SP-RN3 취소), 내용 아닌 구조 단계 `ActorVisibilityStep`, 눈 칸·끌어 칠하기·정렬, 명령 여덟, 나눔 UD2a–c |
| 7 | 2026-12-22 | 사용자 요청: 툴바 콤보 단추 여백과 viewport 툴바 묶음 구분선을 UD3에서 앞당김(STD298) |
| 8 | 2026-12-23 | 44.4.2 UD2 구현 결정: 숨김 통지 경로, 끌어 칠하기의 World 줄, 보이기 명령의 켜짐 조건, viewport가 받는 선택 명령 |
| 9 | 2026-12-23 | 44.4.3 UD3 세부: 구획(서랍 곁 요소·빈 구획 접기·높이 32), 콘솔 입력(제안·이력·`~` 순환·Tryout 문맥), Dock in Layout(필터 넘김·주 창 앞으로·탭 깜빡임), 나눔 UD3a–c |
| 10 | 2026-12-23 | UD3a·UD3b 구현 결정: 구획은 `BarSection`(ToolElements), 콘솔 이력은 설정이 아니라 `ConsoleHistory.json`, 콘솔 키 글자는 단축키를 따라 막음, 제안은 한 번에 100개까지 |
| 11 | 2026-12-23 | 44.4.4 UD4 세부: 사이드바 탭은 자기 묶음에 남음, 서랍은 `DrawerOverlay`에 여는 쪽을 더해 함께 씀, 쪽마다 고정 하나, 배치 형식 2(1도 읽음), 탭 아이콘, 나눔 UD4a–c. UD3c 정정: "Focus On Docked" 글은 서랍을 열 때 정함, 깜빡임은 탭 글자 아래 |
| 12 | 2026-12-23 | UD3 리뷰 반영: 제안 목록 스크롤, 서랍·콘솔 초점 되돌리기, "Focus On Docked"는 단추 둘 중 하나만 보임, 툴팁 키 이름은 단축키를 따름, 거부한 이력 파일 보관, 빈 툴바는 자리 없음. UD4: 탭 내용은 접을 때 서랍으로, 사이드바 상태는 탭이 쥠 |
| 13 | 2026-12-23 | UD4 구현 결정과 리뷰 반영: 줄 요소 없이 단추·서랍이 `DockManager`의 직접 자식, 접는 쪽·폭은 분할 비율에서 셈함, 두 서랍 사이 초점 넘겨받기, 고정 서랍의 Esc 넘김, 단추 메뉴는 안쪽 누름, 닫히는 서랍도 아래를 가림, 서랍 위 끌어 놓기 없음, 복원할 수 없는 접은 탭은 탭 줄에 둠, `order`·`index` 상한 |
| 14 | 2026-12-23 | 시험에서 찾은 결함: 숨긴 Actor를 지웠다 되살리면 숨김이 풀렸다. 삭제 기록(`SubtreeRecord`)이 숨김을 쥐고 되살린 뒤 다시 건다(STD272) |
| 15 | 2026-12-24 | 44.4.5 화면 다듬기: 서랍 도킹·Settings 아이콘 단추, `SimpleLabelButton`, `EnableEllipsis`, 콤보 `emptyText`, 넘침 단추 모양, 탭 아이콘 |
| 16 | 2026-12-24 | 44.4.5 11–13: `ShellStatusRow`(좁으면 상태 글·도구 막대 순으로 줄임), 고급 행·메뉴 위젯 이름·Restore Assets 정렬, 읽기 전용 값·탭 이름 말줄임, 여백, 목록 머리 남는 자리 바탕, "Actor Enabled", 머티리얼 미리보기 준비 글, 노드 제목 띠 그리는 순서, 축 색 막대 최소 1픽셀 |
| 17 | 2026-12-24 | 44.4.1 1: `MenuEntryDesc::settingsCombo`(UE `bSimpleComboBox` — 앞 단추의 선택지 콤보), 메시 편집기 재임포트가 씀 |
| 18 | 2027-01-01 | 44.4.1 5: 상태를 알리는 겹침 아이콘 `MenuEntryDesc::liveOverlay`(항목을 다시 등록하지 않음) |
| 19 | 2027-01-02 | Outliner 행을 UE `SSceneOutlinerTreeRow` 값으로 바꿈: 높이 20, 화살표 왼쪽 6, 들여쓰기 12, 화살표 바로 뒤가 아이콘, 형식 글 왼쪽 8, 계층 선 없음. 바탕과 선택 색은 목록이 칠한다(UI 툴킷 53.16.3절) |
| 20 | 2027-01-02 | 44.4.6: 창 여백, 탭 안 치수와 같은 너비, 지금 쓰는 탭과 그 표시 줄, 탭 메뉴의 닫기 넷, 사이드바 단추의 UE 치수·글자 방향·테두리. `topGap`과 긴 이름 탭 넓힘을 없앰 |
| 21 | 2027-01-02 | 44.4.7: 뷰포트 툴바를 UE `ViewportToolbar` 스타일(높이 32), 펼침, 분할 콤보, 우선순위 넘침, 왼쪽·오른쪽 정렬로 바꿈. 뷰포트 툴바의 묶음 구분선(STD298)을 거둠 |
