## 25. 메뉴 등록 `MenuRegistry`와 툴바(ST5c 상세 설계)

ST5c(09장)의 기준이다. 셸 주 메뉴와 패널 문맥 메뉴·툴바를 이름 붙은 메뉴로 등록부에 올리고, 기능 모듈이 그 메뉴에 묶음(section)·항목을 더하며, 모듈이 내려가면 그 모듈이 더한 것이 사라지게 한다. UE 5.8 `UToolMenus`(`Developer/ToolMenus`)의 구조를 따르되 Object·Blueprint 스크립트 항목·사용자 메뉴 편집(customization·profile)은 두지 않는다. 단축키 재지정과 에디터 명령 집합은 ST5d다. 상태: 개정 12(2026-12-28 — 동작 항목의 `describe` 전달). 개정 11(2026-12-26 — 문맥에 따라 빼는 항목 `isShown`). 개정 10(2026-12-17 — 명령 항목 글 바꾸기, ME1b2a). 개정 9(2026-12-17 — `ShellMenuBar` 창별 막대, ME1b1). 개정 8(2026-12-17 — 25.5절 9 에셋 편집기 메뉴 이름·공통 부모, MaterialEditor 5.7절 ME1b2). 개정 7(2026-12-17 — 암묵 묶음은 처음 선언 때 선언 순서 자리로 옮김). 개정 6(2026-12-13 — Asset Browser 메뉴 목록 갱신). 개정 5(2026-12-12 — 교차 검증 반영: 이미 있는 묶음에 AddSection은 UE처럼 머리글·자리를 덮어쓰고 암묵 묶음 소유를 넘겨받음, 주인 없는 묶음, 부모 사슬 같은 이름 항목은 자식이 대신, 없는 부모 Warning, 툴바 명령 항목은 빌더 목록으로 확인, 놓기 미룸 칸 예약, 알림 중 관찰자 빼기). 개정 4(2026-12-09 — ST5c3 구현: 패널 문맥 메뉴 동적 묶음·뷰 문맥 객체, self-check 범위 — ST5c 끝). 개정 3(ST5c2 구현: 셸 주 메뉴 등록 `ShellMenus`, 막대 host 바꿔 넣기 `ShellMenuBar`, self-test 범위). 개정 2(ST5c1 구현: `Outline`, 문맥 형식 표지 이름, 값으로 받는 항목 서술). 개정 1(설계). 교차 검증은 받았다(개정 5).

### 25.1 확인한 사실

- UE `UToolMenus`(`ToolMenus.h` 100–531행): `RegisterMenu(name, parent, type)`가 메뉴를 등록하고(형식 Menu·MenuBar·ToolBar 등 `EMultiBoxType`), `ExtendMenu(name)`은 등록 전이어도 자리 메뉴를 만들어 확장을 받는다. `GenerateMenu(name, context)`가 부모 사슬(`CollectHierarchy` — 584행)을 부모부터 합쳐 열 때마다 새로 짓는다.
- 묶음·항목 자리(`ToolMenuMisc.h` 60–95행 `EToolMenuInsertType` Default·Before·After·First·Last): `UToolMenu::FindInsertIndex`(ToolMenu.cpp 126–205행) — Default는 First·Default 뒤 Last 앞, First는 다른 First 뒤, Last는 맨 끝, Before·After는 이름 붙은 대상 기준이고 같은 자리 지정끼리는 등록 순서다. 대상이 없으면 기본 `Fallback = Insert | Log` — Warning을 남기고 끝에 넣는다(ToolMenus.cpp 855–866행).
- 같은 묶음에 같은 이름 항목을 더하면 앞 것을 덮어쓴다(ToolMenuSection.cpp 48–70행). 이름 없는 항목은 늘 더한다.
- 소유자(`FToolMenuOwner` — 이름 또는 포인터): `UnregisterOwner`(ToolMenus.cpp 3391행)가 모든 메뉴에서 그 소유자의 항목을 빼고, 그 소유자의 묶음은 동적 채우기를 풀고 비었으면 뺀다. 메뉴 등록 자체는 `RemoveMenu`로 따로 뺀다. `FToolMenuOwnerScoped`가 범위 안 등록의 소유자를 정한다.
- 동적 묶음(`AddDynamicSection` — 열 때 채우기 delegate를 부른다)과 문맥(`FToolMenuContext` — 명령 목록과 문맥 객체, `FindContext<T>()`). 메뉴 막대는 묶음이 없다(ToolMenus.cpp 959행 — 모두 한 묶음으로 합친다).
- 주 메뉴 이름: `MainFrame.MainMenu.File`·`.Edit`·`.Window`·`.Help`·`.Tools`(MainMenu.cpp 150·183·270·366·548행). File 메뉴 끝 묶음 "Exit"는 `FToolMenuInsert("FileProject", After)`로 둔다(750행). 툴바도 같은 등록부다(`LevelEditor.LevelEditorToolBar.ModesToolBar` — `SlimHorizontalToolBar`).
- 변경 반영: `RefreshAllWidgets`는 다음 tick에 모아서 만든 위젯을 다시 짓는다(ToolMenus.cpp 3072행).
- Rocks 지금: 셸 주 메뉴는 `BuildShellMenu`(EditorFramework `Shell/ShellContent.cpp`)가 File·Edit·Window·Help를 `ui::MenuBar::AddMenu`와 채우기 람다로 직접 짓는다(`ShellLevels::AddFileEntries`·`AddEditEntries`). `MenuBar`(ToolElements)는 메뉴를 더하기만 하고 빼는 API가 없다. 문맥 메뉴는 패널마다 `MenuBuilder`로 직접 짓는다(Outliner `MakeContextMenu`, Asset Browser). 툴바는 ToolElements `ToolBarBuilder`(명령·버튼·토글·콤보·위젯·구분선·묶음)가 있고 셸에는 툴바가 없다. 모듈 확장은 토큰 방식이다(`ShellExtensions::RegisterPanel` → `ShellExtensionToken`, `ModuleLease`로 코드 보존).

### 25.2 UE 대응

| UE 5.8 | Rocks | 비고 |
|---|---|---|
| `UToolMenus` | `MenuRegistry`(EditorFramework 공개 `Menus/`) | Object 아님, 소유 스레드 전용 |
| `RegisterMenu(name, parent, type)` | `RegisterMenu(owner, name, {kind, parent})` | 등록도 소유자 몫(놓으면 등록이 풀린다) |
| `ExtendMenu(name)` | `AddSection`·`AddEntry`·`AddDynamicSection`이 등록 전 이름도 받는다 | 자리 메뉴 |
| `FToolMenuOwner`·`UnregisterOwner` | `MenuOwnerToken`(이동 전용 — 놓으면 그 소유자의 모든 것을 뺀다) | 토큰 = 셸 확장 방식 |
| `FToolMenuInsert`·`EToolMenuInsertType` | `MenuInsert{position, target}`·`MenuInsertPosition` | 같은 규칙 |
| `FToolMenuEntry`(메뉴 항목·하위 메뉴·구분선·위젯) | `MenuEntryDesc`(동작·명령·하위 메뉴·구분선) | 위젯 항목은 후속 |
| `FToolMenuContext`·`FindContext<T>()` | `MenuFillContext`(명령 목록 + 형식 있는 문맥 포인터 `Find<T>()`) | |
| `GenerateMenu`·`GenerateWidget` | `Fill(name, MenuBuilder&, context)`·`FillToolBar(name, ToolBarBuilder&, context)` | 열 때마다 |
| `RefreshAllWidgets`(다음 tick) | 등록부 revision + 관찰자, 셸 메뉴 막대는 다음 프레임에 다시 짓는다 | |
| `MainFrame.MainMenu.*` | `Shell.MainMenu.*` | Rocks 이름 |

### 25.3 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD71 | **자리와 수명.** `MenuRegistry`는 EditorFramework 공개 `Menus/`에 두고 셸이 하나 소유한다(`EditorShell::Menus()` — 셸 확장 등록부와 같은 수명, 기능 모듈 Startup에서 쓸 수 있다). 소유 스레드 전용이다. 이름·묶음 이름·항목 이름·글자는 등록부가 복사해 쥔다(모듈이 내려가도 남는 문자열을 믿지 않는다) | 모듈 상수 StringView 보관 — 내려간 모듈의 상수를 가리킨다 | 확정(권장안) |
| STD72 | **소유자 토큰.** `CreateOwner(name, lease)` → `MenuOwnerToken`(이동 전용, 소멸·Reset이 놓기). 모든 등록 API는 소유자 토큰을 받는다. 놓으면 그 소유자의 메뉴 등록·묶음·항목·동적 묶음을 모두 빼고(남의 항목이 남은 묶음은 주인 없는 묶음으로 남겼다가 남의 항목·채우기가 다 빠지면 지운다) revision을 올린다. 채우는 중 놓으면 채우기가 끝날 때까지 미룬다(미룰 칸은 `CreateOwner`가 소유자마다 미리 잡는다 — 미루기가 실패해 채우기가 쥔 묶음 기록을 지우는 일이 없다). lease는 소유자가 남은 동안 채우기·동작 delegate 코드를 보존한다 | UE 이름 소유자 + 수동 `UnregisterOwner` — 놓기를 잊으면 내려간 코드를 부른다 | 확정(권장안) |
| STD73 | **이름.** 점으로 나눈 계층 이름(`Shell.MainMenu.File`, `LevelEditor.Outliner.ContextMenu`). 이름은 식별자이고 화면에 보이지 않는다(보이는 글자는 `Text`). 빈 이름·공백 포함은 InvalidArgument | | 확정(권장안) |
| STD74 | **등록과 부모.** `RegisterMenu(owner, name, {kind, parent})` — kind는 Menu·MenuBar·ToolBar. 같은 이름을 다른 소유자가 다시 등록하면 AlreadyExists(UE는 Warning 뒤 앞 것 반환), 같은 소유자는 kind·parent를 바꾼다. 부모가 있으면 채울 때 부모부터 합친다(부모 사슬에 고리가 있으면 Warning 뒤 고리에서 멈춘다). 등록 안 된 이름에 더한 묶음·항목은 보관했다가 등록되면 보인다(UE `ExtendMenu`) | 등록 전 확장 거부 — 모듈 시작 순서에 묶인다 | 확정(권장안) |
| STD75 | **묶음과 자리.** `AddSection(owner, menu, {name, heading, insert})` — 같은 이름 묶음은 하나다. 이미 있는 묶음에 `AddSection`·`AddDynamicSection`을 하면 머리글은 비지 않았으면 덮어쓰고 자리는 Default가 아니면 바꾼다(UE `UToolMenu::AddSection` ToolMenu.cpp 218–231행). `AddEntry`가 암묵으로 만든 묶음(Default 자리·머리글 없음)은 처음 선언한 호출자가 소유를 넘겨받고, 묶음 순서도 그 선언 때 자리(묶음 목록 끝)로 옮긴다 — 암묵 묶음은 자리가 없다. 기능 모듈이 셸보다 먼저 Startup에서 항목을 더해도 셸의 머리글·자리·선언 순서가 서고(Edit › Configuration, 주 툴바 File·Content·Play — 41.6절 Sparks 콤보), 그 모듈을 내렸다 올려도 머리글이 남는다. UE는 기본 메뉴를 같은 모듈이 먼저 등록해 이 경우가 생기지 않는다. 자리 규칙은 UE `FindInsertIndex`와 같다. 대상이 없으면 Warning(메뉴·묶음·대상 이름) 뒤 끝에 둔다(UE 기본 Insert·Log). 메뉴 막대·툴바는 묶음 머리글을 보이지 않는다(막대는 한 묶음으로 합친다) | | 확정(권장안) |
| STD76 | **항목.** `AddEntry(owner, menu, section, MenuEntryDesc)` — 종류: 동작(label `Text`·`ui::MenuAction`·단축키 표시 `KeyChord`), 명령(`Guid` — 채울 때 문맥의 명령 목록에서 찾는다, UE `AddMenuEntry(FUICommandInfo)`. label이 비지 않았으면 명령 글 대신 보인다 — UE `InitMenuEntry` LabelOverride, 툴팁·단축키·켜짐은 명령 그대로, 개정 10), 하위 메뉴(다른 메뉴 이름 + label — 열 때 그 메뉴를 채운다), 구분선. 자리는 묶음 안 `MenuInsert`(같은 규칙). 같은 묶음 같은 이름은 같은 소유자면 바꾸고 **다른 소유자면 AlreadyExists**(UE는 말없이 덮어쓴다 — 모듈이 남의 항목을 지우지 못하게 한다). 이름 없는 구분선은 늘 더한다. `isShown`을 묶으면 채울 때마다 물어 거짓이면 넣지 않는다(UE `FToolMenuEntry::Visibility`, 개정 11 — 한 편집기의 툴바를 여러 종류의 에셋이 함께 쓸 때) | UE처럼 덮어쓰기 — 놓을 때 앞 소유자 항목이 돌아오지 않는다 | 확정(권장안) |
| STD77 | **동적 묶음.** `AddDynamicSection(owner, menu, {name, heading, insert}, MenuSectionFill)` — 채울 때마다 delegate가 `MenuBuilder`(툴바면 `ToolBarBuilder`)와 문맥을 받아 그 자리에 채운다(UE `AddDynamicSection`). 실패를 돌려주면 Warning 뒤 그 묶음만 빠진다 | | 확정(권장안) |
| STD78 | **채우기.** `Fill(name, MenuBuilder&, const MenuFillContext&)`가 부모 사슬을 합친 순서로 묶음마다 `BeginSection(heading)`·항목을 넣는다. 명령 항목의 명령이 없거나 문맥에 명령 목록이 없으면 Warning 뒤 그 항목만 뺀다. 빈 묶음은 넣지 않는다. 등록 안 된 이름이면 NotFound. `FillToolBar(name, ToolBarBuilder&, context)`는 같은 규칙으로 툴바 블록을 넣는다(동작 → 버튼·토글, 하위 메뉴 → 콤보 버튼). 채우는 동안 등록부를 바꾸면(delegate 안 등록·놓기) Busy다. `Outline(name, out)`은 같은 결과를 위젯 없이 순서대로 돌려준다(묶음 시작·동적 채우기 자리·항목 — UE `GenerateMenu`가 만드는 메뉴 데이터, 시험·self-test용) | | 확정(권장안) |
| STD79 | **문맥.** `MenuFillContext`는 명령 목록(`const ui::CommandList*`)과 형식 있는 문맥 포인터 목록(`Add<T>(T&)`·`Find<T>()`, 최대 `MenuContextCapacity` 4개 — 형식 표지는 `T::MenuContextName` 문자열이다. 템플릿 정적 주소는 DLL마다 달라 모듈 사이에서 같은 형식을 알아보지 못한다)이다. 문맥 메뉴는 패널이 자기 문맥(예: `OutlinerView`)을 넣어 연다 | 문자열 키 문맥 — 형식 검사가 없다 | 확정(권장안) |
| STD80 | **변경 통지.** 등록부는 바뀔 때마다 revision을 올리고 관찰자(`MenuRegistryListener::OnMenusChanged`)에 알린다(채우기 중 바뀜은 없다 — STD78). 메뉴는 열 때마다 채우므로 따로 할 일이 없다. 셸 메뉴 막대는 최상위 목록(이름·글자)이 바뀌었을 때만 다음 프레임에 막대를 다시 짓는다(UE `RefreshAllWidgets` 다음 tick — 열린 막대 메뉴는 닫힌다) | `MenuBar::RemoveMenu`를 더해 고치기 — 가속키·넘침 상태를 다시 맞춰야 해 다시 짓기와 같다 | 확정(권장안) |
| STD81 | **셸 주 메뉴.** `Shell.MainMenu`(MenuBar)에 하위 메뉴 `Shell.MainMenu.File`·`.Edit`·`.Window`·`.Help`를 셸 소유자로 등록한다. File: 묶음 `FileLevel`(Save Current Level — 레벨 몫)·`Exit`(Last — 구분선 뒤 Exit). Edit: 묶음 `EditHistory`(Undo·Redo). Window: 묶음 `WindowPanels`(동적 — 패널 목록)·`WindowLayout`(Save Layout·Reset Layout). Help: `HelpAbout`. 뒤에 `.Tools`(Compile Scripts)와 `.Build`가 더해져 막대는 File·Edit·Window·Tools·Build·Help 순서다. Build: 묶음 `Lighting`(Build Lighting·Lighting Quality·Cancel Lighting Build — Ignis 14.16.7절). 셸 레벨 몫(`ShellLevels`)은 셸 소유자로 자기 묶음에 더한다 | 셸이 하드코드로 막대를 짓고 확장만 받기 — 셸 항목도 같은 길로 지나야 순서 규칙이 하나다 | 확정(권장안) |
| STD82 | **패널 문맥 메뉴.** Outliner 문맥 메뉴는 `LevelEditor.Outliner.ContextMenu`(LevelEditor 소유자 — 묶음 `ActorEdit` Duplicate·Delete·Rename, `History` Undo·Redo, 문맥 `OutlinerView`), Asset Browser 문맥 메뉴는 `AssetBrowser.ItemContextMenu`·`AssetBrowser.AreaContextMenu`(AssetBrowser 소유자)로 옮긴다. UE `LevelEditor.LevelEditorSceneOutliner.ContextMenu`·`ContentBrowser.AssetContextMenu`와 같은 자리다 | | 확정(권장안) |
| STD83 | **self-test.** 셸 self-test가 주 메뉴 막대 메뉴 수·이름이 등록부와 같은지 본 뒤, 시험 소유자를 만들어 File에 항목을 Before `Exit`로 더하고 채운 File 메뉴에 그 항목이 Exit 묶음 앞에 있는지, 소유자를 놓은 뒤 빠지는지 본다. 최상위 메뉴를 더했다 놓으면 다음 프레임 막대 메뉴 수가 늘었다 돌아오는지 본다 | | 확정(권장안) |

### 25.4 구조

- EditorFramework 공개 `Menus/`: `MenuRegistry.h`(등록부), `MenuOwnerToken.h`, `MenuKind.h`(Menu·MenuBar·ToolBar), `MenuInsert.h`(`MenuInsertPosition` + `MenuInsert`), `MenuSectionDesc.h`, `MenuEntryDesc.h`(`MenuEntryKind` 동작·명령·하위 메뉴·구분선), `MenuFillContext.h`(형식 표지 `T::MenuContextName`), `MenuBarItem.h`, `MenuOutlineItem.h`, `MenuRegistryListener.h`, `MenuSectionFill.h`(동적 묶음 delegate — 메뉴·툴바 채우기 둘). 클래스당 파일.
- EditorFramework private `Menus/`: 등록부 내부 기록 `MenuRecords.h`(메뉴·묶음·항목·소유자 기록, 채울 결과), 자리 풀이 `MenuInsertResolver.h`, 등록 `MenuRegistry.cpp`, 채우기 `MenuRegistryFill.cpp`.
- 항목 기록은 `SharedPtr`로 쥐고, 채울 때 동작은 기록을 약하게 가리키는 전달 delegate(`Delegate::CreateWeak`)로 넘긴다 — `Delegate`·`Text`는 복사할 수 없고, 소유자를 놓아 기록이 사라지면 열린 메뉴의 전달이 풀린다. 그래서 `AddEntry`는 `MenuEntryDesc`를 값으로 받아 글자·동작을 옮겨 쥔다.
- 의존: EditorFramework → ToolElements(`ToolBarBuilder`)·UiFramework(`MenuBuilder`·`CommandList`) — 이미 있는 방향이다.
- 셸: `EditorShell::Menus()`(등록부는 셸 모듈 수명 객체가 쥔다), `PanelContext::menus`·`PanelServices::menus`(패널 문맥 메뉴 채우기). private `Shell/ShellMenus`가 셸 소유자로 STD81 메뉴를 등록하고(레벨 몫은 `ShellLevels`를 부르는 동적 묶음, Exit는 주 창 닫기 요청), private `Shell/ShellMenuBar`(등록부 관찰자 — 창 하나의 막대)가 창 조립 때 `Build(app, 막대 메뉴 이름)`으로 `ui::Overlay` host 안에 `MenuBar`를 지어 창 제목 막대 왼쪽에 놓는다 — 다시 지을 때 host의 자식만 바꾼다(창 집합은 그 창의 메뉴 공장을 창 조립 때 한 번 부른다 — UiToolkit 33.21절). 주 창은 `Shell.MainMenu`와 레벨 편집 문맥, 에셋 편집기 창은 `AssetEditor.<name>.MainMenu`와 `AssetEditorMenuContext`다(문맥 객체는 `AddMenuContext<T>`가 가리킨다 — 막대보다 오래 산다). 막대는 창 Application을 약하게 쥐고 그 창보다 먼저 부순다(창이 먼저 사라진 뒤 등록부가 바뀌면 Error 뒤 무시). 막대 메뉴는 열 때마다 `Fill(하위 메뉴 이름)`이다(빈 문맥). 앞의 `BuildShellMenu`는 없앤다.

### 25.5 세부

1. **자리 풀이.** 묶음(메뉴 안)과 항목(묶음 안)은 같은 함수로 놓는다: 기록 순서대로 하나씩 넣되, Before·After 대상이 아직 없으면 미뤘다가 다른 것을 넣은 뒤 다시 본다(UE `AssembleMenuSection` — 뒤에 등록된 대상을 기다린다). 끝까지 못 놓은 것은 Warning(메뉴·대상·이름) 뒤 끝에 둔다. 부모 사슬은 부모 메뉴의 결과에 자식 메뉴 기록을 같은 규칙으로 더한다(같은 이름 묶음은 합친다). 같은 이름 항목은 자식이 대신한다(UE `AssembleMenuSection` "Children blocks override parent blocks"): 자식 항목 자리가 Default면 부모 항목 자리에서 바꾸고, 아니면 부모 항목을 빼고 새 자리 규칙으로 놓는다. 부모 이름의 메뉴가 없으면 Warning 뒤 사슬을 거기서 끊는다(UE `CollectHierarchy`).
2. **놓기 순서.** 소유자를 놓으면 그 소유자의 항목 → 동적 묶음 → 비게 된 자기 묶음 → 메뉴 등록 순으로 뺀다. 남의 항목이 남은 메뉴의 등록이 풀리면 그 메뉴는 자리 메뉴로 돌아간다(채우기는 NotFound, 다시 등록되면 남은 확장이 보인다).
3. **채우기 재진입.** `Fill`·`FillToolBar` 안에서 등록부를 바꾸면 Busy다(동적 묶음 delegate가 등록하지 못한다). 채우기 안 채우기(하위 메뉴는 열 때 채운다)는 허용한다.
4. **명령 항목.** 채울 때 `MenuFillContext::commands`에서 `Guid`를 찾아 `MenuBuilder::AddCommand`(툴바는 `ToolBarBuilder::AddCommand`)로 넣는다 — 글자·툴팁·단축키는 명령 정의에서 온다. 문맥에 명령 목록이 없거나 id가 없으면 Warning(메뉴·항목 이름) 뒤 그 항목만 뺀다. 메뉴는 문맥 목록 가운데 동작이 매핑된 첫 목록을 쓴다(26장 STD89). 툴바 빌더는 자기 목록(`ToolBarBuilder::Commands()`)에서만 찾으므로 그 목록에 정의가 없으면 Warning 뒤 그 항목만 뺀다(없는 id를 넘기면 툴바 전체가 NotFound가 된다).
5. **툴바 매핑.** 동작 → `AddButton`(check가 있으면 토글로 보인다 — 빌더 규칙), 하위 메뉴 → `AddComboButton`(열 때 그 메뉴를 `Fill`), 구분선 → `AddSeparator`, 묶음 → `BeginSection(name)`. 툴바 글자·툴팁은 항목의 `Text`를 그대로 넘긴다(`ToolBarBuilder`가 Text를 묶어 언어가 바뀌면 다시 푼다 — 현지화 LZ2c1a).
6. **셸 막대 다시 짓기.** `ShellMenuBar`가 등록부 관찰자로 최상위 목록(막대 메뉴마다 하위 메뉴 이름과 원문 문맥으로 푼 글자 — 문자열 목록을 그대로 비교한다)을 비교해 바뀌었으면 다음 프레임 작업(`StartFrameTimer`, 한 번)으로 새 `MenuBar`를 짓고 host의 앞 막대를 빼고 넣는다. 앞 막대를 먼저 놓아 가속키(창 단위 명령 — F10·Alt+글자)를 떼고 새 막대가 다시 붙인다(둘이 함께 붙으면 앞 것이 이긴다). 짓기가 실패하면 Error 뒤 앞 막대를 둔다, 넣은 뒤 가속키 붙이기가 실패하면 Error(막대는 마우스로 쓴다).
7. **패널 문맥 메뉴(ST5c3 — STD82).** 기능 모듈이 Startup에서 자기 소유자로 메뉴를 등록하고 묶음에 동적 묶음을 둔다(Outliner `ActorEdit` Rename·Delete는 ST5d2부터 명령 항목이다 — 26장 STD89) — 글(Undo 대상 이름·Import 폴더)과 켜짐이 연 뷰 상태를 따르고, `ui::MenuAction`에는 문맥 인자가 없어 정적 항목이 어느 뷰인지 알 수 없기 때문이다(UE `FToolUIAction`은 문맥을 받는다 — 문맥 받는 동작은 후속). 뷰가 문맥 객체다(`OutlinerView::MenuContextName = "OutlinerView"`, `AssetBrowserView::MenuContextName = "AssetBrowserView"`): 동적 묶음은 `Find<뷰>()`로 뷰를 찾아 `뷰.FillMenuSection(묶음 열거, builder)`를 부르고, 뷰가 없으면 NotFound(Warning 뒤 그 묶음만 빠진다). 뷰는 `SetMenus(PanelContext::menus)`로 등록부를 받고 메뉴를 열 때 `MenuFillContext`에 자신을 넣어 `Fill`한다 — 등록부가 없으면 NotReady(Warning, 메뉴가 열리지 않는다). 묶음 사이 구분선은 `BeginSection`이 넣는다(앞의 `AddSeparator`는 없앤다).
   - (2027-01-03, UE `FActorBrowsingMode`·`FLevelEditorContextMenu` 대조) 지금 `LevelEditor.Outliner.ContextMenu`의 묶음은 Hierarchy, Outliner(Move To), Asset Options(Place Actor 포함), Actor Options(Select Immediate Children, Edit, Visibility, Attach To, Detach), Preview, Current Folder다. Undo·Redo는 이 메뉴에 없고 Duplicate·Delete·Rename은 Edit 하위 메뉴에 있다. Create Folder는 고른 것이 없거나 World 줄일 때만 나온다. 폴더만 고르면 Edit가 Outliner 묶음에 나온다(UE는 키로만 된다 — 일부러 더함). 아래 줄은 그 전 구성이다.
   - `LevelEditor.Outliner.ContextMenu`(이름은 공개 `LevelEditorIds.h`): `ActorEdit`(Duplicate Ctrl+D·Delete·Rename F2 — [61장](61-DuplicateCommand.ko.md) 61.5절), `History`(Undo·Redo — 기록 제목).
   - `AssetBrowser.ItemContextMenu`(에셋 카드·행): `AssetEdit`(Rename·Duplicate·Delete), `AssetReimport`(Reimport·Reimport with New File), `AssetExplore`(Show in Folder·Copy Path·Copy Reference·Reference Viewer).
   - `AssetBrowser.AddNewContextMenu`(Add 단추 — 33.12절 4): `Folder`(New Folder), `GetContent`(Import to), `NewBasicAsset`, `NewAdvancedAsset`. `AssetBrowser.AreaContextMenu`(빈 자리)는 이것을 부모로 물려받고 뒤에 `AssetHistory`(Undo·Redo)를 둔다.
   - `AssetBrowser.FolderContextMenu`(폴더 트리 행과, 고른 것이 모두 폴더 카드일 때 — 36장 STD182): `AssetFolderNew`(New Folder), `AssetFolderOptions`(Add/Import Content 하위 메뉴·Show in Explorer·Copy Path·Rename), `AssetFolderBulk`(Reference Viewer — Save All·Delete는 PA1c).
   - 이름은 공개 `AssetBrowserIds.h`다.
8. **로그 문구(영어).** "Menu '{Menu}' insert target '{Target}' for '{Name}' was not found; it is placed at the end", "Menu '{Menu}' entry '{Name}' names command {Id} that the fill context does not have; the entry is skipped", "Menu '{Menu}' dynamic section '{Name}' could not be filled ({Error})", "Menu '{Menu}' has a parent cycle at '{Parent}'".
9. **에셋 편집기 메뉴(MaterialEditor 5.7절 — ME1b2).** 셸이 공통 부모를 등록한다: 주 메뉴 `AssetEditor.MainMenu`(하위 메뉴 `AssetEditor.MainMenu.File`·`.Edit`·`.Asset`·`.Window`·`.Tools`·`.Help`)와 툴바 `AssetEditor.DefaultToolBar`(묶음 `CommonActions`). 등록부는 하위 메뉴를 저절로 물려받지 않으므로 host가 편집기마다 `AssetEditor.<name>.MainMenu`와 그 하위 메뉴 여섯을 각각 공통 부모로 등록하고, 툴바 `AssetEditor.<name>.ToolBar`는 부모 `AssetEditor.DefaultToolBar`다. 채우기 문맥 형식은 `AssetEditorMenuContext`(`MenuContextName` = "AssetEditor" — UE `UAssetEditorToolkitMenuContext`)다. 이름은 공개 `EditorFramework/Shell/AssetEditorExtension.h`다. UE는 부모가 `MainFrame.MainMenu`다(`SStandaloneAssetEditorToolkitHost.cpp` 64행) — Rocks는 레벨 전용 항목이 에셋 창에 오지 않게 공통 부모를 따로 둔다.

### 25.6 시험

- EditorTests(EditorFramework) `MenuRegistry_*`(13 — `Outline`으로 본다, 묶음 줄은 머리글도 준다): 묶음·항목 자리 규칙 다섯(같은 자리 등록 순서, 늦게 온 대상 기다림, 없는 대상 Warning·끝), 등록 전 확장, 같은 이름 같은/다른 소유자(항목·등록·동적 묶음), 소유자 놓기(항목·동적 묶음·빈 묶음·등록 → 자리 메뉴·다시 등록), 부모 합치기와 고리, 입력 검사, revision·관찰자, 메뉴 막대 목록. 교차 검증 뒤 넷: 암묵 묶음에 선언한 머리글·Last 자리·소유 넘김과 모듈 다시 올리기, Default로 선언하면 선언 순서로 옮김(`DeclaredSectionOverridesImplicit`), 주인 없는 묶음이 비면 지움(`OrphanSectionRemovedWhenEmpty`), 부모 같은 이름 항목을 자식이 대신함(Default·Last)과 없는 부모 Warning 하나(`ChildEntriesOverrideParentAndMissingParentWarns`), 알림 중 자기를 뗀 관찰자 다음 관찰자도 받음(`ListenerRemovalDuringNotificationSkipsNone`). 위젯 채우기는 EditorTests에 메뉴 시험대가 없어 셸이 실제 메뉴로 본다: 동적 묶음·동작 항목 채우기는 ST5c2 self-test(File 열기), 명령 항목 없음·채우기 중 Busy·놓기 미룸은 ST5c3 Outliner self-check, 명령 항목 있음은 ST5d다. 툴바 블록은 셸 주 툴바(20.11절 `ShellToolBar`) self-test가 본다. Settings self-check가 Edit 메뉴 마지막 묶음이 머리글 있는 Configuration인지 본다(모듈이 셸보다 먼저 항목을 더하는 실제 순서).
- 셸 self-test STD83(`CheckMenuRegistry`): 등록부 막대 메뉴가 File·Edit·Window·Tools·Build·Help 순서이고 막대 메뉴 수가 같다, File이 열린다, 시험 소유자 묶음(Before `Exit`)의 항목이 Exit 묶음 앞에 놓이고 그 상태로 File이 열린다, 소유자를 놓으면 빠지고 Exit 묶음은 남는다, 최상위 하위 메뉴를 더하면 다시 짓기가 예약되고 다음 프레임 막대가 하나 늘며 놓으면 돌아온다. 기존 레벨 메뉴 상태 검사(레벨 없음 — 명령 꺼짐)·픽셀 검사(막대·메뉴 이름)가 등록부 경로로 통과.
- Outliner·Asset Browser self-check의 문맥 메뉴 검사가 등록부 경로로 통과: 메뉴 `Outline`의 묶음 순서가 25.5절 7과 같다, 메뉴를 만든다. Outliner self-check는 등록부 위젯 채우기도 본다 — 시험 소유자의 동적 묶음이 채우는 중 등록(`AddSection`)은 Busy, 채우는 중 다른 시험 소유자 놓기는 채우기가 끝난 뒤 빠짐, 문맥에 명령 목록이 없는 명령 항목은 Warning 뒤 빠지고 메뉴는 만들어짐. 명령 항목이 있는 경우는 명령 목록을 쓰는 첫 메뉴(ST5d 에디터 명령 집합)에서 본다.

### 25.7 한계와 후속

- 명령 목록 여럿(`MenuFillContext::AddCommands` — UE `AppendCommandList`)은 26장 STD89(ST5d1)가 STD79를 넓힌다.
- 위젯 항목(UE `FToolMenuEntry::InitWidget`), 항목 보이기 delegate, 사용자 메뉴 편집(UE customization·profile), 스크립트 항목은 후속이다. 단축키 재지정·명령 집합 등록은 ST5d, 메뉴에서 단축키 충돌 알림도 ST5d다.
- 툴바의 첫 실제 사용은 셸 주 툴바(20.11절)다. 문맥 목록과 다른 목록을 쓰는 툴바(ST9b viewport 툴바)는 툴바 빌더 목록 확인(25.5절 4)을 처음 실제로 쓴다 — 단위 시험이 없다(EditorTests에 툴바 시험대가 없다).
- 주의: 동작 delegate가 실행 중에 자기 소유자를 놓으면 lease가 delegate 반환보다 먼저 풀릴 수 있다(지금 그런 동작은 없다). 소유자가 남은 채 등록부가 소멸하면 Error다(남은 토큰의 Reset이 사라진 등록부를 쓴다 — 계약 위반).

### 25.8 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST5c1 | `MenuRegistry` 본체(소유자·등록·묶음·항목·동적 묶음·자리 풀이·채우기·툴바 채우기·revision) | EditorTests `MenuRegistry_*` |
| ST5c2 | 완료 — 셸 주 메뉴를 등록부로(`ShellMenus` — `Shell.MainMenu.*`, 레벨 동적 묶음, `ShellMenuBar` host 다시 짓기), `EditorShell::Menus()`·`PanelContext::menus`, self-test STD83 | self-test, snapshot |
| ST5c3 | 완료 — Outliner·Asset Browser 문맥 메뉴를 등록부로(STD82 — 모듈 소유자 동적 묶음, 뷰 `FillMenuSection`, 등록 `RegisterOutlinerMenus`·`RegisterAssetBrowserMenus`) | EditorTests, self-test |

### 25.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 13 | 2027-01-02 | File 메뉴를 UE와 같은 차례와 머리글로 바꿈: Open(New Level, Open Level), Save(Save Current Level, Save All, Choose Files to Save), Project, Exit. Save All(Ctrl+Shift+S)과 Choose Files to Save(Ctrl+Alt+Shift+S)는 `ShellFolderSaving::BindCommands`가 얹는다. Edit의 기록 묶음에 머리글 History를 두고, Configuration의 두 설정 사이에 Keyboard Shortcuts...(Ctrl+Alt+K)를 둔다. Help의 About Rocks Strata는 정보 창(`ShellAboutWindow` — UE `SAboutScreen`의 폭 720, 둘레 16, 그림 688×317)을 연다. 저작권 줄과 회사 로고 단추는 아직 없다 |
| 11 | 2026-12-23 | STD81·25.6절 STD83: 막대에 Build 메뉴(Ignis 14.16.7절 — IG7f)와 앞서 더한 Tools를 적음 |
| 1 | 2026-12-09 | 설계: 확인한 사실(UE `UToolMenus`), STD71–STD83, 구조·세부·시험·한계, 단계 ST5c1–ST5c3 |
| 2 | 2026-12-09 | ST5c1 구현: STD78 `Outline`, STD79 형식 표지 `T::MenuContextName`(DLL 경계), 25.4절 파일·약한 전달 동작·값으로 받는 `MenuEntryDesc`, 25.6절 시험 범위 |
| 5 | 2026-12-12 | 교차 검증 반영: STD72 주인 없는 묶음·놓기 미룸 칸 예약, STD75 이미 있는 묶음 AddSection(UE 덮어쓰기)·암묵 묶음 소유 넘김, 25.5절 1 부모 같은 이름 항목 대신·없는 부모 Warning, 25.5절 4 툴바 빌더 목록 확인, 25.5절 7 ActorEdit 명령 항목, 25.6절 시험 13개·Settings self-check, 25.7절 툴바 첫 사용 정정·주의 둘. 관찰자 알림은 알림 중 뗀 칸을 비웠다가 끝에 지운다 |
| 6 | 2026-12-13 | 25.5절 7 Asset Browser 메뉴 목록을 지금 구성으로 맞춤(Add·빈 자리 메뉴, 폴더 메뉴 `AssetBrowser.FolderContextMenu` — 36장 STD182, 항목 메뉴의 `AssetFolder` 묶음 없앰) |
| 7 | 2026-12-17 | STD75 암묵 묶음은 자리가 없어 처음 선언(`AddSection`·`AddDynamicSection`) 때 묶음 목록 끝으로 옮긴다 — LevelEditor Sparks 콤보(41.6절)가 셸 주 툴바보다 먼저 Content 묶음에 항목을 더해 Content가 File 앞에 섰다. 25.6절 `DeclaredSectionOverridesImplicit`에 Default 선언 순서 검사 |
| 8 | 2026-12-17 | 25.5절 9: 에셋 편집기 메뉴(`AssetEditor.MainMenu`와 하위 메뉴, `AssetEditor.DefaultToolBar` `CommonActions`, 편집기마다 host가 등록하는 `AssetEditor.<name>.…`, 문맥 `AssetEditorMenuContext`) — MaterialEditor 5.7절 ME1b2 |
| 12 | 2026-12-28 | STD76: 채우기가 동작 항목의 `MenuAction::describe`(지금 상태를 말하는 툴팁 글)도 약하게 전달한다. 빠뜨려서 Build 메뉴의 꺼진 항목이 까닭을 말하지 못했다. 시험 `MenuRegistry_RowsSayWhyTheyAreOff` |
| 11 | 2026-12-26 | STD76: 문맥에 따라 항목을 빼는 `MenuEntryDesc::isShown`(머티리얼 함수 창에는 Platform Stats 단추가 없다 — MaterialEditor 15.6절) |
| 14 | 2027-01-03 | Asset Browser 메뉴를 UE `FAssetContextMenu`와 맞춤: 항목 메뉴는 Imported Asset(Reimport·소스 열기) → Common(Edit·Rename·Duplicate·Save·Delete) → Explore(Show in Folder View·Show in Explorer) → References(Copy Reference·Copy File Path·Reference Viewer) 차례이고 묶음마다 머리글, 항목마다 아이콘과 툴팁이 있다. 빈 곳 메뉴에서 History 묶음을 뺐다. Ctrl을 누르고 오른쪽을 누르면 어디서나 Add 메뉴다. Ctrl+C는 고른 에셋의 참조(폴더면 경로)를 복사한다. 명령 3–8(Open, New Folder, Parent Folder, Save, Show in Folder, Copy Path)을 더함 |
| 10 | 2026-12-17 | STD76: 명령 항목의 label은 명령 글 대신(UE LabelOverride — 에셋 편집기 Asset 메뉴 "Find in Asset Browser...", MaterialEditor 5.7절 ME1b2 세부 7). 채우기는 `MenuBuilder::AddCommand`·`ToolBarBuilder::AddCommand`에 labelOverride로 넘긴다 |
| 9 | 2026-12-17 | 25.4절 셸·25.5절 6: `ShellMenuBar`는 창 하나의 막대 — `Build(app, 막대 메뉴 이름)`, 문맥 객체 `AddMenuContext<T>`(가리킴), 창 Application을 약하게 쥐고 창보다 먼저 부순다(UiToolkit 33.21절 — MaterialEditor 5.7절 ME1b1) |
| 4 | 2026-12-09 | ST5c3 구현: 25.5절 7 패널 문맥 메뉴(묶음 이름·뷰 문맥 객체·등록부 없으면 NotReady), 25.6절 self-check 범위(묶음 순서, Busy·놓기 미룸·명령 없음 — 명령 있음은 ST5d) |
| 3 | 2026-12-09 | ST5c2 구현: 25.4절 셸(`ShellMenus`·`ShellMenuBar` host, `BuildShellMenu` 없앰), 25.5절 6 목록 비교·가속키 순서, 25.6절 위젯 채우기 검사 자리(ST5c2 File 열기, 명령 항목은 ST5c3) |
