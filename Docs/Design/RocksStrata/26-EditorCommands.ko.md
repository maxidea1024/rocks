## 26. 에디터 명령 집합과 단축키 재지정(ST5d 상세 설계)

ST5d(09장)의 기준이다. 셸과 기능 모듈의 명령 정의(이름·설명·기본 단축키)를 셸 하나의 바인딩 관리자에 모으고, 사용자가 단축키를 바꾸면 사용자 파일에 남기며, 메뉴 항목이 명령으로 글·단축키·켜짐을 받게 한다. 단축키 충돌은 단축키 표가 알린다. UI 툴킷의 명령 부품(`ui::CommandSet`·`BindingManager`·`CommandList`·`Application` 명령 범위 — UiToolkit 32·34장, ToolElements `CommandBindingTable`·`ChordEditBox`)을 그대로 쓰고, 에디터 몫은 등록·수명·파일·셸 연결이다. 상태: 개정 7(2026-12-17 — 26.5절 7 에셋 편집기 Find in Asset Browser 명령, MaterialEditor 5.7절 ME1b2). 개정 6(2026-12-12 — 교차 검증 반영: 등록되지 않은 명령 항목 보존, 메뉴 명령은 매핑된 목록 우선, 등록부 알림 무할당). 개정 5(2026-12-10 — ST5d3 상세: Keyboard Shortcuts 패널 요소·다시 짓기·self-test 항목). 개정 4(2026-12-10 — ST5d2 구현: Asset Browser 범위 명령의 켜짐, 완료 기준). 개정 3(2026-12-09 — ST5d2 설계 정정: 패널 범위 목록은 본체 `OnKeyEvent`가 `Process` — UE `ProcessCommandBindings`, 명령 사용자 `Application::LastInputUser`, 메뉴 단축키 도우미). 개정 2(ST5d1 구현: 등록부·사용자 파일 위치, 셸 셋 파일 이름, 메뉴 채우기 문맥 API, 시험 범위). 개정 1(설계). 교차 검증은 받았다(개정 6).

### 26.1 확인한 사실

- UE `TCommands<T>`(`Framework/Commands/Commands.h`)가 문맥(binding context) 하나에 명령(`FUICommandInfo` — 이름·설명·기본 chord 두 칸)을 정의하고, 문맥은 부모를 가진다: `GenericCommands`(부모 없음 — GenericCommands.h 16행), `ContentBrowser`(부모 GenericCommands — ContentBrowserCommands.h 23행), `LevelEditor`(부모 LevelViewport — LevelEditorActions.cpp 4347행), `MainFrame`(부모 없음 — MainFrameActions.cpp 77행), `SystemWideCommands`(GlobalEditorCommonCommands.cpp 32행).
- `FGenericCommands`: Delete(Delete, 보조 BackSpace)·Rename(F2)·Duplicate·Undo·Redo·Cut·Copy·Paste·SelectAll(GenericCommands.cpp 22–24행). Scene Outliner·Content Browser가 자기 `FUICommandList`에 이 정의를 매핑한다.
- `FInputBindingManager`가 사용자 chord를 쥐고(`GetUserDefinedChord` — InputBindingManager.cpp 349행) `SaveInputBindings`(432행)가 `EditorKeyBindings.ini`에 쓴다. 저장은 Keyboard Shortcuts 설정을 닫을 때(InputBindingEditorModule.cpp 156행)와 내보내기 때(606행)다. 단축키 편집은 Editor Preferences의 Keyboard Shortcuts(`UEditorKeyboardShortcutSettings` — EditorKeyboardShortcutSettings.h 10행)다.
- `FUICommandList::ProcessCommandBindings`(UICommandList.cpp 176–188행)가 초점 경로의 위젯 명령 목록부터 처리한다. 패널은 자기 `OnKeyDown`에서 자기 목록을 부른다: `SSceneOutliner::OnKeyDown`(SSceneOutliner.cpp 2378–2390행), `SAssetView::OnKeyDown`(SAssetView.cpp 2934행), `SContentBrowser::OnKeyDown`(SContentBrowser.cpp 1943행). 명령 실행은 사용자 인자가 없고 Slate는 `FSlateApplication::GetUserIndexForKeyboard`를 쓴다. `FToolMenuContext::AppendCommandList`로 메뉴 문맥에 명령 목록 여럿을 넣는다.
- Rocks 지금: UiFramework `CommandSet`(정의·범주·부모 — 같은·부모·자식 문맥 충돌), `BindingManager`(사용자 덮어쓰기, JSON5 `Serialize`·`Deserialize`, 바뀜 알림), `CommandList`(매핑·`Process`), `Application::SetCommands(범위 요소, 목록)`·`AddWindowCommands`·전역 목록, ToolElements `CommandBindingTable`(검색·범주·Reset All, `ChordEditBox` 충돌 팝업 Override)가 있다. 셸은 `ShellLevels`가 자기 `CommandSet`·`BindingManager`로 Save·Undo·Redo를 창 명령에 붙이고, Outliner·Asset Browser는 `OnKeyEvent`에서 F2·Delete·Ctrl+D·Ctrl+Z·Ctrl+Y를 직접 본다. 메뉴 등록부의 명령 항목은 `MenuFillContext::commands` 하나에서 찾는다(25장 STD79).

### 26.2 UE 대응

| UE | Rocks | 비고 |
|---|---|---|
| `TCommands<T>`·binding context | `ui::CommandSet` + `EditorCommands::RegisterSet` | 문맥 이름은 `CommandSet` 범주가 아니라 등록 이름 |
| `FInputBindingManager`(전역 하나) | 셸 `EditorCommands`가 쥔 `ui::BindingManager` 하나 | 전역 없이 `EditorShell::Commands()` |
| `EditorKeyBindings.ini` | 사용자 데이터 `RocksStrata/Config/EditorKeyBindings.json` | 도구가 쓰는 JSON(JSON5 규칙) |
| `FGenericCommands` | 셸 셋 `Strata.Generic` | Undo·Redo·Rename·Delete·Duplicate |
| `FMainFrameCommands` | 셸 셋 `Strata.MainFrame` | Save Current Level(Ctrl+S) |
| `FAssetEditorCommonCommands` | 셸 셋 `Strata.AssetEditor` | 에셋 편집기 Save(33.10절) |
| `FToolMenuContext::AppendCommandList` | `MenuFillContext::AddCommands` | 목록 여럿 |
| Editor Preferences › Keyboard Shortcuts | 셸 패널 `KeyboardShortcuts` | 설정 화면(ST5f) 때 옮긴다 |

### 26.3 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD84 | **셸 명령 등록부 `EditorCommands`.** EditorFramework 공개 `Commands/EditorCommands`가 `ui::BindingManager` 하나와 등록된 명령 셋 목록(이름 — UE 문맥 이름, 셋 포인터, 소유자 토큰)을 쥔다. 셸 모듈 수명 객체가 쥐고 `EditorShell::Commands()`로 준다. 기능 모듈은 Startup에서 자기 `ui::CommandSet`을 `RegisterSet(name, set, lease)`로 올려 `CommandSetToken`을 받고 Shutdown에서 놓는다(놓으면 `BindingManager::Unregister` — 덮어쓰기는 남는다) | 모듈마다 `BindingManager` — 충돌 검사·파일이 갈라진다(지금 `ShellLevels`) | 확정(권장안) |
| STD85 | **문맥 계층.** 셸이 `Strata.Generic`(Undo Ctrl+Z, Redo Ctrl+Y·보조 Ctrl+Shift+Z, Rename F2, Delete Delete, Duplicate Ctrl+D — UE GenericCommands, 부모 없음)과 `Strata.MainFrame`(Save Current Level Ctrl+S — 부모 없음)을 등록한다. 패널은 같은 명령이면 Generic 정의를 자기 범위 목록에 매핑한다(UE Scene Outliner·Content Browser). 패널 고유 명령이 생기면 그 모듈 셋을 부모 Generic으로 둔다 | 패널마다 Rename·Delete 정의 — 같은 키를 두 번 바꿔야 한다 | 확정(권장안) |
| STD86 | **명령 id.** `Guid{모듈 도메인 상수, 번호}`로 코드에 고정한다(파일이 id로 가리킨다 — 바꾸면 옛 id 항목은 어느 셋에도 맞지 않아 쓰이지 않고 파일에만 남는다, UE도 같다). 도메인 상수는 모듈마다 이름 있는 상수다 | 이름 해시 — 이름을 고치면 id가 바뀐다 | 확정(권장안) |
| STD87 | **사용자 파일.** `UserDataDirectory()/RocksStrata/Config/EditorKeyBindings.json`(배치 파일과 같은 사용자 층 — 20장). 셸이 창을 만들기 전, 기능 모듈 셋이 모두 올라온 뒤 읽는다(없으면 기본, 못 읽으면 Warning 뒤 기본 — `Deserialize`가 원인을 남긴다). 지금 등록되지 않은 명령의 항목도 쥐었다가(Info 로그) 저장에 함께 쓰고, 그 셋이 나중에 등록되면 적용한다(UE `LoadFromCurrentJsonConfig`·`SaveChords` — 꺼졌거나 늦게 올라온 모듈의 덮어쓰기를 다른 키 변경이 지우지 않는다). 바인딩이 바뀔 때마다 원자 교체로 쓴다(실패는 Warning). 사람 없는 실행(self-test·snapshot)은 읽지도 쓰지도 않는다(STD36과 같다) | UE처럼 설정을 닫을 때만 저장 — 비정상 종료에 바꾼 키를 잃는다 | 확정(권장안) |
| STD88 | **실행 경로.** 창 단위: `Strata.MainFrame`·`Strata.Generic`(Undo·Redo — 레벨 기록부) 목록을 주 창 명령에 붙인다(`AddWindowCommands`). 패널: 본체가 Generic 셋·셸 바인딩으로 범위 목록(`ui::CommandList`)을 만들어 Generic 명령을 매핑하고 자기 `OnKeyEvent`에서 `Process`한다(UE `SSceneOutliner`·`SAssetView` `OnKeyDown`의 `ProcessCommandBindings`) — Outliner Rename·Delete(레벨 Undo·Redo는 창 목록), Asset Browser Rename·Duplicate·Delete·Undo·Redo(에셋 기록부 — 22장 STD49). 초점 경로를 거슬러 올라가므로 패널 목록이 창 목록보다 먼저다. 키 직접 비교는 없앤다(재지정이 먹게). 사용자가 필요한 동작(이름 편집 상자를 열 사용자)은 `Application::LastInputUser()`(UiFramework 추가 — 마지막 키 누름·포인터 누름의 사용자, UE `GetUserIndexForKeyboard`)를 읽는다 — 키 명령이면 그 키의 사용자, 메뉴 클릭이면 메뉴를 연 사용자다(개정 3) | `OnKeyEvent` 키 비교 유지 — 바꾼 키가 패널에서 듣지 않는다. `Application::SetCommands` 범위 등록 — Application이 창마다라 탭을 떠 있는 창으로 옮기면 끊긴다(개정 3에서 버림) | 확정(권장안) |
| STD89 | **메뉴 명령 항목.** `MenuFillContext`는 명령 목록을 여럿 쥔다(`AddCommands`, 용량 `MenuCommandListCapacity` = 4 — UE `AppendCommandList`). 명령 항목은 동작이 매핑된 첫 목록을 쓰고, 매핑된 목록이 없으면 넣은 순서로 정의가 있는 첫 목록을 쓴다(꺼진 채 보인다 — UE `FToolMenuContext::GetActionForCommand`, 25장 STD79 개정). 셸 File의 Save Current Level과 Outliner 문맥 메뉴의 Rename·Delete는 명령 항목이다(글·단축키·켜짐을 명령에서). Undo·Redo는 글에 기록 제목이 들어가 동적 묶음으로 두되 동작·단축키는 명령에서 받는다. Asset Browser 문맥 메뉴는 동적 묶음으로 두되(뷰 상태로 켜짐을 정한다) 표시 단축키는 범위 목록 바인딩에서 받는다(`CommandShortcut` — 재지정을 따른다) | 명령 항목 없이 동작만 — 단축키 열이 재지정을 따르지 않는다 | 확정(권장안) |
| STD90 | **Keyboard Shortcuts 패널.** 셸 패널 `KeyboardShortcuts`(Window 메뉴, 기본 배치에는 없음)가 등록된 셋 전부로 `CommandBindingTable`을 짓는다(셋이 늘거나 줄면 표를 다시 짓는다). 충돌은 `ChordEditBox` 팝업이 알리고 Override를 고르게 한다(09장 ST5 완료 기준 "단축키 충돌을 알린다"). 설정 화면(ST5f)이 생기면 그 안으로 옮긴다 | 설정 화면까지 미루기 — 재지정 저장을 사람이 쓸 길이 없다 | 확정(권장안) |
| STD91 | **self-test.** 셸 self-test가 등록된 셋(Generic·MainFrame·AssetEditor 셋 이상 — 33.10절, 패널 모듈 것 없음 — 패널은 Generic을 쓴다)과 창 명령, File의 Save Current Level 명령 항목(단축키 열 = 바인딩), Keyboard Shortcuts 패널 열기·표 행, 덮어쓰기 → 메뉴 단축키·`Serialize`·`Deserialize` 왕복(파일 없이 메모리), 충돌 `FindByChord`를 본다. 패널 self-check는 범위 목록이 Generic 명령을 처리하는지(`Process`) 본다 | | 확정(권장안) |

### 26.4 구조

- EditorFramework 공개 `Commands/`: `EditorCommands.h`(등록부 — `Bindings()`, `RegisterSet`, `SetCount()`·`SetAt(index)`, `FindSet(name)`, 관찰자, 사용자 파일 `EnableFile(directory)`·`SaveFile()` — STD87), `CommandSetToken.h`(옮길 수 있는 손잡이), `EditorCommandSetItem.h`(등록 목록 한 줄 — 이름·셋), `GenericCommandIds.h`(Generic·MainFrame 셋 이름과 명령 id 상수 — 기능 모듈이 매핑한다). 클래스당 파일.
- EditorFramework private `Shell/ShellCommandSets`(셸 셋 둘 정의·등록 — 모듈 Startup, Shutdown에 놓는다), `Shell/ShellKeyboardShortcuts`(패널 등록 — ST5d3, 패널 ID `KeyboardShortcuts`·표시 이름 `Loc("Shell.Panel.KeyboardShortcuts.Name")`), `Shell/KeyboardShortcutsView`(패널 요소 — 등록부 관찰자, 표 짓기). 창 명령 목록(MainFrame Save·Generic Undo·Redo)은 `ShellLevels`가 만들어 창 명령(`AttachCommands`)과 막대 채우기 문맥(`ShellMenuBar::AddCommands`)에 넣는다. 사용자 파일 읽기·쓰기(바뀜 알림 구독)는 `EditorCommands`가 하고, EditorFramework 모듈이 사람 있는 실행에서 `UserDataDirectory()/RocksStrata/Config`로 켠다(배치 파일보다 먼저).
- EditorFramework 공개 `Commands/CommandMenuItems.h`: `CommandShortcut(list, id)`(표시 단축키 — 주 chord가 없으면 보조)·`CommandMenuAction(list, id, toolTip)`(실행·켜짐을 목록에 묻는 메뉴 동작) — 셸 Edit 동적 항목·패널 동적 항목이 함께 쓴다.
- `PanelContext::commands`·`PanelServices::commands`(셸 `EditorCommands` — 패널보다 오래 산다, 없을 수 있다).
- UiFramework `Application::LastInputUser()`(STD88).
- `MenuFillContext`: `commands` 하나 → `AddCommands(const ui::CommandList&)`·`FindCommands(Guid)`(동작이 매핑된 첫 목록, 없으면 정의가 있는 첫 목록 — 정의는 목록의 `Definitions()`, 매핑은 `ui::CommandList::IsMapped`)·`CommandListCount()`.
- `ShellLevels`: 자기 `CommandSet`·`BindingManager`를 없애고 `Initialize(generic, mainFrame, bindings)`로 셸 셋 정의와 등록부 바인딩을 받아 id로 매핑한다(`AttachCommands(app)`가 창 명령으로 붙인다).
- 의존: 바뀜 없음(UiFramework·ToolElements는 이미 EditorFramework 공개·비공개 의존).

### 26.5 세부

1. **등록 순서.** 셸 모듈 Startup에서 Generic·MainFrame 셋을 등록한다(기능 모듈 Startup보다 먼저 — 모듈이 Generic을 부모로 둘 수 있다). `RunWindows`가 사용자 파일을 읽는다(모든 모듈 Startup 뒤).
2. **등록 규칙.** 이름이 비었거나 공백을 품으면 InvalidArgument, 같은 이름·같은 셋이면 AlreadyExists, 할당 실패. 토큰을 놓으면 목록에서 빼고 `BindingManager::Unregister`, 관찰자에 알린다(Keyboard Shortcuts 표가 다시 짓는다).
3. **파일 쓰기.** `BindingManager` 바뀜 알림에서 `Serialize` → `WriteFileAtomically`. 읽는 중(`Deserialize`)에 오는 알림은 쓰지 않는다(읽은 것을 바로 다시 쓰지 않게). 등록되지 않은 명령의 항목도 함께 쓴다(STD87). 셋이 등록될 때 그 셋 기본과 같은 항목은 지운다(`DiffersFromDefault` = 항목 유무). 로그(영어): "The key bindings could not be read from {Path} ({Error}); the defaults are used and that file is not overwritten", "The key bindings in {Path} could not be used ({Error}); the file was kept as {Rejected} and the defaults are used", "The key bindings could not be saved to {Directory}/{File} ({Error})". 읽지 못한 파일(크기·권한·폴더)은 덮어쓰지 않는다 — 그 뒤 저장은 Unsupported만 돌려준다(원인은 `EnableFile`이 한 번 남겼다, 바뀜마다 되풀이하지 않는다 — 배치 파일과 같다). 깨진 파일은 `EditorKeyBindings.rejected.json`으로 남긴 뒤 기본으로 두고 다음 바뀜이 새로 쓴다.
4. **패널 범위 목록.** 본체 `Initialize`에서 `PanelContext::commands`의 Generic 셋과 바인딩으로 `CommandList`를 만들어 매핑하고, `OnKeyEvent` 키 누름에서 `Process(key.chord, repeat)`가 처리하면 Handled다(편집 중인 글자 상자는 초점 경로 앞이라 먼저 받는다). 등록부나 Generic 셋이 없으면 목록 없이 Warning이다(키·명령 항목이 빠진다 — 조용한 대체 없음). Outliner 문맥 메뉴는 자기 목록을 `MenuFillContext`에 넣어 Rename·Delete 명령 항목이 찾게 한다. Outliner Rename은 키·메뉴 모두 다음 프레임에 편집 상자를 연다(메뉴가 닫혀 초점이 돌아온 뒤 — 같은 동작이라 둘을 가르지 않는다). Asset Browser Undo·Redo의 켜짐은 동작 객체가 있으면 늘 참이다(에셋 기록이 비어도 키를 먹는다 — 초점이 Asset Browser에 있을 때 레벨 기록부의 창 목록으로 넘어가지 않게, 바뀌기 전 동작과 같다). Rename·Duplicate·Delete는 메뉴와 같은 뷰 상태(`MenuState`)로 켜진다.
5. **메뉴 단축키 열.** 명령 항목은 `MenuBuilder::AddCommand`가 바인딩에서 지금 chord를 읽는다(메뉴는 열 때마다 채운다 — 재지정이 다음 열기에 보인다).
6. **Keyboard Shortcuts 패널.** `RegisterShellKeyboardShortcuts(panels, commands, view)`가 셸 패널 뒤에 등록한다(기본 배치에 열지 않는다 — Window 메뉴 패널 목록에 저절로 든다). 내용은 `KeyboardShortcutsView`(요소 하나에 자식 표 하나)이고 `Initialize`가 등록부 관찰자를 붙인 뒤 등록 순서의 셋 전부로 `CommandBindingTable`을 짓는다(이름 칸 최소 폭 `KeyboardShortcutsNameMinWidth` 300 — 독 패널 폭, UE 500은 설정 창 폭). 표 `Initialize`는 한 번뿐이라 셋 목록이 바뀌면(`OnCommandSetsChanged`) 새 표를 지어 자식을 바꾼다(검색 글자는 표가 읽을 길을 내지 않아 비운 채 시작한다). 셋이 하나도 없으면 표 없이 빈 패널이다(오류 아님). 새 표를 짓지 못하면 Error 로그와 함께 옛 표를 떼고 빈 패널로 둔다(놓인 셋을 가리키는 표를 남기지 않는다). 그래서 등록부 알림은 할당하지 않는다(사본 없이 번호로 돌고, 알림 안에서 뗀 관찰자 칸은 비워 두었다가 바깥 알림 끝에 지운다 — 알림 안에서 붙인 관찰자는 다음 알림부터 받는다). 셋을 놓을 때는 기록을 꺼내 알림을 마친 뒤 lease를 놓는다(관찰자가 옛 표를 떼는 동안 셋 코드가 살아 있다). 셋이 남은 채 등록부가 소멸하면 계약 위반이라 Error다. 소멸이 관찰자를 뗀다. 셸은 마지막으로 만든 요소를 약한 참조로 기억한다(self-test가 읽는다 — Output Log와 같다).
7. **에셋 편집기 명령(MaterialEditor 5.7절 — ME1b2).** 셋 `Strata.AssetEditor`(33장 33.10절 8)에 `AssetEditorFindInAssetBrowserCommand`(`GenericCommandIds.h`)를 더한다: 글 `Loc("Strata.AssetEditor.FindInAssetBrowser", "Browse to Asset")`, 설명 "Browses and selects the asset in the Asset Browser", 기본 Ctrl+B(UE `FGlobalEditorCommonCommands::FindInContentBrowser` — GlobalEditorCommonCommands.cpp 56행). 메뉴 항목 글은 "Find in Asset Browser...", 툴바 글은 "Browse"다(UE 1252·1441행). 창 명령 목록에 Map되어 그 창 에셋을 주 창 Asset Browser에서 고른다. Generic·MainFrame과 부모 관계가 없어 레벨 편집기의 Ctrl+B와 충돌 검사에 걸리지 않는다(창이 다르다).
8. **에셋 창 닫기(2027-01-03).** 같은 셋에 `AssetEditorCloseCommand`("Close Asset Editor", 기본 Ctrl+W)를 더한다. UE는 에셋 편집기가 메이저 탭이라 `FTabCommands::CloseMajorTab`이 Ctrl+W로 닫는다. Rocks는 창이므로 창의 닫기 단추와 같은 길(저장 물음 포함)로 다음 프레임에 닫는다. 주 창의 레벨 탭은 닫을 수 없어 Ctrl+W가 아무것도 하지 않는다(UE와 같다).

### 26.6 시험

- EditorTests(EditorFramework) `EditorCommands_*`(8): 등록 규칙(빈 이름·공백·같은 이름·같은 셋)·충돌 범위 편입·토큰 옮기기·놓기(Unregister·관찰자·다시 등록·뗀 관찰자·놓아도 덮어쓰기 남음), 알림 안에서 자기·다른 관찰자 떼기와 새 관찰자 붙이기(`ListenersDetachDuringNotification`), `MenuFillContext` 명령 목록 여럿(매핑된 목록 우선·없으면 넣은 순서·같은 목록·용량·값 복사), 파일 없음 → 기본·쓰지 않음, 바뀜 알림 저장 → 새 등록부 왕복, 읽는 중 쓰기 없음(사람이 고친 글 그대로), 깨진 파일 rejected 남김 → 기본 → 다음 바뀜 저장, 읽지 못한 파일(파일 자리 폴더) 덮어쓰지 않음·`SaveFile` Unsupported.
- UiFramework `UiFramework_BindingManagerSetsSlotsFindsChordsAndRoundTripsJson5`: 등록되지 않은 명령 항목을 쥐고 `Serialize`가 함께 씀, 늦게 등록된 셋에 적용, 그 셋 기본과 같은 항목은 등록 때 지움.
- 셸 self-test(ST5d1 몫): 셸 셋 등록(33.10절 뒤 셋), 사람 없는 실행은 파일을 켜지 않음, 막대 채우기 문맥이 창 목록 둘로 Save·Undo를 찾음, File Save Current Level 명령 항목과 기본 단축키·`FindByChord`.
- UiFramework `UiFramework_CommandsLastInputUserFollowsKeyAndPress`: 처음 0, 키 누름·포인터 누름의 사용자, 키 뗌·포인터 이동은 그대로, 키 명령 실행 중 그 키의 사용자.
- 셸 self-test STD91, Outliner·Asset Browser self-check 범위 목록 검사: Outliner 레벨 흐름의 지우기와 Asset Browser F2 편집을 범위 목록 `Process`(바인딩의 지금 chord)로 하고, Outliner 문맥 메뉴 ActorEdit가 Rename·Delete 명령 항목이다.
- 셸 self-test ST5d3 몫: Keyboard Shortcuts 패널을 열면 표에 Generic Undo·MainFrame Save 행이 있고, 그린 패널 영역에 글자가 있으며(캡처를 `Saved/RocksStrata/KeyboardShortcuts.ppm`에 쓴다 — 사람·도구가 본다), 시험 셋을 등록하면 표가 다시 지어져 그 행이 생기고 놓으면 빠진다. Save 주 칸을 덮어쓰면 표 칸·메뉴 단축키(`CommandShortcut`)·`FindByChord`가 새 chord를 따르고, `Serialize` → 표 "Reset All"(`ResetAll`) → 기본 → `Deserialize`가 덮어쓰기를 되살린다(파일 없이 메모리). 충돌: Undo 기본 chord를 Generic 범위에서 찾으면 Undo다(`ChordEditBox` 충돌 팝업이 쓰는 조회). 끝에 `ResetAll`로 기본에 돌리고 패널을 닫는다(요소가 사라진다).
- snapshot은 바뀌지 않는다(Keyboard Shortcuts 패널은 기본 배치에 없다) — 패널 화면은 self-test 캡처로 본다.

### 26.7 한계와 후속

- 콘솔 입력(21장 STD39)은 CVar 연결(ST5f 설정과 함께) 때다. 명령 셋 내보내기·가져오기 파일, 마우스 chord는 후속이다.
- Edit 메뉴 되돌리기 합치기(객체 Transaction 기록부와 에셋 조작 기록부를 하나의 순서로 — 22장 한계)는 따로 둔다(ST5d는 단축키 경로만).
- 명령 이름·설명은 `String`(UiFramework `CommandInfo`)이라 현지화는 LZ2c 때 Text로 바뀐다.
- 주의(UE와 같은 한계): Generic·MainFrame·AssetEditor 셋은 모두 부모가 없어 서로 관련 문맥이 아니다. 그래서 MainFrame 명령을 Generic 단축키(예: Open Level을 Ctrl+Z)로 바꿔도 충돌 팝업이 뜨지 않고, 주 창 목록 처리 순서가 이긴다(UE GenericCommands·MainFrame도 부모 없는 같은 구조).
- 주의: `ShellCommandSets` 정의 중간에 할당이 실패하면 셋에 일부 명령이 남아 다시 정의할 때 첫 `Add`가 AlreadyExists로 실패한다(시작 OOM — 셸이 시작을 멈춘다).

### 26.8 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST5d1 | 완료 — `EditorCommands`·`CommandSetToken`·`EditorShell::Commands()`, 셸 셋 Generic·MainFrame(`ShellCommandSets`), 사용자 파일, `MenuFillContext::AddCommands`, `ShellLevels` 이전, File Save 명령 항목 | EditorTests `EditorCommands_*`, self-test |
| ST5d2 | 완료 — Outliner·Asset Browser 범위 목록(Generic 매핑, `OnKeyEvent`가 `Process` — 키 비교 없앰), `Application::LastInputUser`, `CommandMenuItems.h`, Outliner 문맥 메뉴 Rename·Delete 명령 항목, Asset Browser 메뉴 단축키를 바인딩에서, Redo 보조 Ctrl+Shift+Z(STD85 — ST5d1 코드가 Undo에 두었던 것 정정) | EngineTests `UiFramework_Commands*`, self-test |
| ST5d3 | Keyboard Shortcuts 패널, self-test STD91 | self-test, 패널 캡처 |

### 26.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-09 | 설계: 확인한 사실(UE `TCommands`·`FInputBindingManager`·Keyboard Shortcuts), STD84–STD91, 구조·세부·시험·한계, 단계 ST5d1–ST5d3 |
| 2 | 2026-12-09 | ST5d1 구현: 26.4절 사용자 파일은 `EditorCommands::EnableFile`·`SaveFile`, 셸 셋은 `ShellCommandSets`, `MenuFillContext::FindCommands`, `ShellLevels::Initialize`; 26.5절 3 로그 문구·막힌 쓰기·rejected 파일; 26.6절 시험 범위 |
| 3 | 2026-12-09 | ST5d2 설계 정정: STD88 패널 목록은 본체 `OnKeyEvent`가 `Process`(UE 확인 — `Application::SetCommands`는 창마다라 버림), 명령 사용자 `Application::LastInputUser`; STD89 Asset Browser 단축키 표시; 26.4절 `CommandMenuItems.h`·`PanelContext::commands`; 26.5절 4; 26.6절 시험 |
| 4 | 2026-12-10 | ST5d2 구현: 26.5절 4 Asset Browser Undo·Redo 켜짐(늘 참 — 레벨 기록으로 넘기지 않음)·Rename·Duplicate·Delete는 `MenuState`; 26.8절 완료 기준(UiFramework 시험은 EngineTests 대상) |
| 6 | 2026-12-12 | 교차 검증 반영: STD86·STD87 등록되지 않은 명령 항목 보존(UE `LoadFromCurrentJsonConfig`, `BindingManager::Register`가 기본과 같은 항목 정리), STD89·26.4절 `FindCommands`는 매핑된 목록 우선(`CommandList::IsMapped`), 26.5절 6 등록부 알림 무할당·lease는 알림 뒤·소멸 Error, STD91·26.2절 AssetEditor 셋, 26.6절 시험 8개·UiFramework 보존 시험, 26.7절 부모 없는 셋 충돌·정의 OOM 주의 |
| 7 | 2026-12-17 | 26.5절 7: `AssetEditorFindInAssetBrowserCommand`(Browse to Asset, Ctrl+B — UE FindInContentBrowser) — MaterialEditor 5.7절 ME1b2 |
| 5 | 2026-12-10 | ST5d3 상세: 26.4절 `KeyboardShortcutsView`·패널 ID, 26.5절 6 패널(셋 바뀜에 새 표, 이름 칸 300, 짓기 실패는 빈 패널), 26.6절 self-test 항목·캡처 파일 |
| 8 | 2027-01-03 | 26.5절 8: `AssetEditorCloseCommand`(에셋 창 닫기, Ctrl+W — UE CloseMajorTab) |
