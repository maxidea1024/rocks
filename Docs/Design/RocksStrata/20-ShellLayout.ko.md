## 20. 배치 저장·복원과 패널 메뉴(ST5a 상세 설계)

ST5a(09장)의 기준이다. 셸(16장)의 주 독 영역 배치를 사용자 폴더에 저장하고 다음 실행에 되살리며, Window 메뉴가 패널 열림 상태와 배치 저장·되돌리기를 보인다. 상태: 개정 3(2026-12-12 — 모르는 탭은 빼고 복원). 개정 1(설계와 ST5a1 구현).

### 20.1 확인한 사실

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| 독 영역은 창 하나의 트리를 JSON으로 쓰고 읽는다. 문서에 `formatVersion`·`layoutVersion`이 있고, 읽기 실패는 기존 배치를 유지한다: 손상 `CorruptData`, 형식·배치 판 차이 `Unsupported`, 문서의 탭이 모두 모르는 ID `NotFound`(빈 창으로 굳지 않게 — UE 주 영역 규칙). 일부만 모르면 그 탭만 빼고 복원한다(개정 3 — UiToolkit 6.2절 DK1, Warning 하나). 문서에 없는 등록 탭은 성공 시 닫힌다 | `ToolElements/Docking/DockManager.h:120-131`, `DockLayout.cpp:21-110` | 저장 형식은 독 영역 것을 그대로 쓴다. 셸은 판 차이와 거부(손상·모두 모르는 패널)를 따로 다룬다 |
| 주 창은 `UiWindowSet::Step`의 닫기 경로를 거치지 않는다(`OnWindowClosing`은 주 창이 아닌 창만). `Run`이 끝나면 남은 떠 있는 창마다 `OnWindowClosing(closeRequested = false)`가 불리고 `DockWindowController`가 그 탭을 주 창 독 영역으로 되돌린다 | `UiWindowSet.cpp:848-850·987-1001`, `DockWindowController.cpp:372-384` | `Run` 뒤의 주 독 영역은 모든 패널을 가진다 — 종료 저장은 `Run` 뒤에 한다 |
| 떠 있는 창으로 옮긴 탭은 등록째 그 창 영역으로 간다 | `DockManager.h:101`, 16.3절 5 | 실행 중 저장(메뉴)은 떠 있는 창의 패널을 싣지 못한다(20.6절 한계) |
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
| STD35 | **저장 시점은 종료와 메뉴.** 셸 `Run`이 끝난 뒤(떠 있는 창의 탭이 주 창으로 돌아온 뒤) 저장하고, Window 메뉴 Save Layout이 바로 저장한다. 종료 저장 실패는 Error와 종료 코드 `LayoutSaveFailed`다 | UE처럼 바뀔 때마다 저장 — 독 영역 변경 알림이 먼저 필요하다(20.6절) | 확정(권장안) |
| STD36 | **사람 없는 실행은 사용자 파일을 쓰지 않는다.** self-test·snapshot은 저장 배치를 읽지도 쓰지도 않는다(결정적 — 설정 시스템 봉인 모드와 같은 뜻). self-test는 메모리 안 왕복으로 배치 경로를 검사한다(20.5절) | 시험 폴더를 따로 받는다 — 셸 명령줄이 늘고 파일 규칙은 EditorTests가 이미 본다 | 확정(권장안) |
| STD37 | **패널 메뉴는 Window 메뉴다.** 패널 목록(등록 순서 — 열려 있으면 체크 표시, 누르면 열고 앞으로), 구분선, Save Layout·Reset Layout. Reset Layout은 시작 때 떠 둔 기본 배치로 되돌린다. 이름 붙인 사용자 배치(UE Save Layout As·Load Layout)는 이름 입력 modal(ST5e) 뒤다 | 패널 목록에 토글(누르면 닫기) — UE Window 메뉴도 열기·앞으로만 한다 | 확정(권장안) |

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
4. Window 메뉴(STD37): 패널 항목은 `MenuCheckKind::Check`이고 `isChecked`가 `PanelRegistry::IsOpen`(주 독 영역에서 열림)이다. Save Layout은 `ShellLayout::Save`(꺼져 있거나 읽지 못한 파일로 막히면 비활성), Reset Layout은 `ShellLayout::Reset`(기본 배치 사본을 `RestoreLayout`). 실패는 Warning이다(메뉴 동작은 실행을 멈추지 않는다).
5. 셸 문자열(16.13절 표에 더함): `Menu.Window.SaveLayout`("Save Layout", 툴팁 "Saves the current panel layout"), `Menu.Window.ResetLayout`("Reset Layout", 툴팁 "Restores the default panel layout").

### 20.5 시험

- EditorTests `LayoutFile_*`(임시 폴더): 저장 → 새 독 영역에 복원(열린 패널·활성 탭 같음), 없는 파일 `Missing`, 판 차이 `VersionChanged`(배치 유지 — 다음 저장이 덮어씀), 손상 `Rejected` → 저장이 `.rejected.json`에 원본을 남김, 모르는 패널 `Rejected`, 저장 배치가 여는 패널의 생성 실패 `Rejected`(기본 배치 유지), 읽지 못한 파일(그 이름의 디렉터리) `Unreadable` → 저장 `Unsupported`·파일 그대로, 이름 규칙(빈 이름·`/`·`..`·65자 `InvalidArgument`), 빈 디렉터리 `InvalidArgument`.
- self-test(16.6절 검사에 더함): 기본 배치 사본이 있다, Tool Parts를 닫은 배치를 `SaveLayout`해 Reset Layout 뒤 둘 다 열리고, 그 사본을 `RestoreLayout`하면 Tool Parts가 닫히며, 다시 Reset하면 둘 다 열린다. Window 메뉴 체크 표시의 원천 `PanelRegistry::IsOpen`이 패널 닫기·열기를 따른다(메뉴 팝업은 열 때 만들어져 self-test가 항목을 직접 보지 않는다). 사용자 파일을 쓰지 않는다(`IsPersistent` 거짓).
- 읽지 못한 파일 시험은 같은 이름의 디렉터리로 만든다(Windows에서 `DependencyFailed`로 읽기 실패 — 오류 종류와 무관하게 `Unreadable`).

### 20.6 한계와 후속

- 떠 있는 창의 배치(창 위치·크기와 그 안 트리)와 주 창 위치·크기·최대화는 저장하지 않는다. 떠 있는 창의 패널은 종료 때 주 창으로 돌아온 자리로 저장된다. 창 소유·종류(SP-UI9)와 `PlatformWindow`의 복원 위치 조회가 생기면 더한다.
- 모르는 패널 ID는 그 탭만 빼고 복원한다(개정 3 — 독 영역 DK1: 빈 묶음·분할 정리, 빠진 활성 탭 대신 마지막 남은 탭, Warning 하나). 탭이 모두 모르는 것일 때만 배치를 거부한다. UE는 모르는 탭 자리를 보존해 모듈이 다시 켜지면 그 자리에 연다. Rocks는 빠진 탭이 배치 데이터에 남지 않아, 플러그인을 끈 채 저장하면 그 패널 자리가 다음 저장에서 사라진다. 자리 보존은 후속이다.
- 바뀔 때마다 저장(UE `RequestSavePersistentLayout`)은 독 영역 변경 알림이 생기면 더한다. 그 전에는 비정상 종료 때 그 실행의 배치 변경을 잃는다.
- 실행 중 Save Layout은 떠 있는 창의 패널을 싣지 못한다(등록이 그 창으로 옮겨 감 — 16.3절 5 한계, ST5c).
- 패널 등록 해제(ST7 모듈 언로드)가 생기면 Window 메뉴 팝업이 열린 동안에는 해제하지 않는다(메뉴 항목이 등록의 ID 문자열을 가리킨다).

### 20.7 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST5a1 | `LayoutFile`, `ShellLayout`, Window 메뉴 패널 체크·Save Layout·Reset Layout, 종료 저장, `PanelRegistry::IsOpen`, EditorFramework 의존 HostConfig | EditorTests `LayoutFile_*`, `RocksStrata --self-test` 배치 검사 |

### 20.8 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 4 | 2026-12-12 | UE 기본 배치(20.9절 STD157): 가운데 레벨 뷰포트 자리, 오른쪽 기둥 Outliner·Inspector(가장자리), 아래 Asset Browser·Output Log, Tool Parts 기본 닫힘, `DockAtEdge`, 판 6. 후속 L2 서랍·L3 툴바 |
| 3 | 2026-12-12 | 독 영역이 모르는 탭을 빼고 복원한다(UiToolkit 6.2절 DK1). 탭이 모두 모를 때만 `NotFound`로 거부한다. 모르는 패널로 배치 전체를 거부하던 설명을 고쳤다(30장 ST7c4에서 드러남) |
| 2 | 2026-12-08 | ST5a 리뷰 반영(권장 2·참고 2): 패널 생성 실패 등 그 밖의 복원 실패도 `Rejected`(저장 파일이 시작을 막지 않음), 읽지 못한 파일은 종료 저장을 건너뛰고 Save Layout을 끔(`IsSaveBlocked`·`CanSave`), 거부 원본은 하나만, `EnableFile` 두 번째 호출 거부 |
| 1 | 2026-12-08 | 설계(STD32–STD37)와 ST5a1 |

### 20.9 UE 기본 배치(개정 4)

사용자 요청(2026-12-12 — "기본 에디터 레이아웃은 언리얼 에디터와 맞춰"): 가운데를 개발용 Tool Parts가 차지하던 배치를 UE 레벨 편집기 기본 배치로 바꾼다.

1. **확인한 사실**(UE 5.8 `Source/Editor/LevelEditor/Private/SLevelEditor.cpp` 1702–1778행 `LevelEditor_Layout_v1.8`):
   - 맨 위 가로 분할: 왼쪽(몫 1) 세로 분할 | 오른쪽 기둥(몫 0.25, 세로 분할 — 창 높이 전체).
   - 왼쪽 세로 분할: 위(몫 0.75) = 세로 도구 막대(0.15, 탭 줄 숨김)·Place Actors(닫힘)·레벨 뷰포트(몫 1, 탭 줄 숨김 — 탭 이름 "Viewport 1", 1490행) | 아래(몫 0.4) = Content Browser 1·Sequencer·Output Log 묶음(모두 닫힘 — UE 5는 상태 표시줄 서랍 Content Drawer·Output Log로 연다).
   - 오른쪽 기둥: 위(몫 0.4) Outliner(열림)·Layers(닫힘) | 아래 Details(열림)·World Settings(닫힘).
2. **STD157 — 기본 배치는 UE `LevelEditor_Layout_v1.8`이다.**
   - 가운데: 레벨 뷰포트 자리 패널 `LevelViewport`("Viewport 1"). 장면 그리기(ST9b)가 오기 전에는 셸 안내 패널("The level viewport will appear here.")이다. ST9b의 `EditorViewport` 모듈이 같은 ID로 내용을 맡는다(셸 자리 패널은 그때 뺀다).
   - 오른쪽 기둥: Outliner를 독 영역 오른쪽 가장자리(몫 0.2 — UE 1 : 0.25)에, Inspector를 그 아래(몫 0.6 — UE Outliner 0.4)에 붙인다. 가장자리라 창 높이 전체다.
   - 아래: Asset Browser·Output Log 묶음을 뷰포트 아래(몫 0.3)에 둔다. UE는 이 묶음이 닫혀 있고 서랍으로 연다 — 서랍(L2)이 생기면 기본 닫힘으로 바꾼다. 그 전에는 열어 둔다(에셋을 열 길이 없어지지 않게).
   - Tool Parts는 기본 배치에서 닫는다(개발 도구 — Window 메뉴로 연다, UE Widget Reflector처럼).
   - 셸 배치 판 `ShellLayoutVersion` 6(옛 저장 배치는 기본 배치로 바뀐다 — STD32).
3. **가장자리 붙이기**: `DockManager::DockAtEdge(id, side, share)`(UiToolkit — 루트를 새 분할로 감싼다, Center는 InvalidArgument), `PanelRegistry::DockAtEdge`, `PanelPlacement::edge`(참이면 relativeTo 대신 독 영역 가장자리 side). 확장 등록 순서와 무관하게 오른쪽 기둥이 창 높이 전체다.
4. **후속**:
   - L2 상태 표시줄 서랍: Content Drawer(Asset Browser)·Output Log 단추와 아래에서 올라오는 서랍(UE `SStatusBar`·`FStatusBarDrawer`). 생기면 아래 묶음을 기본 닫힘으로 바꾸고 판을 올린다.
   - L3 메인 툴바: 메뉴 아래 도구 막대(UE `LevelEditor.LevelEditorToolBar` — Save·Mode·Add·Play 묶음). 명령이 생기는 단계(ST9·ST10)에 맞춰 채운다.
5. **단계**:

| 단계 | 내용 | 확인 |
|---|---|---|
| L1 | 완료 — `DockAtEdge`·`PanelPlacement::edge`, 셸 `LevelViewport` 자리 패널, Outliner 가장자리 배치, Tool Parts 기본 닫힘, 판 6 | EngineTests `ToolElements_DockAtEdgeWrapsTheWholeTree`, self-test, snapshot 직접 확인 |
| L2 | 상태 표시줄 서랍(Content Drawer·Output Log) | 시험, self-test 캡처 |
| L3 | 메인 툴바 | self-test 캡처 |
