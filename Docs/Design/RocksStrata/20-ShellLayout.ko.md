## 20. 배치 저장·복원과 패널 메뉴(ST5a 상세 설계)

ST5a(09장)의 기준이다. 셸(16장)의 주 독 영역 배치를 사용자 폴더에 저장하고 다음 실행에 되살리며, Window 메뉴가 패널 열림 상태와 배치 저장·되돌리기를 보인다. 상태: 개정 16(2027-01-01 — 20.9절 1·2: Inspector 몫을 UE와 같게 1 / 1.4로, 배치 판 9). 개정 15(2026-12-31 — 20.12절 3: 열지 않는 확장의 가장자리 배치도 닫힌 자리가 됨). 개정 14(2026-12-25 — 20.6절·20.12절 4·8: 떠 있는 창을 배치 파일에 저장). 개정 13(2026-12-25 — 20.12절 3: 닫힌 자리를 배치 파일에 저장). 개정 12(2026-12-25 — 모드 콤보는 51장). 개정 11(2026-12-24 — 20.12절 3: 닫은 자리는 묶음째 남는다). 개정 10(2026-12-20 — 20.2절 STD279 주 창 처음 최대화). 개정 9(2026-12-17 — 20.10절 10 에셋 편집기 창 상태 표시줄·서랍 줄, MaterialEditor 5.7절 ME1b). 개정 8(2026-12-12 — 20.12절 패널 여는 자리 UE 규칙). 개정 6(2026-12-12 — 20.10절 L2 구현 끝, 구현 중 정한 것 반영). 개정 5(20.9절 UE 기본 배치, 20.10절 상태 표시줄 서랍 설계). 개정 3(모르는 탭은 빼고 복원). 개정 1(설계와 ST5a1 구현).

### 20.1 확인한 사실

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| 독 영역은 창 하나의 트리를 JSON으로 쓰고 읽는다. 문서에 `formatVersion`·`layoutVersion`이 있고, 읽기 실패는 기존 배치를 유지한다: 손상 `CorruptData`, 형식·배치 판 차이 `Unsupported`, 문서의 탭이 모두 모르는 ID `NotFound`(빈 창으로 굳지 않게 — UE 주 영역 규칙). 일부만 모르면 그 탭만 빼고 복원한다(개정 3 — UiToolkit 6.2절 DK1, Warning 하나). 문서에 없는 등록 탭은 성공 시 닫힌다 | `ToolElements/Docking/DockManager.h:120-131`, `DockLayout.cpp:21-110` | 저장 형식은 독 영역 것을 그대로 쓴다. 셸은 판 차이와 거부(손상·모두 모르는 패널)를 따로 다룬다 |
| 주 창은 `UiWindowSet::Step`의 닫기 경로를 거치지 않는다(`OnWindowClosing`은 주 창이 아닌 창만). `Run`이 끝나면 남은 떠 있는 창마다 `OnWindowClosing(closeRequested = false)`가 불리고 `DockWindowController`가 그 탭을 주 창 독 영역으로 되돌린다 | `UiWindowSet.cpp:848-850·987-1001`, `DockWindowController.cpp:372-384` | `Run` 뒤의 주 독 영역은 모든 패널을 가진다 — 종료 저장은 `Run` 뒤에 한다 |
| 떠 있는 창으로 옮긴 탭은 등록째 그 창 영역으로 간다 | `DockManager.h:101`, 16.3절 5 | 실행 중 저장(메뉴)도 떠 있는 창을 따로 싣는다(개정 13 — 20.12절 8) |
| UiDemo는 사용자 파일 규칙 `DemoSettingsFile`을 쓴다: 읽지 못한 파일은 덮어쓰지 않음, 손상 원본을 첫 쓰기 전에 남김, 원자 쓰기. 배치는 종료 때 저장한다 | `Programs/UiDemo/Private/DemoSettingsFile.h`, `Main.cpp:669-695·800-820` | 같은 규칙을 에디터 공개 형식으로 옮긴다(데모 코드를 링크하지 않는다) |
| UE는 배치 이름에 판을 넣는다(`LevelEditor_Layout_v1.8`). 저장된 이름이 없으면 기본 배치를 쓰고, 판을 올리면 옛 배치는 버려진다. 저장 자리는 `GEditorLayoutIni`(프로젝트 `Saved/Config/<플랫폼>Editor/EditorLayout.ini`, JSON 먼저 시도) | UE 5.8.4 `SLevelEditor.cpp:1685-1702`, `LayoutService.cpp:259-300`, `ConfigCacheIni.cpp:6654` | 이름과 판을 나눈다(Rocks는 판을 파일 안에 적는다 — 20.2절 STD32) |
| UE는 탭 관리자가 바뀔 때 저장을 요청한다(`FTabManager::RequestSavePersistentLayout` — 다음 tick에 저장) | UE 5.8.4 `TabManager.h:1010-1013` | 독 영역에 변경 알림이 없어 ST5a는 종료·메뉴 저장만 한다(20.6절) |
| 사용자 폴더 뿌리 `UserDataDirectory`(Windows Roaming AppData, macOS `~/Library/Application Support`)와 원자 쓰기 `WriteFileAtomically`(없는 폴더를 만든다)가 있다 | `HostConfig/HostSettings.h:97-99`, `AssetDatabase/AtomicFileWrite.h:25-30` | 셸이 폴더를 정하고 원자 쓰기로 저장한다 |

### 20.2 결정

| ID | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD32 | **이름 + 판.** 배치는 이름(파일 이름 — `[A-Za-z0-9_-]` 1–64자)으로 찾고 판은 파일 안 `layoutVersion`이다. 판이 다르면 기본 배치로 시작하고 다음 저장이 덮어쓴다(옮기기 규칙 없음 — 하위 호환을 두지 않는다). 셸 배치는 이름 `StrataShell`, 판 `ShellLayoutVersion`(기본 패널 집합이나 기본 배치를 바꾸면 올린다) | UE처럼 이름에 판을 넣는다(`StrataShell_v1`) — 옛 판 파일이 쌓이고 정리 규칙이 따로 필요하다 | 확정(권장안) |
| STD33 | **자리는 사용자 폴더, 프로젝트 무관.** `<UserData>/RocksStrata/Config/Layouts/<이름>.json`. 프로젝트 열기(ST7) 뒤에도 같은 자리다 — 배치는 사람을 따라간다 | UE처럼 프로젝트 `Saved/Config` — 프로젝트마다 배치를 다시 잡아야 한다. 프로젝트별 배치가 필요하면 ST7에서 덮어쓰기 층으로 더한다 | 확정(권장안 — 11장 차이) |
| STD34 | **거부는 원본을 남긴다.** 손상·모르는 패널 ID로 복원을 거부하면 Warning을 남기고 기본 배치로 시작하며, 첫 저장 전에 원본을 `<이름>.rejected.json`으로 남긴다(남기지 못하면 저장하지 않는다). 있던 파일을 읽지 못하면(크기 초과·공유 위반·권한) Error를 남기고 그 실행 동안 저장하지 않는다. 판 차이는 Info다(정상 흐름) | 손상 파일을 조용히 덮어쓴다 — 사용자 배치를 원인 없이 잃는다 | 확정(권장안) |
| STD35 | **저장 시점은 종료와 메뉴.** 셸 `Run`이 끝난 뒤(떠 있는 창을 열린 모습으로 기록하고 탭이 주 창으로 돌아온 뒤 — UiToolkit 33.25절) 저장하고, Window 메뉴 Save Layout이 바로 저장한다. 종료 저장 실패는 Error와 종료 코드 `LayoutSaveFailed`다 | UE처럼 바뀔 때마다 저장 — 독 영역 변경 알림이 먼저 필요하다(20.6절) | 확정(권장안) |
| STD36 | **사람 없는 실행은 사용자 파일을 쓰지 않는다.** self-test·snapshot은 저장 배치를 읽지도 쓰지도 않는다(결정적 — 설정 시스템 봉인 모드와 같은 뜻). self-test는 메모리 안 왕복으로 배치 경로를 검사한다(20.5절) | 시험 폴더를 따로 받는다 — 셸 명령줄이 늘고 파일 규칙은 EditorTests가 이미 본다 | 확정(권장안) |
| STD37 | **패널 메뉴는 Window 메뉴다.** 패널 목록(등록 순서 — 열려 있으면 체크 표시, 누르면 열고 앞으로), 구분선, Save Layout·Reset Layout. Reset Layout은 시작 때 떠 둔 기본 배치로 되돌린다. 이름 붙인 사용자 배치(UE Save Layout As·Load Layout)는 이름 입력 modal(ST5e) 뒤다 | 패널 목록에 토글(누르면 닫기) — UE Window 메뉴도 열기·앞으로만 한다 | 확정(권장안) |
| STD279 | **주 창은 처음 최대화로 연다.** 사람 실행의 주 창(레벨 편집기)은 `WindowDesc::initiallyMaximized`로 최대화해 열고 복원 크기는 1280×720(작업 영역 가운데)이다 — UE `FRootWindowLocation` 기본값(`InitiallyMaximized` 참, `WindowSize` 1280×720 — `MainFrame/Private/Frame/RootWindowLocation.h` 35–40행)과 같다. 홈 창(43장)도 최대화라 홈 → 에디터 다시 실행 사이에 창 크기가 바뀌지 않는다. 사람 없는 실행(self-test·snapshot)은 숨긴 창을 지금처럼 1600×900으로 둔다(배치·캡처 검사가 모니터와 무관한 크기를 본다). 위치·크기·최대화 저장은 20.6절 한계 그대로다 | 고정 1600×900(지금 — 홈 창 최대화 뒤 작은 창으로 바뀜) | 확정(권장안) |
| STD463 | **패널 메뉴는 쓰임으로 나눈다**(STD37의 "등록 순서" 한 목록을 대신함 — UE `FMainMenu::RegisterWindowMenu`·`WorkspaceMenuStructure`). 등록하는 쪽이 `PanelDesc::menu`(`PanelMenuPlace`)로 자리를 고른다. Window는 "Level Editor"(맨 앞에 Inspector 하위 메뉴, 이어서 패널), "Log"(Message Log·Output Log), "Layout"(Save Layout, Reset Layout, 구분선, Enable Fullscreen) 묶음이다. Tools는 "Tools"(Audio Inspector)와 "Instrumentation"의 Debug 하위 메뉴(Element Tree·Tool Parts)다. 항목은 이름순이고 탭 아이콘이 붙는다. 다른 메뉴가 여는 패널(Editor Preferences·Project Settings·Keyboard Shortcuts·Translations·Reference Viewer)은 `Hidden`이라 두 번 보이지 않는다. Enable Fullscreen(Shift+F11)은 주 창을 테두리 없는 전체 화면과 창 모드 사이에서 바꾼다 | UE처럼 Viewport·Outliner·Content Browser도 하위 메뉴로 — 우리는 탭이 하나뿐이라 한 번 더 누르게만 된다. 탭이 늘면 Inspector처럼 묶는다 | 확정(UE 일치) |

### 20.3 `LayoutFile`(EditorFramework 공개)

`EditorFramework/Layouts/LayoutFile.h`. 배치 하나의 사용자 파일이다(셸 배치, 뒤에 에셋 편집기 배치 — ST12).

```cpp
enum class LayoutRestoreState : uint8 { Restored, Missing, VersionChanged, Rejected, Unreadable };

class LayoutFile {
public:
    // directory·name은 이 객체보다 오래 산다(복사하지 않는다).
    LayoutFile(Allocator& allocator, StringView directory, StringView name, uint32 version) noexcept;
    static bool IsValidName(StringView name) noexcept;
    Result<LayoutRestoreState> Restore(ui::DockManager& area) noexcept;
    Result<void> Save(const ui::DockManager& area) noexcept;
};
```

- `Restore`: `<directory>/<name>.json`을 읽어(상한 `MaxLayoutFileBytes` 1 MiB) 독 영역에 적용한다. 없으면 `Missing`, 적용하면 `Restored`, 판·형식 차이(`Unsupported`)면 Info와 `VersionChanged`, 손상(`CorruptData`)·모두 모르는 패널(`NotFound`)과 저장 배치가 여는 패널을 만들지 못한 실패(기본 배치에서는 닫혀 있어 드러나지 않던 것)면 Warning과 `Rejected`(원본을 쥔다 — 저장 파일이 시작을 막지 않는다), 읽기 실패면 Error와 `Unreadable`(그 객체의 저장을 막는다). `Missing`·`VersionChanged`·`Rejected`·`Unreadable`은 독 영역을 바꾸지 않는다(기본 배치 유지). 오류: 빈 directory·이름 규칙 위반 `InvalidArgument`(Error — 계약 위반), 독 영역의 `Busy`(탭 생성 중), 할당 실패 `OutOfMemory`. `IsSaveBlocked`가 읽기 실패로 막힌 저장을 알린다. 두 번 부르면 앞의 거부 원본을 버리고 다시 판정한다.
- `Save`: 독 영역의 `SaveLayout(version)`을 원자적으로 쓴다. 읽지 못한 파일이면 처음 한 번 Error를 남기고 `Unsupported`. 거부 원본이 있으면 먼저 `<name>.rejected.json`으로 남기고(하나만 둔다 — 앞서 남긴 거부 원본을 덮는다)(실패하면 그 오류 — 저장하지 않는다) 성공하면 원본을 놓는다. 쓰기 실패는 Error와 그 오류. 디렉터리 동기화를 확인하지 못하면(`notDurable`) Warning이다.
- 소유 스레드에서만 쓴다(독 영역과 같다).

### 20.4 셸 연결

`EditorFramework` 비공개 `ShellLayout`(`Private/Shell/ShellLayout.h`)이 주 독 영역·`LayoutFile`·기본 배치 사본을 쥔다.

1. 폴더: 사람 있는 실행은 `UserDataDirectory` + `/RocksStrata/Config/Layouts`. 뿌리를 얻지 못하면 Error를 남기고 그 실행은 저장·복원을 끈다(창은 기본 배치로 연다). 사람 없는 실행은 끈다(STD36).
2. 시작: 기본 패널을 등록·연 뒤(`RegisterShellPanels`) `CaptureDefault`가 기본 배치를 메모리에 떠 두고(Reset Layout이 쓴다), 저장이 켜져 있으면 `RestoreSaved`가 저장 배치를 적용한다.
3. 종료: `UiWindowSet::Run`이 돌아온 뒤 `Save`. 실패는 `LayoutSaveFailed`(11). 읽지 못한 파일로 막힌 저장(`CanSave` 거짓)은 건너뛴다 — 덮어쓰지 않는 것이 의도이고 원인은 복원 때 Error로 남았다.
4. Window 메뉴(STD37·STD463): 패널 항목은 `MenuCheckKind::Check`이고 `isChecked`가 `PanelRegistry::IsOpen`(주 독 영역에서 열림)이다. Save Layout은 `ShellLayout::Save`(꺼져 있거나 읽지 못한 파일로 막히면 비활성), Reset Layout은 `ShellLayout::Reset`(기본 배치 사본을 `RestoreLayout`). 실패는 Warning이다(메뉴 동작은 실행을 멈추지 않는다).
5. 셸 문자열(16.13절 표에 더함): `Menu.Window.SaveLayout`("Save Layout", 툴팁 "Saves the current panel layout"), `Menu.Window.ResetLayout`("Reset Layout", 툴팁 "Restores the default panel layout").

### 20.5 시험

- EditorTests `LayoutFile_*`(임시 폴더): 저장 → 새 독 영역에 복원(열린 패널·활성 탭 같음), 없는 파일 `Missing`, 판 차이 `VersionChanged`(배치 유지 — 다음 저장이 덮어씀), 손상 `Rejected` → 저장이 `.rejected.json`에 원본을 남김, 모르는 패널 `Rejected`, 저장 배치가 여는 패널의 생성 실패 `Rejected`(기본 배치 유지), 읽지 못한 파일(그 이름의 디렉터리) `Unreadable` → 저장 `Unsupported`·파일 그대로, 이름 규칙(빈 이름·`/`·`..`·65자 `InvalidArgument`), 빈 디렉터리 `InvalidArgument`.
- self-test(16.6절 검사에 더함): 기본 배치 사본이 있다, Tool Parts를 닫은 배치를 `SaveLayout`해 Reset Layout 뒤 둘 다 열리고, 그 사본을 `RestoreLayout`하면 Tool Parts가 닫히며, 다시 Reset하면 둘 다 열린다. Window 메뉴 체크 표시의 원천 `PanelRegistry::IsOpen`이 패널 닫기·열기를 따른다(메뉴 팝업은 열 때 만들어져 self-test가 항목을 직접 보지 않는다). 사용자 파일을 쓰지 않는다(`IsPersistent` 거짓).
- 읽지 못한 파일 시험은 같은 이름의 디렉터리로 만든다(Windows에서 `DependencyFailed`로 읽기 실패 — 오류 종류와 무관하게 `Unreadable`).

### 20.6 한계와 후속

- 떠 있는 창의 자리·크기·배치는 저장한다(개정 13 — UiToolkit 33.25절). 주 창 위치·크기·최대화는 저장하지 않는다(주 창은 늘 처음 최대화 — STD279. UE는 `FRootWindowLocation::SaveToSettings`로 저장한다).
- 모르는 패널 ID는 그 탭만 빼고 복원한다(개정 3 — 독 영역 DK1: 빈 묶음·분할 정리, 빠진 활성 탭 대신 마지막 남은 탭, Warning 하나). 탭이 모두 모르는 것일 때만 배치를 거부한다. UE는 모르는 탭 자리를 보존해 모듈이 다시 켜지면 그 자리에 연다. Rocks는 빠진 탭이 배치 데이터에 남지 않아, 플러그인을 끈 채 저장하면 그 패널 자리가 다음 저장에서 사라진다. 자리 보존은 후속이다.
- 바뀔 때마다 저장(UE `RequestSavePersistentLayout`)은 독 영역 변경 알림이 생기면 더한다. 그 전에는 비정상 종료 때 그 실행의 배치 변경을 잃는다.
- 패널 등록 해제(ST7 모듈 언로드)가 생기면 Window 메뉴 팝업이 열린 동안에는 해제하지 않는다(메뉴 항목이 등록의 ID 문자열을 가리킨다).

### 20.7 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST5a1 | `LayoutFile`, `ShellLayout`, Window 메뉴 패널 체크·Save Layout·Reset Layout, 종료 저장, `PanelRegistry::IsOpen`, EditorFramework 의존 HostConfig | EditorTests `LayoutFile_*`, `RocksStrata --self-test` 배치 검사 |

### 20.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 18 | 2027-01-03 | STD463: 패널 메뉴를 묶음으로 나누고 아이콘을 붙임, Enable Fullscreen, Tools의 Tools·Instrumentation 묶음 |
| 16 | 2026-12-31 | 20.13절: 창 오른쪽의 옆 칸(패널을 탭 없이 나란히 두는 자리), Alt+F1·F1, 상태 표시줄 단추 |
| 17 | 2026-12-31 | 20.13절 5·10: 옆 칸 머리 줄의 그림과 높이, 상태 표시줄 단추의 글자를 세로 가운데에(UiToolkit 32.6절) |
| 15 | 2026-12-30 | 확장 패널의 `placement.edge`를 닫힌 자리로 선언한다(20.12절 3) |
| 14 | 2026-12-25 | 떠 있는 창의 자리·크기·배치를 배치 파일에 저장하고 다음 실행에 다시 연다(UiToolkit 33.25절, UE와 같다). Save Layout도 싣고, Reset Layout은 떠 있는 창을 거둔다 |
| 13 | 2026-12-25 | 닫은 패널의 자리를 배치 파일에 저장한다(20.12절 3 — UiToolkit 33.19절 1 개정 19, UE와 같다). 독 창 제어의 함수가 집 창을 받는다(UiToolkit 33.24절 — 에셋 편집기 창의 탭도 창 밖에 띄운다) |
| 12 | 2026-12-25 | 20.11절: 모드 콤보의 자리를 51장(편집 모드 틀)으로 넘김 |
| 11 | 2026-12-24 | 설정 패널 둘을 새 창으로 열 때 크기를 작업 영역의 65%로 바로잡음(20.12절 STD167) |
| 10 | 2026-12-20 | STD279: 사람 실행의 주 창을 처음 최대화(복원 1280×720)로 연다 — 사람 실행 확인에서 홈 창(최대화) 뒤 주 창이 1600×900으로 줄어 드러남. 사람 없는 실행은 1600×900 유지 |
| 9 | 2026-12-17 | 20.10절 10: 에셋 편집기 창은 상태 표시줄·서랍 줄이 있음(창마다 자기 서랍 — MaterialEditor 5.7절 ME1b2·ME1b3), 띄운 패널 창은 없음 |
| 8 | 2026-12-12 | 패널 여는 자리를 UE 규칙으로(20.12절 STD167–STD169, 단계 L4) — 사용자 지적: Preferences가 뷰포트에 붙음. 열린 탭 앞으로 → 닫힌 자리 되살림 → 새 창 1000×600, Run 끝 떠 있는 탭은 닫힌 채 돌아감 |
| 7 | 2026-12-12 | 주 툴바 설계·구현(20.11절 STD164–STD166, 단계 L3 완료) — 등록부 메뉴 `Shell.MainToolBar`·`Shell.MainToolBar.Settings`, `ShellToolBar`, File·Play·Settings 셸 항목 |
| 6 | 2026-12-12 | L2 구현 끝: `PanelDrawer`·`PanelDrawerHost`·`ShellDrawers`, `DrawerDesc::order`, `FinishAnimations`, `SearchBox` 초점 위임, Content Drawer 문구는 Asset Browser 모듈 키 |
| 5 | 2026-12-12 | 상태 표시줄 서랍 설계(20.10절 STD158–STD163, 단계 L2a–L2c) |
| 4 | 2026-12-12 | UE 기본 배치(20.9절 STD157): 가운데 레벨 뷰포트 자리, 오른쪽 기둥 Outliner·Inspector(가장자리), 아래 Asset Browser·Output Log, Tool Parts 기본 닫힘, `DockAtEdge`, 판 6. 후속 L2 서랍·L3 툴바 |
| 3 | 2026-12-12 | 독 영역이 모르는 탭을 빼고 복원한다(UiToolkit 6.2절 DK1). 탭이 모두 모를 때만 `NotFound`로 거부한다. 모르는 패널로 배치 전체를 거부하던 설명을 고쳤다(30장 ST7c4에서 드러남) |
| 2 | 2026-12-08 | ST5a 리뷰 반영(권장 2·참고 2): 패널 생성 실패 등 그 밖의 복원 실패도 `Rejected`(저장 파일이 시작을 막지 않음), 읽지 못한 파일은 종료 저장을 건너뛰고 Save Layout을 끔(`IsSaveBlocked`·`CanSave`), 거부 원본은 하나만, `EnableFile` 두 번째 호출 거부 |
| 1 | 2026-12-08 | 설계(STD32–STD37)와 ST5a1 |

### 20.9 UE 기본 배치(개정 4)

사용자 요청(2026-12-12 — "기본 에디터 레이아웃은 언리얼 에디터와 맞춰"): 가운데를 개발용 Tool Parts가 차지하던 배치를 UE 레벨 편집기 기본 배치로 바꾼다.

1. **확인한 사실**(UE 5.8 `Source/Editor/LevelEditor/Private/SLevelEditor.cpp` 1702–1778행 `LevelEditor_Layout_v1.8`):
   - 맨 위 가로 분할: 왼쪽(몫 1) 세로 분할 | 오른쪽 기둥(몫 0.25, 세로 분할 — 창 높이 전체).
   - 왼쪽 세로 분할: 위(몫 0.75) = 세로 도구 막대(0.15, 탭 줄 숨김)·Place Actors(닫힘)·레벨 뷰포트(몫 1, 탭 줄 숨김 — 탭 이름 "Viewport 1", 1490행) | 아래(몫 0.4) = Content Browser 1·Sequencer·Output Log 묶음(모두 닫힘 — UE 5는 상태 표시줄 서랍 Content Drawer·Output Log로 연다).
   - 오른쪽 기둥: 위(몫 0.4) Outliner(열림)·Layers(닫힘) | 아래(몫 1) Details(열림)·World Settings(닫힘).
2. **STD157 — 기본 배치는 UE `LevelEditor_Layout_v1.8`이다.**
   - 가운데: 레벨 뷰포트 자리 패널 `LevelViewport`("Viewport 1"). 장면 그리기(ST9b)가 오기 전에는 셸 안내 패널("The level viewport will appear here.")이다. ST9b의 `EditorViewport` 모듈이 같은 ID로 내용을 맡는다(셸 자리 패널은 그때 뺀다).
   - 오른쪽 기둥: Outliner를 독 영역 오른쪽 가장자리(몫 0.2 — UE 1 : 0.25)에, Inspector를 그 아래(몫 1 / 1.4 — UE Outliner 0.4 : Details 1)에 붙인다. 가장자리라 창 높이 전체다.
   - 아래: Asset Browser·Output Log 묶음을 뷰포트 아래(몫 0.3)에 둔다. UE는 이 묶음이 닫혀 있고 서랍으로 연다 — 서랍(L2)이 생기면 기본 닫힘으로 바꾼다. 그 전에는 열어 둔다(에셋을 열 길이 없어지지 않게).
   - Tool Parts는 기본 배치에서 닫는다(개발 도구 — Window 메뉴로 연다, UE Widget Reflector처럼).
   - 셸 배치 판 `ShellLayoutVersion` 6(Inspector 몫을 0.6에서 고친 뒤 9 — 옛 저장 배치는 기본 배치로 바뀐다 — STD32).
3. **가장자리 붙이기**: `DockManager::DockAtEdge(id, side, share)`(UiToolkit — 루트를 새 분할로 감싼다, Center는 InvalidArgument), `PanelRegistry::DockAtEdge`, `PanelPlacement::edge`(참이면 relativeTo 대신 독 영역 가장자리 side). 확장 등록 순서와 무관하게 오른쪽 기둥이 창 높이 전체다.
4. **후속**:
   - L2 상태 표시줄 서랍: Content Drawer(Asset Browser)·Output Log 단추와 아래에서 올라오는 서랍(UE `SStatusBar`·`FStatusBarDrawer`). 생기면 아래 묶음을 기본 닫힘으로 바꾸고 판을 올린다.
   - L3 메인 툴바: 메뉴 아래 도구 막대(UE `LevelEditor.LevelEditorToolBar` — Save·Mode·Add·Play 묶음). 명령이 생기는 단계(ST9·ST10)에 맞춰 채운다.
5. **단계**:

| 단계 | 내용 | 확인 |
|---|---|---|
| L1 | 완료 — `DockAtEdge`·`PanelPlacement::edge`, 셸 `LevelViewport` 자리 패널, Outliner 가장자리 배치, Tool Parts 기본 닫힘, 판 6 | EngineTests `ToolElements_DockAtEdgeWrapsTheWholeTree`, self-test, snapshot 직접 확인 |
| L2 | 상태 표시줄 서랍(Content Drawer·Output Log) — 세부는 20.10절 L2a–L2c | 시험, self-test 캡처 |
| L3 | 메인 툴바 | self-test 캡처 |

### 20.10 상태 표시줄 서랍(L2, 개정 5)

1. **확인한 사실**(UE 5.8):
   - `Developer/ToolWidgets` `SWidgetDrawer`(상태 표시줄 단추 줄·서랍 등록·열기/닫기)와 그 안의 `SDrawerOverlay`(몸체)가 범용 부품이고, `Editor/StatusBar` `UStatusBarSubsystem`이 Content Drawer·Output Log 서랍을 등록한다.
   - 몸체는 창 overlay 아래 정렬 slot이다(여백 왼쪽·오른쪽 10, 위 20, 아래 = 상태 표시줄 높이 — `OpenDrawer` 619–646행). 높이는 창 높이의 0.33으로 시작하고 최대 0.9다. 위 가장자리를 끌어 바꾸며, 서랍별 비율을 EditorSettings `DrawerSizes`에 저장한다. 열고 닫기는 0.15초 `QuadOut`으로 아래에서 미끄러진다(render offset). 바탕은 `StatusBar.DrawerBackground`(Panel 색 둥근 5)이고, 그림자는 `StatusBar.DrawerShadow`다.
   - 닫힘(`OnGlobalFocusChanging`): 초점이 서랍·단추 줄 밖으로 가면 닫는다. 모달 창이 있거나 서랍 안에서 연 메뉴로 가는 초점은 예외다. 창 활성화가 원인이면 닫지 않는다. 같은 단추를 다시 눌러도 닫고, 다른 서랍을 열면 앞 서랍을 닫는다. Esc 처리는 없다.
   - 내용은 서랍 전용 인스턴스다. 처음 열 때 만들어 그 뒤에도 쓴다(`OnGetContentBrowser`·`OnGetOutputLog`). 내용 안 "Dock in Layout" 단추는 배치에 탭을 열고(Content Browser는 설정 복사) 서랍은 그대로 쓸 수 있다.
   - 단축키: `OpenContentBrowserDrawer` Ctrl+Space(검색 칸에 초점), `OpenOutputLogDrawer` Alt+~. 단추는 `StatusBar.StatusBarButton`(NoBorder, 여백 2)과 아이콘·글자로 이루어진다.
   - 에셋 찾아가기(`SyncBrowserToAssets`)는 기본 Content Browser가 없으면 Content Drawer를 연다.
2. **STD158 — 서랍 부품은 ToolElements 범용이고, 셸이 등록한다.**
   - `ToolElements/Drawers/DrawerOverlay`(UE `SDrawerOverlay`): 몸체 하나를 가진 전체 덮개다. 자신은 `SelfHitTestInvisible`라 몸체 밖 입력은 아래로 지나간다. clip 영역은 몸체 사각형(그림자 여백은 왼쪽·위·오른쪽만)이다. 몸체는 목표 높이로 배치하고 아래로 (목표 − 지금) 만큼 밀어 미끄럼을 만든다. 위 가장자리 띠(`DrawerStyle::resizeHandle`)를 끌어 높이를 바꾸고 커서는 `ResizeVertical`이다. Esc(자식이 처리하지 않은 것)는 닫기 요청이다. 바탕·그림자·둥근 모서리는 `DrawerStyle`이다.
   - `ToolElements/Drawers/DrawerBar`(UE `SWidgetDrawer`): 단추 줄 요소다. `Register(DrawerDesc)`(id·단추 글 `Text`·툴팁·아이콘·내용 함수·열림/닫힘 알림)·`Unregister`·`Open`·`Toggle`·`Dismiss`(애니메이션)·`CloseImmediately`·`IsOpen`·`OpenedId`·`ReleaseContents`를 갖는다. 덮개를 붙일 층(`Attach(host Overlay, layer)`)은 셸이 준다.
   - 셸은 독 영역과 서랍 층을 한 Overlay에 겹쳐 세로 묶음의 위 칸(Fill)에 둔다. 서랍 아래 끝은 상태 표시줄 위 끝이 된다(UE 아래 여백 = 상태 표시줄 높이와 같은 결과). 위 여백은 `DrawerStyle::farInset` 20, 옆 여백 10이다.
3. **STD159 — 닫힘 규칙**(UE 초점 규칙을 누름으로 옮긴다):
   - 서랍이 열린 동안 그 창 Application에 입력 전처리기를 건다(닫히면 뗀다). 누름(Down)이 몸체와 단추 줄 밖이면 닫기를 시작한다. 누름은 소비하지 않아 원래 대상도 받는다(UE와 같다).
   - 메뉴가 열려 있으면(`Application::HasOpenPopups`) 무시한다. 그 누름은 메뉴를 닫거나 메뉴 항목을 고른다(서랍 안 문맥 메뉴 — UE 메뉴 경로 예외).
   - 모달 대화상자·다른 창은 다른 Application이라 영향이 없다. 창 비활성화도 닫지 않는다(UE `WindowActivate` 예외와 같다).
   - 같은 단추·명령은 다시 누르면 닫고, 다른 서랍을 열면 앞 서랍을 닫는다(한 번에 하나).
   - Esc는 닫는다(UE에는 없다 — 키보드로 닫을 길, 서랍 안 편집 칸이 먼저 Esc를 쓴다).
   - 열면 몸체 안 첫 초점 가능 요소에 초점을 준다(`DrawerDesc::focus`가 있으면 그 요소 — Content Drawer는 검색 칸, UE와 같다).
4. **STD160 — 높이·애니메이션**: 처음 비율은 덮개 높이의 `DrawerStyle::initialFraction` 0.33, 최대 0.9, 최소 `minExtent` 120이다(높이 이름은 옆 서랍과 함께 쓰도록 길이로 바꿨다 — 44.4.4절). 끌어 바꾼 비율은 서랍마다 `DrawerBar`가 실행 동안 기억한다(`SetOnHeightChanged`로 알린다). 사용자 설정에 저장하는 일은 후속이다(UE `DrawerSizes`). 애니메이션은 0.15초 QuadOut 프레임 타이머라 주입 시계로 시험이 결정적이다. 트리 밖이면 끝값으로 바로 간다(`RolloutBox`와 같다).
5. **STD161 — 서랍 내용은 패널 내용 함수로 만든 서랍 전용 인스턴스다.**
   - `PanelRegistry::MakeContent(id, allocator, host, panel)`가 탭 없이 내용만 만든다. 독 탭과 별개 인스턴스다(UE 서랍 전용 Content Browser와 같다). 탭 기록(`Content`)은 바꾸지 않는다. 처음 열 때 만들어 셸 끝(`DrawerBar::ReleaseContents` — 독 영역 내용과 같은 때, 모듈 내리기 전)까지 다시 쓴다.
   - 내용 문맥 `PanelContext`는 그 내용을 앞에 내는 자리 `host`(`PanelHost::Reveal(panel)`)와 `panel` id를 갖는다. 독 탭은 등록부와 패널 id(`PanelRegistry`가 `PanelHost`다 — `Reveal` = `Open`)이고, 서랍 내용은 셸 서랍 자리(`Reveal` = 그 서랍 열기)와 서랍 id다.
   - 서랍 몸체 위쪽 머리 줄 오른쪽에 "Dock in Layout" 단추를 둔다(개정: 44.4.5절 — 머리 줄 없이 내용 도구 줄 오른쪽 끝의 아이콘 단추다). 누르면 `PanelRegistry::Open(id)` 뒤 서랍을 닫는다. 설정 복사(UE Content Browser)는 하지 않는다(한계).
   - Output Log 내용의 `ShellOutputLog::view`는 독 탭 것만 기억한다(서랍 인스턴스는 `MakeContent`가 기억하지 않는다 — self-test는 탭을 본다).
6. **STD162 — 에셋 브라우저 연결은 보기 여럿을 받는다**(UE `ContentBrowserSingleton` 주 브라우저 — 가장 최근에 쓴 브라우저):
   - `ShellAssetBrowsing::AddProvider(provider, host, panel)`는 보기를 주 provider로 건다(host·panel은 그 보기의 `PanelContext` 자리, host가 있는데 panel이 비면 `InvalidArgument`). 이미 걸린 보기는 자리를 바꾸고 주 provider로 올린다. 옛 `SetProvider`·`SetPanelOpener`는 없앤다.
   - `NoteActive(provider)`는 사람이 그 보기를 누를 때(`AssetBrowserView::OnPreviewPointerDown`) 주 provider로 올린다. `RemoveProvider`는 떼고 그다음 최근 것이 주 provider가 된다. `Primary()`·`ProviderCount()`로 본다.
   - `SelectedAssets`는 주 provider를 읽는다(가려진 서랍 보기여도 — UE도 주 브라우저 선택을 읽는다). 걸린 것이 없으면 비었다.
   - `ShowAsset`: 걸린 것이 없으면 `SetFallbackRevealer`(셸 — Content Drawer 열기, 열며 만든 보기가 걸린다)를 부른다. 주 provider 자리를 `host->Reveal(panel)`로 앞에 낸 뒤(실패는 Warning) 다시 읽은 주 provider에 넘긴다. 그래도 없으면 `NotReady`다. 보임 여부(`IsShown`)는 따로 두지 않는다 — 앞에 내기가 보이게 한다.
7. **STD163 — 셸 연결**:
   - 상태 표시줄 왼쪽(Ready 글 앞, 간격 8)에 `DrawerBar`를 둔다. Content Drawer(아이콘 `Common/BrowseContent`, 내용 Asset Browser 패널, 초점 검색 칸)와 Output Log(아이콘 `Common/OutputLog` 새로 그림, 내용 Output Log 패널)를 순서대로 둔다. 단추 순서는 `DrawerDesc::order`(`PanelDrawerOrderContent` 0·`PanelDrawerOrderOutputLog` 10 — 등록 시점과 무관)다.
   - 확장 서랍: `PanelExtension::drawer`(`PanelDrawer` — id·단추 글·툴팁·아이콘·초점 선택·order·`revealsAssets`)를 채우면 `ShellExtensions::Attach(panels, drawers)`가 서랍 자리(`PanelDrawerHost` — 셸 `ShellDrawers`)에 단다. 토큰을 놓거나 `Detach`하면 패널보다 먼저 서랍을 뗀다(서랍 내용 = 모듈 코드를 먼저 놓는다). 서랍 자리가 거절하면 Error이고 패널은 남는다. Asset Browser 확장은 `openOnRegister = false`와 Content Drawer 서랍을 등록한다(확장이 없으면 서랍도 없다).
   - `ShellDrawers`(셸 — `PanelHost`이자 `PanelDrawerHost`): 서랍 내용은(도킹 단추는 `PanelContext::barEnd`로 내용 도구 줄에 — 44.4.5절) `PanelRegistry::MakeContent(panel, allocator, this, 서랍 id)`다. `revealsAssets` 서랍(하나)은 `ShellAssetBrowsing::SetFallbackRevealer`를 건다. 소멸자가 서랍을 모두 떼고 대체 보이기·창 명령을 뗀다.
   - `SearchBox`는 받은 초점을 안쪽 상자로 넘긴다(`FocusDelegate` — UE `SSearchBox`, Content Drawer 검색 칸 초점에 필요).
   - 명령(`Strata.MainFrame`): `MainFrameContentDrawerCommand` "Open Content Drawer" Ctrl+Space, `MainFrameOutputLogDrawerCommand` "Open Output Log Drawer" Alt+~(Grave). 둘 다 토글이다. 주 창 명령 목록에 묶는다.
   - 기본 배치 판 7: 아래 묶음을 없앤다(Output Log·Asset Browser 기본 닫힘 — UE와 같다). 가운데 뷰포트와 오른쪽 기둥만 남는다. Window 메뉴로 열면 뷰포트 아래 닫힌 자리에 열린다(개정 8 — 20.12절 STD168).
   - 문구: Content Drawer 단추는 Asset Browser 모듈 키 `AssetBrowser.Drawer.Name`("Content Drawer")·`AssetBrowser.Drawer.ToolTip`("Opens a temporary Asset Browser above the status bar. It closes when you click elsewhere."), 셸 `Shell.Drawer.OutputLog`("Output Log"), `Shell.Drawer.OutputLogToolTip`("Opens the Output Log above the status bar. It closes when you click elsewhere."), `Shell.Drawer.DockInLayout`("Dock in Layout"), `Shell.Drawer.DockInLayoutToolTip`("Opens this panel in the layout. The drawer stays available."), 명령 이름·툴팁 `Shell.Commands.ContentDrawer`·`Shell.Commands.OutputLogDrawer`.
8. **시험**:
   - EngineTests `ToolElements_Drawer*`(주입 시계): 열기 애니메이션 끝 높이 = 0.33 × 덮개, 바깥 누름 닫기·몸체 안 누름 유지·단추 줄 누름 유지·메뉴 열림 중 유지, 다른 서랍 열기가 앞 서랍을 닫음, Esc 닫기, 위 가장자리 끌기 최소·최대 자르기, 트리 밖 Open은 끝값, 내용 함수 실패는 그 오류와 열리지 않음, 내용 재사용(두 번째 Open이 내용 함수를 부르지 않음), Unregister가 열린 서랍을 닫음.
   - EditorTests `ShellAssetBrowsing_*`: 보기 둘 — 최근에 건 것·누른 것이 주 provider, 떼면 그다음 최근 것, 보이기는 주 자리 앞에 내기 뒤 넘김(실패도 계속, host 없으면 건너뜀), 걸린 것 없음 → 대체 보이기 호출. `ShellExtensions_PanelContextCarriesHost`: 탭 문맥 host·panel, `MakeContent`가 탭 기록을 바꾸지 않음, `Reveal` = `Open`.
   - EngineTests `ToolElements_DrawerButtonsFollowOrder`(order 순 단추·빼기 뒤 간격), `ToolElements_DrawerFinishAnimationsReachesEnd`, `UiFramework_SearchBox*`(상자 초점 위임). EditorTests `ShellExtensions_DrawersFollowExtensions`(Attach가 달고·토큰·Detach가 뗌·거절은 패널만 남음·단추 글 없는 서랍 InvalidArgument).
   - self-test(`CheckDrawers`): 기본 배치에 Output Log·Asset Browser 탭이 없다. 단추가 Content Drawer·Output Log 순. Ctrl+Space → 끝 높이(독 영역 칸 × 0.33)·상태 표시줄 위·서랍 전용 Asset Browser·검색 칸 초점·캡처 `ContentDrawer.ppm` 직접 확인 → 독 영역 누름 닫힘. Alt+~ → 캡처 `OutputLogDrawer.ppm` → Dock in Layout이 탭을 열고 서랍을 닫음 → Reset Layout. 애니메이션은 `DrawerBar::FinishAnimations`로 끝낸다(시간을 기다리지 않는다).
9. **단계**:

| 단계 | 내용 | 확인 |
|---|---|---|
| L2a | 완료 — ToolElements `DrawerOverlay`·`DrawerBar`·`DrawerStyle`·`DrawerDesc` | EngineTests `ToolElements_Drawer*` 5개 |
| L2b | 완료 — `PanelHost`·`PanelContext::host·panel`·`PanelRegistry::Reveal·MakeContent`, `ShellAssetBrowsing` 보기 여럿(`AddProvider`·`NoteActive`·`SetFallbackRevealer`), Asset Browser 연결 | EditorTests `ShellAssetBrowsing_*` 3개·`ShellExtensions_*`·Inspector·Asset Browser 시험 |
| L2c | 완료 — 셸 서랍(`ShellDrawers`·`PanelDrawer`, 상태 표시줄 `DrawerBar`, Dock in Layout, 명령 둘, 아이콘 `OutputLog.svg`), 기본 배치 판 7, UiToolkit 15장 G7 고침 | self-test `CheckDrawers` 캡처 둘 직접 확인 |

10. **한계·후속**: 서랍 높이 저장(UE `DrawerSizes`)이 없다. 열린 서랍의 단추를 강조하지 않는다(UE는 열린 서랍 단추가 눌린 모양 — 후속). Dock in Layout은 서랍 보기 상태(폴더·검색)를 탭으로 복사하지 않는다. 에셋 편집기 창은 상태 표시줄과 서랍 줄이 있다(창마다 자기 서랍 — MaterialEditor 5.7절, ME1b2 상태 표시줄·ME1b3 서랍). 띄운 패널 창(띄운 탭)은 지금처럼 없다(UE는 주요 탭마다 상태 표시줄이 있다 — 후속). 서랍 단추에 단축키 글자를 붙이지 않는다(툴팁에 단축키 없음 — 명령 표시 공용 도우미가 생기면 더한다).

### 20.11 주 툴바(L3, 개정 7)

1. **확인한 사실**(UE 5.8):
   - 툴바는 탭이 아니라 독 영역 위 고정 줄이다(`SLevelEditor` 1832–1857행 — 세로 묶음 [툴바 AutoHeight·아래 여백 2, 보조 모드 툴바, 내용 Fill·여백 (4, 2, 4, 2)]). 줄 안은 가로 묶음 여럿이다(`MakeLevelEditorToolBar` 1640–1690행 — 모드·에셋·재생 툴바 Auto, 사용자 툴바 Fill, 설정 툴바 Auto·오른쪽 여백 7). 바탕은 `SlimToolBar` 바탕이다.
   - 툴바 하나하나가 `UToolMenus` 등록 메뉴다(`SlimHorizontalToolBar`, 스타일 `AssetEditorToolbar`). 모듈이 그 이름에 항목을 더한다.
   - `ModesToolBar` "File" 묶음: Save(현재 레벨 저장, 아이콘 `AssetEditor.SaveAsset`), Browse Level(Content Browser에서 레벨 찾기). 둘 다 아이콘만 보인다. 그 뒤 모드 콤보("Selection Mode")가 온다.
   - `AssetsToolBar` "Content": Add 콤보(배치 목록)·Blueprints·Cinematics 콤보.
   - `PlayToolBar` "Play": `FPlayWorldCommands::BuildToolbar`(Play·Resume·Pause·SingleFrameAdvance·Stop·Late Join·Simulate·Possess/Eject·재생 옵션 콤보 — 대부분 재생 중에만 보인다).
   - `SettingsToolbar` "ProjectSettings": Settings 콤보("Settings", 툴팁 "Project and Editor settings", 아이콘 `LevelEditor.GameSettings`, 글자 보임). 메뉴 `LevelToolbarQuickSettings` 첫 묶음 "Game Specific Settings"에 World Settings·Project Settings...가 있다.
2. **STD164 — 주 툴바는 등록부 메뉴 둘로 채운 고정 줄이다.**
   - 메뉴 `Shell.MainToolBar`(`MenuKind::ToolBar`, 왼쪽 — UE 모드·에셋·재생 툴바를 한 메뉴의 묶음으로)와 `Shell.MainToolBar.Settings`(`MenuKind::ToolBar`, 오른쪽 — UE `SettingsToolbar`)다. 이름은 `ShellMenuNames.h`에 둔다. 기능 모듈은 이 이름에 묶음·항목을 더한다(25장 등록부 규칙 그대로).
   - 셸 묶음(왼쪽부터): `ShellToolBarFileSection` "File", `ShellToolBarContentSection` "Content", `ShellToolBarPlaySection` "Play". 오른쪽 메뉴는 `ShellToolBarSettingsSection` "ProjectSettings"다. 빈 묶음은 그려지지 않는다(FillToolBar 규칙).
   - 줄 모양: `HorizontalStack` [왼쪽 툴바 Fill(넘치면 넘침 메뉴), 오른쪽 툴바 Auto]. 둘 다 `ToolBarKind::Slim`이다. 왼쪽은 글자를 숨기고(UE File·Play 단추는 아이콘만) 오른쪽은 글자를 보인다(UE Settings 콤보). 두 툴바 사이 빈 칸이 UE 사용자 툴바 자리다.
   - 셸 내용 세로 묶음은 [주 툴바 줄 Auto, 독 영역 칸 Fill, 상태 표시줄 Auto]다. 툴바 줄 자리(`ShellContent::toolBar` — Overlay)는 내용을 만들 때 생기고, 툴바는 주 창을 조립한 뒤 `ShellToolBar::Build(app)`가 넣는다.
3. **STD165 — `ShellToolBar`(셸)가 등록·짓기·다시 짓기를 맡는다**(`ShellMenuBar`와 같은 꼴):
   - `Register()`: 소유자 토큰("EditorFramework.ToolBar")으로 메뉴 둘·셸 항목을 등록한다. 두 번 부르면 `AlreadyExists`다.
   - `Build(app)`: 두 툴바를 지어 자리에 넣고 등록부 관찰을 시작한다. 등록부가 바뀌면(`OnMenusChanged`) 다음 프레임에 둘 다 다시 짓는다(툴바는 지을 때 한 번 채운다 — 메뉴처럼 열 때 채우지 않는다). 다시 짓기가 실패하면 Error 뒤 앞 툴바를 둔다.
   - 명령 항목은 주 창 `Strata.MainFrame` 명령 목록으로 찾는다(`ToolBarBuilder`가 목록을 공유 소유 — `ShellLevels::MainFrameCommandList()`가 `SharedPtr`를 준다).
4. **STD166 — 셸 항목**:
   - File: `MainFrameSaveLevelCommand` 명령 항목(아이콘 `Common/Save` — 글·툴팁·켜짐은 명령, 레벨이 없으면 꺼짐). Browse Level 동작(아이콘 `Common/BrowseContent`, `Shell.ToolBar.BrowseLevel` "Browse Level"·`Shell.ToolBar.BrowseLevelToolTip` "Shows the open level in the Asset Browser." — `ShellAssetBrowsing::ShowAsset(레벨 id)`, 레벨이 없으면 꺼짐, 실패는 Warning).
   - Play: Tryout Play·Resume·Pause·Skip·Stop 명령 항목(아이콘 `Common/Play`·`Common/Play`·`Common/Pause`·`Common/Skip`·`Common/Stop`, 글·툴팁·켜짐·보임·단축키는 `Strata.PlayWorld` 명령 — 35.13절 5·35.14절 4, ST10b3·ST10c). 세션이 없으면 Play·Skip·Stop, 돌면 Pause·Skip·Stop, pause면 Resume·Skip·Stop이 보인다(UE). 처음에는 꺼진 Play 자리 항목이었다.
   - Settings(오른쪽): 콤보 `Shell.ToolBar.Settings` "Settings"·`Shell.ToolBar.SettingsToolTip` "Project and Editor settings"(아이콘 `Common/Settings`) → 하위 메뉴 `Shell.MainToolBar.Settings.Menu`. 셸은 묶음 `ShellToolBarSettingsMenuSection` "ProjectSettingsSection"을 등록하고, Settings Editor 모듈이 Edit › Configuration과 같은 두 항목(Project Settings·Editor Preferences)을 여기에도 더한다(UE Quick Settings).
   - Content(Add 콤보 — 배치 목록)는 레벨 뷰포트·배치(ST9b) 때 더한다. 모드 콤보는 51장 51.6절이다.
5. **시험**:
   - self-test `CheckToolBar`: 툴바 줄이 독 영역 위·주 메뉴 아래에 있다. 왼쪽 툴바 블록이 Save·Browse Level·Play 순(구분선 포함)이고 Play가 꺼졌다. 레벨이 열린 동안 Save·Browse가 켜졌다. 오른쪽 툴바에 Settings 콤보가 있고 그 하위 메뉴 채우기(`MenuRegistry::Outline`)에 Settings Editor 항목이 있다. 시험 소유자가 `Shell.MainToolBar` File 묶음에 동작 항목을 더하면 다음 프레임 툴바 블록이 늘고, 토큰을 놓으면 줄어든다. 툴바 픽셀이 그려졌다(`ShellPixelChecks`). 캡처 `ToolBar.ppm`(주 창 전체)을 직접 본다.
6. **단계**:

| 단계 | 내용 | 확인 |
|---|---|---|
| L3 | 완료 — `ShellToolBar`, 메뉴 이름·묶음, 아이콘 키 `icons::Save`·`Play`·`Settings`(SVG는 있음), `ShellContent::toolBar`, Settings Editor 항목, `ShellLevels::MainFrameCommandList` | self-test `CheckToolBar`·캡처 직접 확인, Settings Editor self-test |

7. **한계·후속**: Add 콤보는 ST9b 뒤이고 모드 콤보는 51장(TNR11)이다. 툴바 항목마다 글자 보이기를 정하지 못한다(빌더 단위 — UE `StyleNameOverride`). 등록부가 바뀔 때마다 두 툴바를 다시 지어 열린 콤보 메뉴가 닫힌다(드묾 — 메뉴 막대와 같은 규칙).

### 20.12 패널 여는 자리(L4, 개정 8)

사용자 지적(2026-12-12 — "Preference같은 경우 바로 도킹이 되는게 아니라 별도의 창으로 나오는 형태여야함 … 구성을 언리얼에 맞추라고 했는데"): 닫힌 패널을 열면 독 영역 첫 묶음(뷰포트 자리)에 붙던 규칙이 UE와 다르다. 열 자리는 UE 규칙을 그대로 따른다.

1. **확인한 사실**(UE 5.8):
   - `FTabManager::InvokeTab_Internal`(`Runtime/Slate/Private/Framework/Docking/TabManager.cpp` 1705–1880행) 순서: (1) 살아 있는 탭이면 그 탭을 앞으로(그 창도 앞으로). (2) 배치에 그 탭의 닫힌 자리(`ETabState::ClosedTab` — 기본 배치 선언이거나 사용자가 닫은 자리)가 있으면 그 자리에 되살린다. (3) 없으면 새 떠 있는 창(`GetAreaForTabId` → `NewArea(GetDefaultTabWindowSize(TabId))`)이다.
   - 새 창 크기는 탭별 등록 크기(`RegisterDefaultTabWindowSize`)이고 없으면 `FallbackWindowSize` 1000×600(27행)이다. Reference Viewer·Widget Reflector는 등록 크기가 없어 1000×600이다. Editor Preferences·Project Settings는 주 배치에 닫힌 자리가 있어(`MainFrameModule.cpp` "settings window") 그 창 크기인 작업 영역의 65%로 뜬다. 창은 선호 작업 영역 가운데(`EAutoCenter::PreferredWorkArea`, 2186행)에 뜬다. Nomad 탭 창은 루트 창의 native child다(1826–1838행 — 루트 창 위에 있고 작업 표시줄 단추가 없다).
   - 기본 배치(`SLevelEditor.cpp` 1715–1785행): 뷰포트 아래 묶음(몫 0.4 — 위 0.75와 나누면 0.35)에 Content Browser 1·Sequencer·Output Log가 닫힌 자리로, 왼쪽에 Place Actors가 닫힌 자리로, 오른쪽 기둥에 Layers(Outliner 묶음)·World Settings(Details 묶음)가 닫힌 자리로 있다. Details 2–4·Settings·Reference Viewer 등은 배치에 없다 → 새 창.
2. **STD167 — 패널 열기는 UE 세 단계다**(`PanelRegistry::Open`):
   - (1) 주 독 영역에 열려 있으면 그 탭을 앞으로. 떠 있는 창에 열려 있으면 그 탭을 앞으로 하고 그 창을 앞으로(`PanelWindowHost::RevealInWindow`).
   - (2) 주 독 영역에 그 패널의 닫힌 자리가 있고 되살릴 수 있으면(`DockManager::CanRestoreTab`) 그 자리에 연다.
   - (3) 아니면 새 떠 있는 창에 연다(`PanelWindowHost::OpenInNewWindow(id, PanelDesc::windowSize)`). 크기는 `PanelDesc::windowSize`(기본 `PanelDefaultWindowSize` 1000×600 — UE `FallbackWindowSize`, 논리 크기, 독 영역 내용 크기. 설정 패널 둘은 `PanelEditorWindowSize` — 작업 영역의 65%)다. 창은 주 창이 놓인 모니터 작업 영역 가운데에 뜨고 주 창이 OS owner다(UE native child).
   - 창 자리(`SetWindowHost`)가 없는 등록부(시험·UiDemo)는 (3) 대신 예전처럼 독 영역 첫 묶음에 연다.
   - `IsOpen`은 떠 있는 창에 열린 패널도 참이다(Window 메뉴 체크). `Unregister`·`CloseOwner`는 떠 있는 창의 패널도 닫는다(`PanelWindowHost::CloseInWindow` — 창이 비면 닫힌다).
3. **STD168 — 닫힌 자리**(UE `ClosedTab`, UiToolkit 33.19절):
   - 탭을 닫으면 그 묶음이 비어도 독 트리에 남아 자리를 지킨다(UE와 같다 — UiToolkit 33.19절 1 개정 18). 다시 열면 원래 자리와 몫으로 돌아온다.
   - 기본 배치의 닫힌 자리는 등록 때 선언한다(`PanelRegistry::SetClosedPlace` → `DockManager::SetClosedPlace`): Output Log(셸)·Asset Browser(확장)는 `LevelViewport` 아래(Bottom, 몫 `ShellBottomPanelShare` 0.35)다. 같은 자리를 선언한 탭 중 하나가 열려 있으면 그 탭 묶음에 함께 든다(UE 한 묶음).
   - 확장 등록(`PanelExtension`)은 `openOnRegister = false`이고 `placement.relativeTo`가 있으면 그것을 닫힌 자리로 선언한다(UE 배치의 `ClosedTab`). `placement.edge`면 그 가장자리를 닫힌 자리로 선언한다(개정 15 — `SetClosedEdge`, UiToolkit 33.19절 1 개정 29). 개정 14까지는 가장자리를 알림 없이 버려서, 오른쪽에 붙어야 할 AI Agent 패널이 새 창으로 열렸다. 선언하지 못한 자리(독 영역의 오류, 기준 없이 `side`만 적은 배치)는 Warning 로그로 알리고 새 창에 연다. 배치에 없는 탭은 placement를 비운다 → 새 창. Inspector 2–4는 placement를 뺀다(UE Details 2–4).
   - 셸 패널 ID는 공개 헤더 `EditorFramework/Shell/ShellPanelIds.h`(`ShellViewportPanelId` "LevelViewport"·`ShellOutputLogPanelId` "OutputLog"·`ShellBottomPanelShare`)에 둔다(Asset Browser 모듈이 자리를 가리킨다).
   - 닫힌 자리는 배치 파일에 저장한다(개정 12 — UE와 같다). 다음 실행에서도 닫은 자리에 열린다. 배치 파일에 없는 패널은 선언한 기본 자리다.
4. **STD169 — 떠 있는 창과 끝내기**:
   - 떠 있는 창이 닫히면(사용자 X, 마지막 탭 닫기) 탭은 닫힌 채 주 독 영역 등록으로 돌아간다(지금과 같다). 옮겨 간 탭은 주 독 영역의 닫힌 자리를 잊는다. 다시 열면 그 창이 있던 자리에 창을 되살린다(개정 13, UE와 같다).
   - `Run`이 끝날 때 떠 있는 창의 탭도 닫힌 채 돌아간다(전에는 열린 채 주 영역 첫 묶음에 붙어 그 배치가 저장되었다 — 다음 실행에 Preferences가 뷰포트에 붙는 원인). 종료 저장 배치에는 주 창에 붙은 패널과 떠 있던 창이 따로 든다(개정 13). 다음 실행에서 떠 있던 창은 주 창이 보인 뒤 열린다.
5. **셸 연결**: `ShellPanelWindows`(EditorFramework 비공개 — `PanelWindowHost`)가 `DockWindowController`(`OpenTabInNewWindow`·`RevealTab`·`CloseTab`·`IsTabOpen` — UiToolkit 33.19절)와 주 창으로 창 일을 한다. `RegisterShellPanels` 뒤 `panels.SetWindowHost`로 단다(확장 등록 전). Settings(Project Settings·Editor Preferences)·Tool Parts·Keyboard Shortcuts·Element Tree·Inspector 2–4·Reference Viewer는 새 창으로 열린다.
6. **시험**:
   - EngineTests `ToolElements_DockClosedPlace*`: 묶음에 남은 탭 옆 되살림, 빈 묶음 → 원래 자리(닫고 여는 순서와 상관없이), 선언 자리(SetClosedPlace 오류 — 모르는 id NotFound, 빈·자기 relativeTo·몫 범위 InvalidArgument), 같은 자리 탭 묶음에 합류, `CanRestoreTab` 거짓이면 OpenTab은 첫 묶음, TransferTabTo가 자리를 지움.
   - EditorTests `PanelRegistry_Open*`(가짜 창 자리): 열린 탭 앞으로, 창에 열린 탭은 RevealInWindow, 닫힌 자리 되살림, 자리 없음 → OpenInNewWindow(windowSize 전달), 창 자리 없음 → 첫 묶음, IsOpen이 창 자리를 봄, Unregister·CloseOwner가 CloseInWindow를 부름. `ShellExtensions_*`: openOnRegister 거짓 + placement → 닫힌 자리 선언.
   - self-test `CheckPanelPlaces`: Output Log는 뷰포트 아래(내용 위 끝 ≥ 뷰포트 아래 끝)에 열린다. Keyboard Shortcuts는 새 창(주 독 영역에 없고 창 수 +1, 독 영역 내용 1000×600 논리 ±2)에 열리고 캡처 `PanelWindow.ppm`을 직접 본다. 다시 열기는 창을 더 만들지 않는다. 닫으면 다음 프레임에 창이 닫힌다. 확장 검사(`ShellExtensions::CheckSubject`)·Keyboard Shortcuts·Element Tree 캡처는 패널이 든 창을 찍는다(Editor Preferences·Project Settings 캡처가 새 창 — 직접 확인).
7. **단계**:

| 단계 | 내용 | 확인 |
|---|---|---|
| L4 | 완료 — `DockManager` 닫힌 자리, `DockWindowController` 창 열기·앞으로·닫기, `PanelWindowHost`·`PanelDesc::windowSize`·`SetClosedPlace`, `ShellPanelWindows`, `ShellPanelIds.h`, 확장 닫힌 자리 선언, Inspector 2–4 placement 빼기, Run 끝 탭 닫힘, `PanelRegistry::Close`, 배치 판 8 | EngineTests `ToolElements_DockClosedPlace*` 4개, EditorTests `ShellExtensions_PanelOpenFollowsTheUnrealOrder`, self-test 캡처 직접 확인 |

8. **떠 있는 창의 자리**(개정 13): 셸 배치 파일이 떠 있는 창도 싣는다. 규칙은 UiToolkit 33.25절이다. Save Layout은 지금 떠 있는 창까지 저장하고, Reset Layout은 떠 있는 창을 거둔다. 한 번도 띄운 적 없는 패널은 기본 크기로 가운데에 열린다.

### 20.13 옆 칸(개정 16)

AI 대화처럼 작업을 보면서 계속 쓰는 패널은 탭으로 두면 다른 패널을 가리거나 배치를 흩뜨린다. 그런 패널은 창 오른쪽의 옆 칸에 연다. 옆 칸은 독 영역 옆에 나란히 서므로 뷰포트를 덮지 않는다(20.10절의 서랍은 독 영역 위에 겹치고 바깥을 누르면 닫힌다).

1. **자리**: 옆 칸은 독 영역 칸의 오른쪽에서 툴바 줄 아래부터 상태 표시줄 위까지다. 주 창의 레벨 탭과 에셋 편집기 창마다 하나씩 있다. 띄운 패널 창에는 없다. 보이는 칸은 한 번에 하나이고, 그 칸에 드는 패널도 하나다.
2. **`SideDrawerArea`**(ToolElements/Drawers): 내용과 칸을 나누는 요소다.
   - 폭은 픽셀이다. 창 크기를 바꾸면 내용의 폭만 바뀐다. 칸의 왼쪽 끝을 끌어 폭을 바꾸고, 놓을 때 알린다.
   - 폭은 패널이 정한 최소 폭(기본 320) 이상이고, 내용에 240을 남긴다. 창이 좁아 둘 다 지킬 수 없으면 최소 폭이 먼저다. 창 때문에 줄어든 폭은 저장하지 않는다.
   - 닫힌 칸은 자리도 요소도 없다. 머리 줄(`SetSide`의 `head`)은 칸 위에 제 높이로 놓는다.
3. **패널 선언**: `PanelDesc::side`(`PanelSidePlace` — `width`가 0보다 크면 옆 칸에 여는 패널, `minWidth`)다. 옆 칸이 없는 등록부(시험·UiDemo)에서는 다른 패널과 같다.
4. **여는 순서**(20.12절 STD167에 한 단계를 더한다): 열린 탭 → 떠 있는 창의 탭 → **옆 칸**(사용자가 탭으로 바꾸지 않은 패널) → 닫힌 자리 → 새 창.
   - 창은 지금 활성인 창이다. 활성 창에 옆 칸이 없으면 마지막에 옆 칸을 연 창, 그것도 없으면 주 창이다.
   - 이미 다른 창에 열려 있으면 그 내용을 지금 창으로 옮긴다. 다시 만들지 않으므로 치던 글과 스크롤이 남는다.
   - 열면 내용에 초점을 준다(내용의 `FocusDelegate`). 닫을 때 초점이 칸 안에 있었으면 열기 전 요소로 돌린다.
   - `IsOpen`·`Close`·`Unregister`·`CloseOwner`는 옆 칸도 본다. Window 메뉴의 체크와 열기가 그대로 맞는다.
5. **머리 줄과 탭 오가기**: 옆 칸의 맨 위에는 높이 26의 머리 줄이 있다(UE 5.9 Assistant 창과 같다). 왼쪽에 패널의 그림(`PanelDesc::icon`), 가운데에 이름, 오른쪽 끝에 Dock as Tab과 Close다. 탭이 되면 머리 줄은 없고(탭이 이름을 보인다) Move to Side Panel 단추를 패널 내용의 도구 줄 끝에 둔다(`PanelContext::barEnd` — 20.10절의 서랍과 같다). 내용이 받지 않으면 내용 위에 한 줄을 둔다. 이 줄의 보이기는 단추의 보이기를 읽지 않고 패널이 옆 칸에 있는지로 정한다. 부모의 묶음은 자식보다 먼저 평가되고 접힌 부모의 자식은 평가되지 않아, 단추의 값을 읽으면 한번 접힌 줄이 다시 나타나지 않는다. 옮길 때 내용은 그대로 옮긴다. 마지막에 고른 자리를 기억해, 닫았다 열어도 그 자리에 연다.
6. **창이 닫힐 때**: 옆 칸이 열린 에셋 편집기 창을 닫으면 내용은 주 창의 옆 칸으로 간다(대화가 끊기지 않게). 초점과 앞 창은 바꾸지 않는다.
7. **저장**: `SideDrawerSettings`(EditorBackend, 사용자 층 `Editor.SideDrawer`)의 `openPanel`·`width`·`tabPanels`다. 다음 실행에서 `openPanel`을 주 창에 다시 열되 초점은 주지 않는다. 등록되지 않은 id(꺼진 플러그인)는 건너뛰고 값을 남긴다. 셸이 끝나며 닫히는 것은 저장하지 않는다. 사람 없는 실행은 읽지도 쓰지도 않는다. Reset Layout은 옆 칸을 건드리지 않는다(독 배치가 아니다).
8. **명령**(`Strata.MainFrame`): `Toggle Side Panel` Alt+F1은 이 창의 옆 칸을 닫거나, 마지막에 쓴 옆 칸 패널을 이 창에 연다(없으면 처음 등록된 패널). 그 패널이 탭이면 탭을 앞으로 낸다. `Explain This` F1은 커서 밑 요소를 도움말 확장에 넘긴다(9). 명령은 창마다 단다.
9. **도움말 확장**(`ShellExtensions::RegisterElementHelp`): 확장은 `ElementHelpSubject`를 받는다. 이름(접근성 이름), 툴팁, 바깥으로 가며 모은 이름들(가까운 것부터 최대 여섯), 창 제목이다. 커서 밑에 아무것도 없으면 초점 요소를 쓴다. 확장이 없으면 명령은 꺼져 있다. 여럿이면 처음 등록한 것이 받는다.
10. **상태 표시줄 단추**: 새 틀은 없다. 확장이 `Shell.StatusBar.ToolBar` 메뉴에 항목을 더하고 `ShellExtensions::TogglePanel`을 부른다. 이 창의 옆 칸에 열려 있으면 닫고, 아니면 연다. 그 메뉴는 에셋 편집기 창에도 있다.
11. **셸 연결**: `ShellSideDrawer`(EditorFramework 비공개 — `PanelSideHost`)가 창 목록과 열린 내용을 쥔다. `PanelRegistry::SetSideHost`로 단다. 확장을 끊기 전에 저장을 멈춘다.
12. **시험**: EngineTests `ToolElements_SideDrawer*`(나누기, 최소 폭, 좁은 창, 끌기와 알림, 닫은 뒤 전체 폭). EditorTests `PanelRegistry_Side*`(여는 순서, 창 옮기기, 탭과 오가며 같은 내용, 닫기·빼기, 창이 닫힐 때 주 창으로, 저장 값과 되살리기, 단추를 받지 않는 내용), `ShellExtensions_ElementHelp*`. self-test는 옆 칸을 열어 캡처하고 폭·옮기기를 본다.
