## 27. 셸 알림·modal·파일 대화상자(ST5e 상세 설계)

ST5e(09장)의 기준이다. 셸 주 창에 알림 목록을 달고 기능 모듈이 셸을 거쳐 알림을 띄우게 하며, 사람이 모르고 지나가던 사용자 파일 저장 실패를 알림으로 알린다. modal 대화상자는 있는 부품을 그대로 쓰고, OS 파일 대화상자에 저장·폴더 고르기를 더한다. 상태: 개정 5(2026-12-12 — 교차 검증 반영: `Add`가 모든 버림에 Warning, 파일 실패 알림은 띄웠을 때만 막음, 대화상자 시작 폴더 절대 경로·\ 변환, `NotificationItem::FinishIntro`·self-test 링크 클릭). 개정 4(2026-12-10 — ST5e3 구현: DesktopDialogs 저장·폴더 대화상자, Windows 공용 도우미, 세부 5 인자 이름 정정). 개정 3(ST5e2 구현: `ShellFileNotices`, `EditorCommandsListener::OnKeyBindingsSaved`, 세부 4·시험 정정). 개정 2(ST5e1 구현: 셸 루트 Overlay에 알림 목록, `EditorNotifications`·`EditorShell::Notifications()`·`PanelContext::notifications`, Show Log). 개정 1(설계). 교차 검증은 받았다(개정 5).

### 27.1 확인한 사실

- UE `FSlateNotificationManager::AddNotification`(NotificationManager.cpp 244–284행)은 게임 스레드에서만 부르고(`checkf`), `FNotificationInfo::ForWindow`가 있으면 그 창, 없으면 root 창(`SetRootWindow` — 에디터 주 창)의 작업 영역에 알림 목록을 둔다. Slate가 아직 없으면 nullptr을 돌려준다. 다른 스레드는 `QueueNotification`(다음 tick에 더함)을 쓴다.
- UE 에디터의 알림 용도: 저장할 것이 없을 때 "All files are already saved."(FileHelpers.cpp 4057행 — fire-and-forget, `ExpireDuration` 4), Interchange 임포트 문제 "There were issues with the import."(`FMessageLog::NotifyIfAnyMessages` — "Show Message Log" 하이퍼링크), Interchange 안내(InterchangeEditorModule.cpp 189행 — `ExpireDuration` 6, 단추 하나). 실패 알림은 로그 창으로 가는 하이퍼링크를 단다.
- UE `IDesktopPlatform`(IDesktopPlatform.h 100–140행): `OpenFileDialog`·`SaveFileDialog`(부모·제목·기본 폴더·기본 파일 이름·형식 필터·flags → 경로 목록)·`OpenDirectoryDialog`(부모·제목·기본 폴더 → 폴더 하나). 에디터는 Export(AssetTools `ExportAssets` — `SaveFileDialog`)와 설정의 폴더 칸(`OpenDirectoryDialog`)에 쓴다. 레벨 Save As는 OS 대화상자가 아니라 에셋 저장 대화상자다.
- Rocks 지금:
  - UiFramework `NotificationList`·`NotificationItem`·`NotificationInfo`(UiToolkit 41.2절 — UE `SNotificationList`)와 `Application::SetNotificationList`·`NotificationList::Find`가 있으나 셸 창에 달린 목록이 없다(UiDemo만 쓴다).
  - modal: ToolElements `CustomDialog`·`MessageDialog`(UiToolkit 41.3절 — 모달 창 안 내용, 결과는 콜백)와 UiCore `SystemModalService`(23장 STD59)가 있고 셸 레벨 저장 물음(24장)·Asset Browser 물음(22·23장)이 쓴다.
  - DesktopDialogs는 `ShowOpenFileDialog`만 있다(23장 STD55 — Windows `IFileOpenDialog`, 그 밖 플랫폼 Unsupported).
  - 사용자 파일 쓰기 실패(키 바인딩 `EditorCommands::SaveFile`, 배치 `ShellLayout` 저장)는 Warning 로그뿐이라 Output Log를 보지 않는 사람은 모른다.

### 27.2 UE 대응

| UE | Rocks | 비고 |
|---|---|---|
| `FSlateNotificationManager::Get().AddNotification` | `EditorShell::Notifications().Add` | 전역 없이 셸 서비스 |
| root 창 알림 목록 | 셸 주 창 루트 Overlay 맨 위 `NotificationList` | `ForWindow`는 후속 |
| `FMessageLog` 알림 "Show Message Log" | `EditorNotifications::AddShowLogLink` — Output Log 패널 열기 | 메시지 로그 창 대신 Output Log |
| `FMessageLog` listing 알림 "Show Message Log"(listing 지정) | `EditorNotifications::AddShowMessageLogLink(info, listing)` — 범용 Message Log 패널의 그 listing 열기 | listing을 등록한 기능(Sparks compile 진단 — ScriptRuntime 32.112절 f4-D8, 조명 굽기 "Lighting Results" — Ignis 14.16.7절)만. 위치가 파일이 아닌 listing은 `MessageLogListing`의 `CanOpen`·`Open`·`OpenLabel`로 연다. 일반 실패 알림은 위 줄 그대로 |
| `FMessageDialog::Open`(차단) | ToolElements `MessageDialog`(콜백) | 있는 것 — 새 API 없음 |
| `IDesktopPlatform::SaveFileDialog` | DesktopDialogs `ShowSaveFileDialog` | ST5e3 |
| `IDesktopPlatform::OpenDirectoryDialog` | DesktopDialogs `ShowOpenDirectoryDialog` | ST5e3 |

### 27.3 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD92 | **알림 목록은 셸 주 창 하나.** 셸이 주 창 내용(`ShellContent.root`)을 Overlay로 감싸 맨 위에 `NotificationList`를 두고 그 창 `Application`에 단다(UE root 창). 떠 있는 독 창에는 두지 않는다(UE `ForWindow` 대응은 후속) | 창마다 목록 — 알림이 어느 창에 뜰지 부르는 쪽이 정해야 하는데 쓰는 곳이 없다 | 확정(권장안) |
| STD93 | **셸 알림 서비스 `EditorNotifications`.** EditorFramework 공개 `Notifications/EditorNotifications`, `EditorShell::Notifications()`·`PanelContext::notifications`로 준다. `Add(NotificationInfo&&)`는 주 창 목록에 더한다. 목록이 없으면(셸 창 전·창 닫힘) NotReady다. 버리는 길(목록 없음, 목록이 창 트리에 붙지 않은 NotReady, 할당 실패)은 모두 `Add`가 Warning 로그에 알림 글을 남긴다(조용히 버리지 않는다 — UE는 nullptr만). 부르는 쪽은 실패에 따로 로그하지 않는다. UI 스레드 전용 | 패널이 `NotificationList::Find(*this)`로 직접 — 모듈 Startup·패널 밖 코드(파일 저장)가 쓸 수 없다 | 확정(권장안) |
| STD94 | **실패 알림의 Show Log.** `AddShowLogLink(info)`가 하이퍼링크 "Show Log"(UE `FNotificationInfo` 기본 글)를 달아 누르면 Output Log 패널을 열고 앞으로 한다(UE "Show Message Log" — Rocks는 Output Log가 그 자리) | 하이퍼링크 없이 — 알림만으로는 원인을 볼 길이 없다 | 확정(권장안) |
| STD95 | **사용자 파일 저장 실패를 알린다.** 키 바인딩 파일·배치 파일 쓰기가 실패하면 Fail 상태 알림(fire-and-forget, `UserFileFailureExpire` 6초 — UE Interchange 안내 값, Show Log)을 띄운다. 같은 파일이 연달아 실패하면 처음 한 번만 알리고 성공하면 다시 알린다(단축키를 바꿀 때마다 쓰므로 알림이 쌓이지 않게). Warning 로그는 쓰기 실패마다 남긴다. 단 읽지 못한 파일로 막힌 쓰기(Unsupported)는 원인을 `EnableFile`이 한 번 남기고 되풀이하지 않는다(26장 26.5절 3). 알림을 띄우지 못하면(`Add` 실패) 막음을 풀어 다음 실패를 다시 알린다 | Warning만 — 사람이 모른 채 재지정을 잃는다 | 확정(권장안) |
| STD96 | **modal은 있는 부품을 쓴다.** 물음·실패는 ToolElements `MessageDialog`(모달 창, 콜백), OS 대화상자는 `SystemModalService`로 맡긴다. 셸 공용 물음 API는 두 번째 쓰는 쪽이 같은 모양을 원할 때 만든다 | UE `FMessageDialog::Open` 같은 차단 API — Rocks UI는 차단 대기를 하지 않는다(UiToolkit 41.3절) | 확정(권장안) |
| STD97 | **OS 저장·폴더 대화상자.** DesktopDialogs에 `ShowSaveFileDialog`(파일 하나 — 기본 폴더·기본 파일 이름·형식 필터, 덮어쓰기 확인은 OS 대화상자가, 고른 필터의 첫 확장자를 기본 확장자로)와 `ShowOpenDirectoryDialog`(기본 폴더 → 폴더 하나)를 더한다. 인자·오류·스레드 규칙은 `ShowOpenFileDialog`와 같다(Windows `IFileSaveDialog`·`IFileOpenDialog` + `FOS_PICKFOLDERS`, 그 밖 Unsupported + Warning). 에디터 소비처는 Asset Browser Export와 설정 폴더 칸(ST5f)이다 | 소비처가 생길 때 — 09장 ST5e가 열기·저장 대화상자를 셸 기능으로 묶었다(SP-UI8) | 확정(권장안) |

### 27.4 구조

- EditorFramework 공개 `Notifications/EditorNotifications`(셸 알림 서비스 — 목록 약한 참조, `Add`·`AddShowLogLink`, Show Log 동작 delegate), private `Notifications/UserFileFailureNotice`(파일 하나의 "처음 실패만 알림" 상태 — 순수 로직, 시험 대상).
- EditorShellApi `EditorShell::Notifications()`(순수 가상), EditorFramework 모듈 구현이 모듈 수명 `EditorNotifications`를 쥔다. `PanelContext::notifications`(없을 수 있다 — 셸 밖 시험 패널).
- 셸 `ShellContent`: `root`가 Overlay(바닥 VerticalStack, 위 `NotificationList`)가 되고 `notifications` 필드가 목록을 쥔다. RunShell이 주 창 `Application`에 목록을 달고 `EditorNotifications::Attach(list, openLog)`를 부른다. 셸이 끝나면 `Detach`(목록 약한 참조·Show Log 동작을 뗀다).
- DesktopDialogs 공개 `SaveFileDialog.h`·`OpenDirectoryDialog.h`, private `Win64/Win64SaveFileDialog.cpp`·`Win64OpenDirectoryDialog.cpp`·`Unsupported/*`(ST5e3). Windows COM 짝 맞추기·경로 변환은 열기 대화상자와 공용 private 도우미로 옮긴다(같은 코드 두 벌 금지).

### 27.5 세부

1. **목록 달기.** `BuildShellContent`가 Overlay를 만들고 슬롯 0에 VerticalStack, 슬롯 1에 `NotificationList`(셸 shaper, 클립보드 플랫폼)를 둔다. 목록은 입력을 받지 않으므로 독 영역·상태 표시줄 입력은 그대로다(41.2절). 목록은 아래 여백이 상태 표시줄 높이(`Strata.StatusBar.Height`)인 투명 틀에 담겨 알림이 상태 표시줄을 덮지 않는다(UE `FRegionalNotificationList::Arrange`의 `StatusBar.Height`, 개정 6). RunShell이 주 창 `Application::SetNotificationList`로 단다.
2. **`EditorNotifications::Add`.** 목록이 살아 있으면 `NotificationList::AddNotification` 결과를 그대로 돌려준다(목록이 창 트리에 붙기 전이면 그 NotReady). 목록이 없거나 `AddNotification`이 실패하면 Warning("A notification was dropped ({Error}): {Text}") — 글은 원문 문맥(`TextContextSnapshot::Source()`)으로 푼 값, 풀지 못하면 원문 패턴. 알림은 UI 스레드(게임 lane)에서만 부른다(다른 스레드 대응은 27.7).
3. **`AddShowLogLink(NotificationInfo& info)`.** `info.onHyperlink`를 Show Log 동작으로 묶는다(`hyperlinkText`는 비워 둬 UE 기본 "Show Log"). Show Log 동작은 셸이 `Attach`로 준 delegate다 — `PanelRegistry::Open(LogPanelId)`. 셸이 붙지 않았으면 하이퍼링크를 달지 않고 Warning이다.
4. **사용자 파일 실패 알림.** `UserFileFailureNotice`가 파일 하나의 상태(알림 낸 뒤 성공 전까지 막음)를 쥔다. `OnFailure()`가 참이면(처음) 알림을 내고, `OnSuccess()`가 막음을 푼다. 키 바인딩: `EditorCommands`가 바인딩 바뀜으로 파일을 쓸 때마다 관찰자 `EditorCommandsListener::OnKeyBindingsSaved(commands, error)`를 부른다(새 가상 함수 — 기본 빈 구현, 성공은 `ErrorCode::None`, 읽지 못한 파일로 막힌 쓰기는 Unsupported). 배치: Window › Save Layout 실패. 둘 다 셸 private `Shell/ShellFileNotices`(명령 등록부 관찰자 + 배치 저장 결과 입구, 파일마다 `UserFileFailureNotice`)가 알린다. 알림 글: "Keyboard shortcuts could not be saved"·"The panel layout could not be saved"(`Loc("Shell.Notification.KeyBindingsSaveFailed")`·`Loc("Shell.Notification.LayoutSaveFailed")`), 보조 글은 오류 이름(경로·원인은 Show Log가 여는 Output Log의 Warning), Fail 상태, `UserFileFailureExpire`, Show Log. 종료 때 배치 저장 실패는 창이 없어 알리지 않는다(종료 코드 `LayoutSaveFailed`).
5. **OS 대화상자(ST5e3).** `SaveFileDialogArgs{parent, title, initialDirectory, defaultFileName, filters}`(열기 인자 이름과 같다) → `Result<bool>`과 `String& path`(취소면 거짓·빈 경로). `OpenDirectoryDialogArgs{parent, title, initialDirectory}` → `Result<bool>`과 `String& directory`. 잘못된 필터·폴더(`/`·`\`)가 든 기본 파일 이름은 InvalidArgument(대화상자를 열지 않는다 — 검사는 private `Common/FileDialogArgsChecks`로 플랫폼마다 같다). 기본 폴더가 없거나 쓸 수 없으면 OS 기본 폴더와 Warning(열기와 같다). 부르는 쪽은 `SystemModalService`로 맡긴다.

### 27.6 시험

- EditorTests: `UserFileFailureNotice`(처음 실패만 참, 성공 뒤 다시 참, 성공만 되풀이는 거짓), `EditorNotifications` 목록 없이 `Add` → NotReady, `AddShowLogLink` 붙기 전 → 하이퍼링크 없음.
- 셸 self-test ST5e1 몫: 주 창 `Application`에 셸 목록이 달렸고(`NotificationList::Find(content.root)`), `Notifications().Add`가 목록 수를 하나 늘리며, 그 알림의 Show Log 링크가 보이고 링크 가운데를 실제 포인터로 누르면(맞은 요소가 링크 — `FinishIntro`로 나타남을 끝낸 뒤) 닫아 둔 Output Log 패널이 열린다. 서비스 `ShowLog()`도 같다(Output Log를 닫아 둔 뒤 확인하고 기본 배치로 돌린다). 시험 알림은 검사 끝에 `ExpireAndFadeout`만 부른다(사라짐 시간을 기다리지 않는다 — 시간 의존 없음).
- EditorTests ST5e2 몫: 파일을 켠 등록부에서 바인딩을 바꾸면 관찰자가 `OnKeyBindingsSaved`를 None으로 받고, 읽지 못한 파일(이름이 폴더)로 막힌 등록부는 Unsupported로 받는다.
- 셸 self-test ST5e2 몫: 셸 `ShellFileNotices`에 키 바인딩 실패를 두 번 주면 알림이 하나만 늘고, 성공 뒤 실패는 다시 하나 늘며, 배치 실패도 하나 늘린다. 실패 알림은 Fail 상태이고 Show Log 링크가 보이며 사라짐 시간이 `UserFileFailureExpire`다(사람 없는 실행은 사용자 파일을 켜지 않으므로 입구에 결과를 직접 준다 — 파일 쓰기와 관찰자 연결은 EditorTests가 본다).
- DesktopDialogs 시험 ST5e3: 잘못된 필터 InvalidArgument(창 없이), Unsupported 플랫폼 경로(Windows가 아니면 세 대화상자 모두 올바른 인자로 Unsupported·출력 비움 — `FileDialogs_UnsupportedPlatformReportsUnsupported`). 실제 대화상자는 사람 확인(열기와 같다).
- UiFramework `UiFramework_NotificationFinishIntroShowsAtOnce`: 시계를 올리지 않고 `FinishIntro`하면 불투명·목록 안 자리이고 링크를 누를 수 있다.
- snapshot: 알림이 없으므로 같다.

### 27.7 한계와 후속

- 다른 스레드에서 알림(UE `QueueNotification`): 쓰는 쪽(비동기 쿠킹 완료 등)이 생길 때 잠금 큐 + 셸 프레임 시작 비우기로 더한다.
- 떠 있는 창 알림(UE `ForWindow`)·알림 끄기(UE `SetAllowNotifications`)·진행 알림(UE `StartProgressNotification` — ST5f 진행 표시 SP-AP3과 함께).
- Asset Browser 임포트 문제를 알림으로(UE Interchange) 옮길지는 23장 개정으로 따로 정한다(지금은 `MessageDialog` 실패 물음).
- 저장 대화상자 소비처(Export)·폴더 칸(ST5f)이 생기면 그 장에서 연결한다. 시작 폴더는 Win64에서 `/`를 `\`로 바꾸고 절대 경로로 만든 뒤 쓴다(UE DesktopPlatformWindows 67–69행 — `SHCreateItemFromParsingName`은 `\` 절대 경로만 받는다). 시작 폴더가 잘못된 UTF-8이거나 풀 수 없으면 Warning 뒤 OS 기본 폴더다. 제목·기본 파일 이름이 잘못된 UTF-8이면 Win64는 호출 실패, Unsupported 플랫폼은 검사 없이 Unsupported다(주의).
- 주의: UI 스레드 전용 계약을 검사하지 않는다(UE `checkf(IsInGameThread())`) — UiFramework에 UI 스레드 판별 도우미가 생기면 assert한다. 모듈 단위로 알림을 걷는 API가 없다 — 실행 중 모듈 내리기(hot reload)가 생기면 그 모듈 단추 delegate를 가진 알림을 걷어야 한다(지금은 모듈이 RunShell 뒤 내려가 안전하다).
- Win64 대화상자 private 도우미는 클래스마다 파일이다(`Win64ComRef.h`·`Win64ComApartment.h/.cpp`·`Win64WideFileTypes.h`).

### 27.8 단계

| 단계 | 내용 | 검증 |
|---|---|---|
| ST5e1 | 주 창 알림 목록(STD92), `EditorNotifications`·`EditorShell::Notifications()`·`PanelContext::notifications`(STD93), Show Log(STD94) | EditorTests, self-test, snapshot 같음 |
| ST5e2 | 사용자 파일 저장 실패 알림(STD95 — `UserFileFailureNotice`, 키 바인딩·배치) | EditorTests, self-test 실패 알림 |
| ST5e3 | DesktopDialogs 저장·폴더 대화상자(STD97), 열기와 공용 Windows 도우미 | EngineTests 또는 해당 시험 대상, 사람 확인 |

### 27.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-10 | 설계: 확인한 사실(UE `FSlateNotificationManager`·에디터 알림 용도·`IDesktopPlatform`), STD92–STD97, 구조·세부·시험·한계, 단계 ST5e1–ST5e3 |
| 2 | 2026-12-10 | ST5e1 구현: `BuildShellContent`가 shaper를 받아 루트 Overlay(층 0 내용·층 1 알림 목록)를 짓고 RunShell이 주 창 `Application`에 단다, `EditorNotifications`(Attach·Detach·Add·AddShowLogLink·ShowLog), EditorTests `EditorNotifications_*` 2, self-test 알림 검사 |
| 3 | 2026-12-10 | ST5e2 구현: 27.5절 4 정정(관찰자 `OnKeyBindingsSaved(commands, error)` — 성공 None, 셸 `ShellFileNotices`가 단축키·배치 실패를 받고 보조 글은 오류 이름, 종료 때 배치 실패는 알리지 않음), 27.6절 정정(EditorTests가 파일 쓰기→관찰자, self-test는 입구에 결과를 직접), ShellText 둘, Save Layout 메뉴가 결과를 알림 |
| 5 | 2026-12-12 | 교차 검증 반영: STD93·27.5절 2 `Add`가 모든 버림에 Warning(원문 문맥으로 푼 글), STD95 막힌 쓰기 로그 빈도 정정·띄우지 못하면 막음 풂, 27.6절 self-test 링크 실제 클릭(`NotificationItem::FinishIntro`)·파일 실패 알림 링크·사라짐 시간, Unsupported 세 대화상자 시험, 27.7절 시작 폴더 절대 경로·주의 둘·Win64 도우미 파일 분리 |
| 4 | 2026-12-10 | ST5e3 구현: `ShowSaveFileDialog`(IFileSaveDialog — 덮어쓰기 물음, 첫 필터 첫 확장자를 기본 확장자)·`ShowOpenDirectoryDialog`(FOS_PICKFOLDERS), 열기와 공용 `Win64FileDialogShared`(COM 짝·형식 표·준비·경로 읽기), `FileDialogArgsChecks`, Unsupported 둘, 27.5절 5 인자 이름을 `initialDirectory`로 정정, EngineTests `SaveFileDialog_*` 2 |
| 6 | 2026-12-24 | 알림이 상태 표시줄을 덮지 않는다: 목록을 아래 여백이 상태 표시줄 높이인 틀에 담는다(27.5절 1) |
