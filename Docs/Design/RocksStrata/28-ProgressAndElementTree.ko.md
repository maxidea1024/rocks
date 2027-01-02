## 28. 셸 진행 표시·Element Tree(ST5f 상세 설계)

ST5f(09장)의 기준이다. 작업 진행 보고(ProgressReporting)의 화면 소비자를 셸에 달고(SP-AP3, PG6), 개발용 UI 트리 검사기(UE Widget Reflector)를 셸 패널로 더한다. ST5f의 나머지 둘 — 설정 화면과 자동 저장 복구 화면 — 은 선행이 없어 막힘으로 남긴다(28.8절). 상태: 개정 8(2026-12-12 — ST5f 교차검증 반영: 모달 프레임 갱신 hook 분리·갱신 중인 모달 건너뜀(28.5절 6), 요소 트리 계보·고르기 실패 Warning(28.5절 7·8), 유실 사건 Warning 문구(28.5절 2), 시험 공백(28.7절)). 개정 7(2026-12-11 — ST5f6 구현: Element Tree 고르기·강조, ST5f 가능한 단계 끝). 개정 6(ST5f5 구현: Element Tree 패널). 개정 5(ST5f4 구현: UiToolkit 모달 프레임과 셸 UI 펌프, 28.5절 6 정정). 개정 4(ST5f3 구현: 진행 창, UiToolkit 프레임 갱신 hook, 28.5절 5 구체화). 개정 3(ST5f2 구현: 진행 영역 펼침 목록과 작업별 Cancel, 28.5절 4 구체화). 개정 2(ST5f1 구현: Strata 호스트 hub, `ProgressDisplayModel`·`ShellProgress`·`StatusBarProgressArea`, 실패 알림 Dismiss 단추, 28.5절 2·3 정정). 개정 1(설계). 교차검증은 개정 8로 반영했다.

### 28.1 확인한 사실

- UE 진행 표시는 두 갈래다.
  - **막는 작업.** `FSlowTask`(Core)가 `GWarn` = `FFeedbackContextEditor`로 보고하고, `StartSlowTask`가 `OpenDialogThreshold`(선택 — 없으면 바로) 뒤 `SSlowTaskWidget` 창을 연다(FeedbackContextEditor.cpp 456–560행): 자동 크기·작업 영역 가운데·팝업 창·제목 막대, 부모는 지금 활성 창(없으면 주 창), `AddModalWindow(..., bSlowTask = true)`. 끌기 중·메뉴가 열려 있으면 열지 않는다(Log만). 내용은 폭 `FixedWidth` 600·안쪽 여백 `FixedPaddingH` 24, 주 막대 하나 + 보조 막대 `MaxNumSecondaryBars` 1, 취소 단추(취소를 받은 뒤 비활성 — `GetCancelEnabledState`). 진행이 보고될 때마다 `TickSlate`로 Slate를 한 바퀴 돌려 그린다(게임 스레드가 막혀 있어도 창이 움직인다).
  - **배경 작업.** `FSlateNotificationManager::StartProgressNotification`이 `IProgressNotificationHandler`로 가고, 에디터에서는 `UStatusBarSubsystem`이 처리한다(StatusBarSubsystem.h 80행 — UE 5부터 알림 토스트가 아니라 상태 표시줄). `SStatusBar::UpdateProgressStatus`(SStatusBar.cpp 1057–1112행): 작업마다 시작 뒤 `NotificationDelay` 3초가 지나야 보이고(짧은 작업 깜빡임 방지), 비율은 완료 합 / 총량 합, 글은 마지막 미완 작업 글이며 미완이 둘 이상이면 "{0} (+{1} more)", 미완이 없으면 닫는다. 영역은 폭 300(`SStatusBarProgressArea`), 누르면 위로 펼치는 목록에 작업마다 막대를 보인다.
- UE Widget Reflector(Developer `SlateReflector` — nomad 탭 "Widget Reflector", 주 창 명령 `OpenWidgetReflector` Ctrl+Shift+W): 위젯 트리 열(WidgetName·WidgetInfo·Visibility·Focusable·Enabled·Clipping·LayerId·ForegroundColor·Address·ActualSize — 앞 몇 개만 기본 보임), 고르기 "Pick Hit-Testable Widgets"·"Pick Painted Widgets"(Esc로 멈춤), 고른 위젯을 창 위에 테두리로 보인다. 그 밖에 스냅샷 저장·이벤트 기록·hit grid·atlas 보기 탭이 있다.
- Rocks 지금:
  - Progress 모듈(Core `Runtime/Progress`)에 `ProgressHub`(`Initialize`·`Shutdown`·`Begin`·`Snapshot(out, cursor)`·`RequestCancel`·`SetUiPump`)와 스냅샷(`ProgressTaskView` — 제목·깊이별 문구·`DisplayMessage()`·presentation·모양·`fraction`·`done`/`total`·`startNanoseconds`·`modalDelaySeconds`·취소 가능·취소 요청됨, `ProgressEvent` — Begin·End와 outcome·detail)가 있다. `DefaultModalProgressDelay` 1초, `ProgressUiPumpInterval` 0.2초.
  - hub를 켜는 곳은 Sandbox `EngineHost`와 명령 연결 `CommandProgress`뿐이다. Strata 호스트(`Programs/RocksStrata`)는 켜지 않으므로 에디터 안 작업은 `Begin`이 NotReady다. 받는 쪽은 시작 화면 `StartupProgress`(SplashScreen)만 있다.
  - Strata에는 Engine이 없어 대기 작업 등록소(`PendingWorkRegistry`)가 없다.
  - 셸 상태 표시줄은 `ShellContent.statusBar`(Frame)와 글자 레이블 하나다. 셸은 `UiWindowSet::SetBackgroundUpdate`(Step 맨 앞, 참이면 유휴 대기를 줄임)로 에셋·레벨 Tick을 돈다.
  - UI 부품: `ProgressBar`(`SetValue`·`SetMarquee`), `ActivityIndicator`, 모달 창(`UiWindowSet::AddModalWindow`·요소의 `OpenModalWindow`), `TreeView`(Outliner가 쓴다), `NotificationList`(27장).
  - UI 트리 질의: `Element::Parent`·`ChildCount`·`ChildAt`·`GetType().name`·`GetGeometry`·`GetDesiredSize`·`GetVisibility`, `Application::HitTest(point)`·`GetRoot`. 고른 요소를 창 위에 표시하는 장치는 없다. UiToolkit 15장은 Widget Reflector를 "없음"으로 적었다.
  - `UiWindowSet::Step`은 한 바퀴(기다리지 않음)이고 Step 안에서 다시 부르는 길은 없다. OS 모달 루프(크기 조절·OS 파일 끌기) 안에서는 그 창만 바로 그린다.

### 28.2 UE 대응

| UE | Rocks | 비고 |
|---|---|---|
| `GWarn`·`FFeedbackContextEditor` | `ProgressHub`(Strata 호스트가 켬) + 셸 `ShellProgress` | 전역 피드백 객체 대신 hub 스냅샷 |
| `FSlowTask` + `SSlowTaskWidget` 창 | Blocking 작업 + 셸 진행 창 | ST5f3·ST5f4 |
| `TickSlate`(진행 보고 때 Slate 한 바퀴) | hub UI 펌프 hook → 창 집합 모달 프레임 | ST5f4 — UiToolkit 기반 보강 |
| `IProgressNotificationHandler` = `UStatusBarSubsystem` | Background 작업 → 상태 표시줄 진행 영역 | ST5f1·ST5f2 |
| `SStatusBarProgressArea` 목록 | 진행 영역 펼침 목록(작업마다 막대·취소) | ST5f2 |
| 진행 알림 실패 표시(`bKeepOpenOnFailure`) | 실패 끝 사건 → Fail 알림(남음, Show Log) | ST5f1 |
| Widget Reflector 탭 | Element Tree 패널 | ST5f5·ST5f6 |

### 28.3 결정

| ID | 결정 | 버린 안 | 상태 |
|---|---|---|---|
| STD98 | **Strata 호스트가 hub를 켠다.** `Programs/RocksStrata` Main이 시작 화면보다 먼저 `ProgressHub::Initialize`하고 셸이 끝난 뒤 `Shutdown`한다(Sandbox `EngineHost`와 같은 순서 — ProgressReporting 7.1절). 켜기 실패는 Warning이고 시작은 계속한다(진행만 안 보인다) | 셸 모듈이 켬 — hub는 프로세스 하나에 하나이고 시작 화면(셸보다 먼저)도 쓴다 | 확정(권장안) |
| STD99 | **셸 진행 소비자 `ShellProgress`.** 셸 private이 프레임마다(백그라운드 갱신) 자기 cursor로 스냅샷을 당겨 표시 모델 `ProgressDisplayModel`(순수 로직 — 시각을 인자로 받는다)에 넣고 결과를 상태 표시줄·진행 창·알림에 옮긴다. 살아 있는 작업이 있으면 백그라운드 갱신이 참을 돌려 막대가 움직이게 한다. hub가 꺼져 있으면 처음 한 번 Warning 뒤 조용히 아무것도 하지 않는다 | 패널마다 스냅샷 — 같은 작업을 여러 곳이 다르게 보인다 | 확정(권장안) |
| STD100 | **Background 작업은 상태 표시줄 진행 영역.** 최상위 Background 작업이 시작 뒤 `StatusBarProgressDelay` 3초(UE `NotificationDelay`)를 넘기면 상태 표시줄 오른쪽에 폭 `StatusBarProgressWidth` 300(UE)의 영역을 보인다. 영역은 글 아래에 막대가 있고 오른쪽에 퍼센트와 콤보 화살표가 있다(개정 10). 글은 가장 나중에 시작한 미완 작업의 `DisplayMessage()`, 미완이 둘 이상이면 "{Task} (+{Count} more)"(UE 글). 막대는 보이는 미완 작업 비율의 평균이고 모두 Indeterminate면 marquee다. 미완이 없으면 숨긴다. 하위 작업은 부모 비율에 이미 섞였으므로 최상위만 센다. ProgressReporting 9.4절을 이 결정으로 고친다(알림 → 상태 표시줄 — UE 5) | 9.4절 그대로 알림 토스트 — UE 5가 버린 모양이고 오래 걸리는 쿠킹이 화면 구석을 계속 덮는다 | 확정(권장안) |
| STD101 | **실패는 알림으로 남긴다.** 최상위 Background·Blocking 작업의 End 사건이 Failed·Abandoned면 Fail 상태 알림(fire-and-forget 아님 — 사람이 닫을 때까지, UE `bKeepOpenOnFailure`)을 띄운다. 글은 작업 제목, 보조 글은 detail(없으면 outcome 이름), Show Log(27장 STD94). Succeeded·Cancelled는 알리지 않는다(UE 상태 표시줄은 그냥 닫는다 — 취소는 사람이 한 일). 사건이 유실되면(`lostEvents`) 실패를 놓쳤을 수 있으므로 Warning을 남긴다 | 성공도 알림 — 쿠킹마다 토스트가 쌓인다 | 확정(권장안) |
| STD102 | **Blocking 작업은 진행 창.** 최상위 Blocking 작업이 자기 `modalDelaySeconds`를 넘겨 살아 있으면 주 창 위에 모달 진행 창 하나를 연다(여러 작업은 한 창에 쌓는다 — ProgressReporting 9.4절). 폭 `ProgressWindowWidth` 600·여백 `ProgressWindowPadding` 24(UE), 작업마다 제목·`DisplayMessage()`·막대, 그 작업의 첫 살아 있는 하위 작업을 보조 막대 하나로(UE `MaxNumSecondaryBars` 1), 취소 가능하면 Cancel 단추(누르면 `RequestCancel`, 요청된 뒤 비활성). 끌기 중이면 다음 프레임으로 미루고(UE는 열지 않음 — Rocks는 끝난 뒤 연다), 열린 팝업 메뉴는 닫고 연다(개정 4 — 28.5절 5). Blocking 작업이 모두 끝나면 닫는다. 창 닫기 요청은 Cancel과 같고 취소할 수 없는 작업만 있으면 무시한다 | 상태 표시줄로만 — 막는 작업 중 편집 입력을 막을 길이 없다 | 확정(권장안) |
| STD103 | **UI 스레드의 막는 작업은 UI 펌프로 그린다.** 셸이 UI 스레드에서 `hub.SetUiPump`를 걸고 끝날 때 뗀다. 펌프는 스냅샷을 당겨 진행 창을 맞춘 뒤 창 집합의 **모달 프레임**(새 기반 — OS 메시지를 비우고, 입력·그리기는 맨 위 모달 창만, 막힌 창은 사용자 입력을 버린다 — 개정 5)을 한 번 돈다. Step 안에서 불릴 수 있으므로 모달 프레임은 백그라운드 갱신·창 더하기·빼기·닫기 guard를 돌지 않는다. 이 기반은 UiToolkit 33장 개정으로 먼저 적는다(ST5f4) | 막는 작업을 모두 worker로 — 에디터 명령 일부(레벨 저장 등)는 UI 스레드 상태를 만져 옮기기 어렵다(UE도 같은 이유로 `TickSlate`) | 확정(권장안) |
| STD104 | **대기 작업 합계는 지금 보이지 않는다.** Strata에 Engine이 없어 `PendingWorkRegistry`가 없다. 에디터가 Engine 세계를 띄우는 단계(viewport — ST7)에서 상태 표시줄에 잇는다 | 셸이 등록소를 따로 만듦 — 등록소는 Engine 수명이다(ProgressReporting 8장) | 확정(권장안) |
| STD105 | **UI 트리 검사기는 Element Tree 패널.** 셸 기본 패널 "Element Tree"(ID `ElementTree`, UE Widget Reflector)와 주 창 명령 Open Element Tree(Ctrl+Shift+W — UE 같은 키)를 더한다. 셸 창 하나를 골라 Element 트리를 `TreeView`로 보이고 열은 Type·Visibility·Desired Size·Position·Size(UE 기본 열 대응), 고른 행의 세부(형식 계보·geometry·자식 수)를 아래에 보인다. 트리는 Refresh·창 바꿈·고르기 때 다시 뜬다(실시간 추적은 후속). 고르기(Pick — UE "Pick Hit-Testable Widgets")는 다음 누름 위치의 `HitTest` 요소를 고르고 Esc로 멈춘다. 고른 요소는 그 창 위에 테두리로 보인다(UiToolkit `Application` 진단 강조 — 새 기반, ST5f6). Element Tree 자신의 요소도 보인다(UE와 같다) | 별도 도구 프로그램 — 셸 창 안 트리를 보려면 같은 프로세스여야 한다 | 확정(권장안) |
| STD106 | **설정 화면·자동 저장 복구는 막힘.** 설정 화면은 Inspector 행(ST6)이 있어야 하고, 자동 저장 복구는 자동 저장(레벨·에셋 패키지 주기 저장 — 아직 단계 없음)이 있어야 한다. ST5f는 진행 표시와 Element Tree로 닫고 둘은 선행이 끝나면 각자 장을 연다 | 임시 설정 화면(글자 칸 목록) — ST6에서 다시 만들게 된다 | 확정(권장안) |

### 28.4 구조

- EditorFramework private `Progress/ProgressDisplayModel`(순수 로직 — 스냅샷 → 상태 표시줄 요약·진행 창 항목·실패 알림 목록), `Shell/ShellProgress`(소비자 — cursor·스냅샷 버퍼, 모델 결과를 부품에 옮김, UI 펌프 등록), `Shell/StatusBarProgressArea`(상태 표시줄 진행 영역 Element — 막대 + 글, 누르면 펼침 목록), `Shell/ProgressWindowView`(진행 창 내용 Element — 작업 줄 쌓기, Cancel).
- `ShellContent`: 상태 표시줄이 가로 쌓기(글 + 늘어나는 빈칸 + 진행 영역)가 되고 `progressArea` 필드가 영역을 쥔다.
- Strata 호스트 Main: hub 켜기·끄기(STD98). `RocksStrata.Build.cs`에 Progress 의존.
- Element Tree: EditorFramework private `ElementTree/ElementTreeView`(패널 Element — 창 고르기 콤보·Refresh·Pick 단추, `TreeView`, 세부), `ElementTree/ElementTreeSource`(행 공급 — 트리 순회 결과를 평평한 행으로, 요소는 약한 참조), `ElementTree/ElementTreeEntry`(뜬 행 값), `ElementTree/ElementTreeRow`(트리 행 Element — 열 머리 칸 배치), `ElementTree/ElementTreePicker`(고르기 상태 — 창마다 입력 전처리), `Shell/ShellElementTree`(패널 등록·명령). UiToolkit 기반: `UiWindowSet` 모달 프레임(ST5f4), `Application` 진단 강조(ST5f6).

### 28.5 세부

1. **hub 켜기(ST5f1).** Main이 로그 설치 뒤·시작 화면 앞에서 `ProgressHub::Get().Initialize(allocator, {})`, 셸 모듈 Run이 돌아온 뒤·로그 해제 전에 `Shutdown`한다(범위 끝 객체). 실패 Warning: "The progress hub could not start ({Error}); progress is not shown".
2. **모델(ST5f1).** `ProgressDisplayModel::Update(const ProgressSnapshot&)`가 다음을 만든다(시각은 스냅샷의 `takenNanoseconds`).
   - 상태 표시줄 요약 `StatusBarProgressSummary{visible, marquee, fraction, message, moreCount}` — STD100 규칙. 지연은 최상위 Background 작업 하나라도 시작 뒤 `StatusBarProgressDelayNanoseconds`(3초)를 넘기면 지난 것이다. "가장 나중에 시작한 미완 작업"은 스냅샷 순서(시작 순)의 마지막이다. 글 서식은 Localized `ProgressMoreFormatText` "{Task} (+{Count} more)"(인자 있는 서식이라 셸 문자열 표 — 인자 없이 푼다 — 에 넣지 않는다).
   - 진행 창 항목 목록 — 최상위 Blocking이고 시작 뒤 자기 `modalDelaySeconds` 경과(한 번 들어간 작업은 끝날 때까지 남는다 — 시각이 되돌아가도 깜빡이지 않게). 항목: id·제목·문구·비율(Indeterminate면 marquee)·보조(첫 살아 있는 자식의 문구·비율)·취소 가능·취소 요청됨.
   - 실패 알림 목록 — 이번 사건 가운데 최상위(Begin 때 parent 없음)·Hidden 아님·outcome Failed·Abandoned인 End. 최상위 여부와 presentation은 Begin 사건(또는 처음 본 스냅샷 행)에서 기억한 표를 쓴다(End 사건은 parent를 싣지 않는다 — 7.3절). 표는 End에서 지운다.
   - `lostEvents`가 0보다 크면 Warning "{Count} progress events were lost; a failed task may not be shown".
3. **소비자(ST5f1).** `ShellProgress::Pull()`이 스냅샷 → 모델 → 상태 표시줄 영역 갱신(요약이 바뀐 때만 — 문구는 `Text::IsIdentical`, 프레임마다 글을 다시 묶지 않는다)·실패 알림·진행 창 맞추기(ST5f3)를 한다. 백그라운드 갱신 lambda가 에셋·레벨 Tick 뒤에 부르고, 살아 있는 최상위 Background·Blocking 작업이 있으면 참을 돌려준다. hub가 꺼져 있으면(스냅샷 오류) 처음 한 번 Warning이다.
   - 실패 알림: 글은 작업 제목, 보조 글은 detail(없으면 outcome 이름 "Failed"·"Abandoned"), Fail 상태, fire-and-forget 아님, Show Log, 그리고 Fail 상태에서 보이는 Dismiss 단추(`Loc("Shell.Progress.Dismiss")` — UE 에디터 알림의 "Dismiss"). `NotificationInfo`에 닫기 단추가 없어 남는 알림은 Dismiss로 닫는다(누르면 `Fadeout`). 단추를 만들거나 알림을 기억하지 못하면 Warning과 함께 기본 시간 뒤 사라지게 한다(쌓이지 않게).
   - 상태 표시줄 영역(`StatusBarProgressArea`): `SizeBox`(폭 300) 안 가로 쌓기 — 글(몫 2, 말줄임 "…", 잘리면 전체 글 툴팁)과 막대(몫 1, 높이 8, 줄 가운데). 치수는 StrataStyle float 값 `Strata.StatusBar.Progress.Width`·`BarHeight`·`Spacing`이다(UE 300·8·4). 상태 표시줄은 상태 글(몫 1) + 영역(Auto) 한 줄이다.
4. **진행 영역 펼침 목록(ST5f2).** 영역은 `MenuAnchor`(UE SimpleComboButton 모양 — 세로 여백 0, 줄 높이를 채움, `MenuPlacement::AboveRight`)라 누르면 위쪽 팝업(UE `MenuPlacement_AboveAnchor`)에 오른쪽 끝을 맞추고 상태 표시줄에서 2 띄워 `StatusBarProgressList`가 열린다. 목록은 살아 있는 최상위 Background 작업마다(시작 순, 3초 지연과 무관 — 영역이 접혀 있으면 열 수 없다) 영역과 같은 줄(글·막대·퍼센트, 글은 문구이고 없으면 제목)과 Cancel(취소 가능할 때)을 쌓고 줄 사이에 1px 선을 둔다. 폭은 영역보다 8 좁다(UE, 개정 10).
   - 모델 `BackgroundTasks()` 줄: id·제목·문구·marquee·비율·취소 가능·취소 요청. 문구는 `DisplayMessage`이되 제목으로 대체된 문구면 비고, 목록은 빈 문구 줄을 접는다(제목이 두 번 보이지 않게).
   - 목록 모양: 메뉴 바탕(`MenuStyle::background`·`panelPadding`), 폭은 영역 폭(300), 작업 사이 8(`StatusBarProgressListRowSpacing`), 한 작업 안 줄 사이 2, 막대 오른쪽 Cancel 단추(간격 8, 글 `ProgressCancelText` — `ui::CommonText::Cancel`).
   - `ShellProgress::Pull`이 열린 목록을 프레임마다 맞춘다: 작업 id·취소 가능 여부가 같으면 글·막대만 다시 묶고, 다르면 줄을 다시 짓는다. 작업이 없으면 목록을 닫는다. 영역을 접어도 닫는다.
   - Cancel → `ProgressHub::RequestCancel(id)`, 실패하면 Warning(끝난 작업 StaleHandle 포함). 요청 뒤 다음 Pull에서 그 단추는 꺼진다(UE `GetCancelEnabledState`). 취소로 끝난 작업(Cancelled)은 실패 알림이 없다.
5. **진행 창(ST5f3).** `ShellProgress::SyncWindow()`가 창 집합의 프레임 갱신(UiToolkit 33.16절 `SetFrameUpdate` — Step 맨 앞, 백그라운드 갱신의 `Pull` 바로 뒤. 백그라운드 갱신은 live resize 바로 그리기에서도 불려 창을 더할 수 없다)에서 모델 `WindowItems()`에 맞춰 창을 연다·고친다·닫는다. 셸 모듈은 창 집합을 만든 뒤 `AttachWindows`, 창 집합이 부서지기 전에 `DetachWindows`(열린 창을 닫음)한다.
   - 열기: `UiWindowSet::AddModalWindow`(주 창 owner, 크기 0 — 내용 크기, 제목 `Loc("Shell.Progress.WindowTitle", "Working")` — UE 창은 제목 글 없는 제목 막대). 주 창 Application에 끌기(`IsDragging`·`IsExternalDragging`)가 있으면 미루고 Debug 한 번. 열린 팝업은 미루지 않고 `DismissPopups`로 닫고 연다(Rocks 팝업은 창 안 층이라 모달 뒤에 남으면 입력이 막힌 채 보인다 — 시스템 모달과 같다). 열기 실패는 Warning(같은 오류는 한 번)이고 다음 프레임에 다시 해 본다. 창이 CloseModal 없이 빠지면(`onRemoved`) 잊고, 작업이 남아 있으면 다음 프레임에 다시 연다.
   - 내용 `ProgressWindowView`(UE `SSlowTaskWidget`): StrataStyle `Strata.ProgressWindow.*` — 바탕 Header, 여백 24, 폭 600, 주 막대 12, 보조 막대 3. 작업마다 주 글(`DisplayMessage`, 글자 14, 넘치면 말줄임·툴팁 — UE는 줄바꿈·글자 줄임)과 오른쪽 백분율(Localized "{Percent}%", 간격 5, Indeterminate면 접음 — UE는 늘 보이지만 0%는 틀린 값), 아래 5에 주 막대, 위 24에 보조 글(흐린 전경색)·아래 4에 보조 막대(하위 작업이 없으면 접음), 취소 가능하면 위 7에 가운데 Cancel. 작업 사이 24. 작업 id 차례·취소 가능 여부가 같으면 값만 바꾸고, 다르면 다시 짓는다.
   - Cancel → `ProgressHub::RequestCancel(id)`(실패하면 Warning), 요청 뒤 단추 꺼짐. 창 닫기 요청(X·Alt+F4)은 아직 요청하지 않은 취소 가능한 작업을 모두 Cancel하고, 그런 작업이 없으면 무시한다. 작업이 모두 끝나면 `CloseModalWindow`.
6. **UI 펌프(ST5f4).** `ShellProgress::AttachWindows`(창 집합을 만든 뒤 — UI 스레드)가 `SetUiPump({.pump = PumpFromHub, .context = this})`, `DetachWindows`가 `ClearUiPump`한다(등록 실패는 Warning). 펌프 `PumpUi`는 `Pull` 뒤 `UiWindowSet::PumpModalFrame()`(UiToolkit 33.17절 개정 8)을 부른다: 모달 프레임 갱신 hook(UiToolkit 33.17절 3 `SetModalFrameUpdate` — 개정 8. 셸은 `SyncWindow`(진행 창 열기·닫기)만 건다. 프레임 갱신 hook의 창 Tick·원천 감시·자동 저장은 막는 작업 안에서 다시 돌면 재진입이라 부르지 않는다 — UE 슬로 작업도 Slate Tick만 돈다) → 맨 위 모달이 없으면(modal 지연 전) 아무 일도 없다 — 1초 안에 끝나는 막는 작업은 화면을 건드리지 않는다 → OS 메시지 → 맨 위 모달만 입력·배치·그리기, 막힌 창은 사용자 입력을 버리고 그리지 않는다(설계 개정: 처음 정한 "다른 창은 그리기만"은 막는 작업이 그 창의 입력 처리 안에서 돌 때 바깥 호출이 쥔 입력 배열을 바꿔 위험하다 — OS 합성기가 마지막 그림을 유지). 재진입·바로 그리기·시스템 모달 안이면 아무 일도 없다. 맨 위 모달이 지금 자기 입력 처리 중이면(그 모달의 단추 콜백 안에서 막는 작업이 돎) 그 창은 이번 프레임에 갱신하지 않는다(개정 8). 모달 프레임 오류는 처음 한 번 Warning.
7. **Element Tree 패널(ST5f5).** 창 콤보는 `UiWindowSet`의 창 목록(주 창·떠 있는 독 창·모달 창 — 제목으로 보임)이다. Refresh가 고른 창 루트부터 깊이 우선으로 행을 만든다(행 = 요소 약한 참조·깊이·형식 이름·보이기·원하는 크기·geometry). 행 수 상한 `ElementTreeMaxRows` 100000(넘으면 자르고 Warning — 무한 트리 방지). 요소가 사라진 행은 세부에 "(released)"만 보인다. 셸 명령 집합 MainFrame에 `OpenElementTree`(Ctrl+Shift+W)와 Window 메뉴 항목을 더한다.
   - 창 목록: UiToolkit 33.18절 `UiWindowSet::CollectWindows`(개정 9 — 새 기반, 주 창 먼저). 콤보(`TextComboBox`)의 글은 창 제목이고, 비어 있으면 Loc "(untitled window)"다(패널 문구는 모두 `Loc("ElementTree.*")`, 패널 이름은 `Loc("Shell.Panel.ElementTree.Name", "Element Tree")`). Refresh가 창 목록을 다시 모으고, 고른 창(주소로만 비교 — 참조하지 않는다)이 없어졌으면 주 창으로 간다. 콤보에서 고르면 그 창으로 Refresh한다.
   - 뜨기(`ElementTreeSource::Capture(root)`): 고른 창 Application 루트(`GetRoot`)부터 명시 stack 깊이 우선 전위로 소유 자식 전부(`ChildRefAt` — UE 기본 AllChildren)를 행으로 만든다. 행 `ElementTreeEntry`: 요소 약한 참조·형식 이름(`GetType().name` — 정적 저장소)·깊이·부모 행·자식 수·보이기·원하는 크기(`GetDesiredSize`)·창 좌표 위치(`GetGeometry().render` 이동)·크기(`geometry.size`). 키는 행 번호 + 1. 상한을 넘으면 그 뒤를 버리고 Warning "The element tree has more than {Max} elements; the rest are not listed". 뜬 뒤 루트를 펼친다(UE와 같다).
   - 열(`HeaderRow`): Element(채움 — 펼침 화살표·선 + 형식 이름), Visibility(고정 150 — "SelfHitTestInvisible"이 들어가게)·Desired Size·Position·Size(고정 110), 칸 글은 칸 경계에서 자른다. 위치·크기 글은 Localized "{X}, {Y}"·"{X} × {Y}"(정수로 반올림 — 실수 인자는 언어 숫자 표기). 보이기 글은 enum 이름(UE `EVisibility::ToString`처럼 번역하지 않는다).
   - 세부(트리 아래 글): 고른 행 하나의 형식 계보(`ElementType` 부모 사슬 — "TextLabel > Element"), 위치·크기, 자식 수(Localized "{Lineage}  ·  Position {Position}  ·  Size {Size}  ·  Children {Count}"). 요소가 이미 사라졌으면 "(released)"만, 고른 행이 없으면 빈 글이다. 계보 글을 만들지 못하면(할당 실패) 자기 형식 이름만 보이고 Warning이다(개정 8).
   - 명령: `Strata.MainFrame`에 `MainFrameOpenElementTreeCommand`(id 2, "Open Element Tree", "Opens the Element Tree", Ctrl+Shift+W — UE `FMainFrameCommands::OpenWidgetReflector`)를 더한다. `ShellElementTree`가 그 명령을 매핑한 창 단위 목록을 만들어 주 창 Application(`AddWindowCommands` — 레벨 목록과 따로)과 메뉴 막대 명령 목록에 단다. 실행은 `PanelRegistry::Open(ElementTreePanelId)`(실패 Warning). Window 메뉴 항목은 패널 목록 동적 묶음이 이미 보인다(기본 배치에는 없다 — Keyboard Shortcuts와 같다).
   - 실시간이 아니다: Refresh 단추·창 바꿈 때만 다시 뜬다. 다시 뜨면 키가 행 번호라 펼침·고름이 풀린다(펼침 유지·실시간 추적은 후속).
8. **고르기·강조(ST5f6).** Pick을 누르면 모든 셸 창 Application의 입력 전처리기(UiToolkit 44.2절 `AddInputPreprocessor` — 새 기반, 없어서 더한다)에 고르기 상태를 건다: 포인터 이동은 그 위치 `HitTest` 요소를 강조, 누름은 그 요소를 트리에서 골라(트리를 다시 뜨고 조상을 펼침) 고르기를 끝낸다, Esc는 끝낸다. 고르기 중 누름·키는 그 창 요소로 가지 않는다. 강조는 UiToolkit 44.3절 `Application::SetDebugHighlight(WeakPtr<Element>)`(새 기반 — 그 요소를 anchor로 한 닫히지 않는 팝업 층이 지금 geometry에 테두리 한 겹, 입력 없음)다. 고르기를 멈추면 고른 행의 요소를 강조로 남긴다.
   - 고르기 상태(`ElementTreePicker`): `Start`가 그때 모은 셸 창마다(`CollectWindows`) 전처리기 하나를 단다(뒤에 연 창은 고르기 대상이 아니다). 포인터 Move는 그 창 `HitTest` 요소를 넘기고 소비하지 않는다(hover는 그대로). Down은 그 요소를 고른 뒤 그 포인터의 Up(또는 Cancel)까지 기다려 Up을 소비하고 전처리기를 뗀다(누른 자리 단추가 놓음으로 눌리지 않게 — 그 사이 다른 Down이 오면 기다림을 끝내고 그 사건은 지나간다). 키는 모두 소비하고 Esc KeyDown은 고르기를 끝낸다. 휠·Cancel은 지나간다. `Stop`은 다시 모은 창 목록에 남은 창에서만 뗀다(주소 비교). 본체 소멸자가 `Stop`을 부른다.
   - 강조 주인은 본체다: 고르기 중 Move는 hover 요소, 그 밖에는 고른 행 요소를 그 창에 강조한다. 강조한 창이 바뀌면 앞 창(아직 있으면)의 강조를 지운다. 고른 행이 없거나 요소가 사라졌으면 지운다. 본체 소멸 때 지운다.
   - 고름: 그 창을 뜬 창으로 하고 Refresh(트리를 다시 뜸), 그 요소의 행을 찾아 조상 행을 펼치고 그 행을 골라 보이게 스크롤한다(`FindIndex`·`ScrollIndexIntoView`). 행이 없으면 Warning이다 — 상한으로 잘렸으면 "more than {Max} elements", 아니면 창 루트에서 닿지 않는 요소("not reachable from the window root" — 개정 8).
   - Pick 단추는 Refresh 뒤에 있고 고르기 중에는 글이 "Picking (Esc to stop)"이다(툴팁 "Picks the element under the next press in a shell window"). 다시 누르면 멈추지만 고르기 중 누름은 고름이 되므로 실제로는 Esc로 멈춘다(UE와 같다).

### 28.6 시험

- EditorTests ST5f1: `ProgressDisplayModel`에 손으로 만든 스냅샷을 넣는다 — 지연 전 숨김·지연 뒤 보임, "(+N more)" 글, 평균 비율, 모두 Indeterminate면 marquee, 하위 작업은 세지 않음, Hidden 무시, Failed·Abandoned End만 실패 알림(Succeeded·Cancelled 없음, 하위 작업 End 없음), 유실 사건 Warning.
- 셸 self-test ST5f1: 진짜 hub에 Background 작업을 열어 `Pull` 뒤 모델이 그 작업을 본다(지연 전이라 영역 숨김 — 시간 의존 없이), `Finish(Failed)` 뒤 `Pull`이 알림을 하나 늘리고 Fail 상태다. 상태 표시줄 영역은 모델 요약을 직접 주어(지연 지난 시각) 보이고 글이 맞는지 본다.
- EditorTests ST5f2: 펼침 목록 줄은 지연 전에도 최상위 Background 작업만(하위·Hidden·Blocking 없음), 취소 가능·취소 요청·marquee가 옮겨지고, 문구 없는 작업은 줄 문구가 비며, 작업이 끝나면 줄이 빠진다.
- 셸 self-test ST5f2: 진짜 hub에 취소 가능한 Background 작업(문구 "Reading files")을 열고 영역을 보인 채 목록을 연다 — 그 작업 줄이 있고 Cancel이 켜져 있다, 목록 캡처(StatusBarProgressList.ppm), Cancel → 작업 token 취소됨, 다음 Pull에서 단추 꺼짐, `Finish(Cancelled)` 뒤 Pull에서 목록 닫힘·알림 없음.
- EditorTests ST5f3: 진행 창 항목 규칙 — 자기 modal 지연 전에는 없고 지난 뒤 들어감, 한 번 들어가면 시각이 되돌아가도 남음, 끝나면 빠지고 같은 id가 다시 오면 지연을 다시 잼, 보조 막대 = 시작 순 첫 하위 작업, 지연 0·음수는 바로, 하위 작업이 없으면 보조 없음, 취소 요청 옮김, Background·하위 작업은 항목이 아니고 Blocking은 상태 표시줄 줄이 아님.
- UiToolkit 시험 ST5f3: 프레임 갱신 hook(33.16절 — 모달 시험·OS 파일 끌기 시험).
- 셸 self-test ST5f3: 진짜 hub에 지연 0인 취소 가능한 Blocking 작업(문구 "Saving packages")과 하위 작업(비율 0.5)을 열고 프레임을 돌면 진행 창이 열려 맨 위 모달이고 그 작업·보조 막대·Cancel이 보인다, 창 캡처(ProgressWindow.ppm), Cancel → 작업 token 취소됨, 다음 프레임에 단추 꺼짐, `Finish(Cancelled)` 뒤 창 닫힘·알림 없음.
- UiToolkit 시험 ST5f4: 모달 프레임이 맨 위 모달 창에만 입력을 보내고(주 창 누름은 모달이 닫힌 뒤에도 오지 않음), 모달이 없거나 재진입 때 아무 일도 하지 않으며, 주 창 단추 콜백(Step 안) 안에서 프레임 갱신이 연 모달이 모달 프레임으로 보인다(가짜 창).
- 셸 self-test ST5f4: 셸이 hub UI 펌프로 등록돼 있다. 지연 0인 취소 가능한 Blocking 작업 동안 Step 없이 `PumpUi`만으로(hub 간격 시계 대신 직접 — 시간 의존 없음) 진행 창이 열려 맨 위 모달이 되고, Cancel → token 취소, 다음 펌프에 단추 꺼짐, 작업이 끝나면 펌프가 창을 닫는다.
- 셸 self-test ST5f5: Ctrl+Shift+W(창 단위 목록 Process)로 Element Tree를 열고 Refresh하면 첫 행이 주 창 루트(형식·요소)이고, 상태 표시줄 글 레이블 행과 패널 자신의 본체 행이 있으며, 상태 표시줄 행을 고르면 세부 글이 생긴다. 모두 펼친 캡처(ElementTree.ppm), 탭을 닫으면 본체가 사라진다. ST5f6: Pick 뒤 주 창 Application에 상태 표시줄 글 가운데 Move를 넣으면 그 점 `HitTest` 요소가 강조되고 고르기가 이어진다, Down을 넣으면 그 요소 행이 골라지고(세부 글) Down이 소비되며 고르기가 끝나고 Up도 소비되어 전처리기가 떨어진다, 강조는 남는다. 고른 채 캡처(ElementTreePick.ppm — 상태 표시줄 줄 테두리, 그 행이 펼쳐져 보임). 다시 Pick 뒤 Esc KeyDown은 소비되고 고르기를 끝낸다. 탭을 닫으면 강조가 지워진다.
- UiToolkit 시험 ST5f 리뷰(개정 8): 모달 프레임은 프레임 갱신 hook을 부르지 않고 모달 프레임 갱신 hook만 부른다(`UiWindowHost_ModalFrameOpensFromFrameUpdateInsideStep`), 모달 단추 콜백(Step 갱신 중) 안의 모달 프레임은 그 모달을 갱신하지 않는다(`UiWindowHost_ModalFrameSkipsTheModalBeingUpdated`).
- snapshot: 상태 표시줄은 작업이 없으면 같다. Element Tree·진행 창은 별도 캡처를 직접 본다.

### 28.7 한계와 후속

- 진행 창 보조 막대는 하위 작업 하나만 보인다(UE와 같다). 깊이별 문구 줄 전부는 보이지 않는다.
- 상태 표시줄 비율은 작업마다 같은 몫의 평균이다(UE는 작업량 합 — Rocks 작업은 공통 작업량 단위가 없다).
- 다른 프로세스 자식(`ChildProgressReader`)의 진행은 hub에 하위 작업으로 들어오므로 따로 할 일이 없다.
- Element Tree: 실시간 추적·무효화 사유·hit grid·이벤트 기록·스냅샷 저장(UE 탭들)은 후속이다. Painted 고르기(그린 요소 기준)도 후속이다. 강조 층(`DebugHighlightLayer`)은 루트 팝업 층이라 트리에 한 행으로 보인다(감추지 않는다). 고르기 시작 뒤 연 창은 고르기 대상이 아니다.
- 시험 공백(교차검증 참고 — 자동 시험 없이 코드 리뷰·사람 확인으로 둔다, 후속): `ElementTreeSource` 상한 자르기(10만 요소 트리), 세부의 "(released)" 글, 다른 셸 창에서의 고르기 Down, 진행 창 X 닫기(취소 가능한 작업 모두 Cancel), 실패 알림 Dismiss 단추 누름.
- 대기 작업 합계(STD104), 설정 화면·자동 저장 복구(STD106).

### 28.8 단계

| 단계 | 내용 | 검증 |
|---|---|---|
| ST5f1 | Strata 호스트 hub(STD98), `ProgressDisplayModel`·`ShellProgress`(STD99), 상태 표시줄 진행 영역(STD100), 실패 알림(STD101), ProgressReporting 9.4절 개정 | EditorTests, self-test, snapshot 같음 |
| ST5f2 | 진행 영역 펼침 목록(작업마다 막대·취소) | self-test(목록 열고 Cancel) |
| ST5f3 | 진행 창(STD102) — 다른 스레드 Blocking 작업 | EditorTests, self-test, 진행 창 캡처 |
| ST5f4 | UiToolkit 모달 프레임 + UI 펌프(STD103) — UI 스레드 Blocking 작업 | UiToolkit 시험, self-test |
| ST5f5 | Element Tree 패널·명령(STD105) | self-test, 캡처 |
| ST5f6 | 고르기·진단 강조(UiToolkit `SetDebugHighlight`) | UiToolkit 시험, self-test, 캡처 |
| (막힘) | 설정 화면(ST6 뒤), 자동 저장 복구(자동 저장 뒤) — STD106 | — |

### 28.9 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 1 | 2026-12-10 | 설계: 확인한 사실(UE `FFeedbackContextEditor`·`SSlowTaskWidget`·`UStatusBarSubsystem`·Widget Reflector, Rocks hub·스냅샷·셸 상태 표시줄), STD98–STD106, 구조·세부·시험·한계, 단계 ST5f1–ST5f6 |
| 2 | 2026-12-10 | ST5f1 구현: Main `StrataProgressHub`(시작 화면 앞 켜기·셸 뒤 끄기), `ProgressDisplayModel`(사건·행으로 최상위 작업 추적, 실패 끝 목록, 상태 표시줄 요약), `ShellProgress`(백그라운드 갱신에서 Pull — 요약이 바뀐 때만 옮김, 실패 알림 Dismiss 단추), `StatusBarProgressArea`(글 2 : 막대 1, 말줄임·툴팁), StrataStyle 진행 치수 셋, 28.5절 2·3 정정(시각 인자 없음, 서식은 Localized `ProgressMoreFormatText`), EditorTests `ProgressDisplayModel_*` 6, self-test 진행 검사와 StatusBarProgress.ppm 캡처 |
| 3 | 2026-12-10 | ST5f2 구현: 진행 영역 `MenuAnchor`, `StatusBarProgressList`(메뉴 바탕, 작업마다 제목·문구·막대·Cancel), 모델 `BackgroundTasks()` 줄(제목으로 대체된 문구는 비움), `ShellProgress` 목록 공급·`CancelTask`, ShellText `ProgressCancel`, 28.5절 4·28.6절 구체화, EditorTests 1 더함(7), self-test 목록 검사와 StatusBarProgressList.ppm 캡처 |
| 4 | 2026-12-10 | ST5f3 구현: 모델 `WindowItems()`(자기 modal 지연·한 번 들어가면 남음·첫 하위 작업 보조), `ProgressWindowView`(UE `SSlowTaskWidget` 치수 — StrataStyle `Strata.ProgressWindow.*`, 백분율 Localized 서식), `ShellProgress::SyncWindow`(프레임 갱신에서 열기·고치기·닫기, 끌기 중 미룸, 팝업 닫고 열기, X는 모두 Cancel), UiToolkit 33.16절 `UiWindowSet::SetFrameUpdate`(개정 7), ShellText `ProgressWindowTitle`, 28.5절 5·28.6절 구체화(팝업은 미루지 않고 닫음으로 정정), EditorTests 2 더함(9), self-test 진행 창 검사와 ProgressWindow.ppm 캡처 |
| 5 | 2026-12-10 | ST5f4 구현: UiToolkit 33.17절 `UiWindowSet::PumpModalFrame`(개정 8 — 프레임 갱신 hook 뒤 맨 위 모달만 입력·그리기, 막힌 창은 사용자 입력 버림·창 상태 이벤트는 다음 Step, 재진입·바로 그리기·시스템 모달 안은 아무 일 없음), `ShellProgress` UI 펌프(`AttachWindows`의 `SetUiPump`, `PumpUi`), 28.5절 6 정정(막힌 창은 그리지 않음), UiWindowHost 시험 2, self-test UI 펌프 검사 |
| 6 | 2026-12-10 | ST5f5 구현: UiToolkit 33.18절 `UiWindowSet::CollectWindows`(개정 9 — 주 창 먼저), `ElementTreeSource`(명시 stack 전위 뜨기·자식 목록·상한 Warning)·`ElementTreeEntry`·`ElementTreeRow`(열 머리 칸)·`ElementTreeView`(창 콤보·Refresh·열 머리·트리·세부)·`ElementTreeText`(Loc 서식), `ShellElementTree`(패널 등록·창 단위 명령 목록), `Strata.MainFrame` Open Element Tree(Ctrl+Shift+W), ShellText `ElementTreeName`, 28.5절 7 구체화(문구는 Loc, Visibility 열 150·칸 자르기), UiWindowHost 시험 1, self-test Element Tree 검사와 ElementTree.ppm 캡처 |
| 8 | 2026-12-12 | ST5f 교차검증 반영: UiToolkit 33.17절 3(개정 13 — `SetModalFrameUpdate`, 갱신 중인 모달 건너뜀), 셸은 모달 프레임에서 `SyncWindow`만, 요소 트리 계보 실패·고르기 실패 원인 Warning, 28.5절 2 Warning 문구를 코드에 맞춤, 28.6절 UiWindowHost 시험 1 더함, 28.7절 시험 공백 |
| 7 | 2026-12-11 | ST5f6 구현: `ElementTreePicker`(셸 창마다 입력 전처리기 — Move 강조·Down 고름과 그 Up 소비·키 소비·Esc 멈춤, 남은 창에서만 떼기), `ElementTreeView` Pick 단추("Picking (Esc to stop)" 글)·고름(뜬 창 바꿈·조상 펼침·스크롤)·강조 주인(고르기 중 hover, 그 밖에는 고른 행, 소멸 때 지움), UiToolkit 44장 `SetDebugHighlight` 소비, UiToolkit 33.18절 3(개정 10 — 창 빼기는 slot에서 꺼낸 뒤 부숨, 소멸 중인 창은 창 목록에 없음), 28.5절 8·28.6절 구체화, UiWindowHost 시험 1, self-test 고르기 검사와 ElementTreePick.ppm 캡처 |
| 10 | 2027-01-03 | 진행 영역과 펼침 목록의 줄을 UE `SStatusBarProgressWidget`의 두 줄 배치로 바꿈(`StatusBarProgressLine`, 퍼센트는 비율을 모르는 작업에서 접음). 상태 글은 알릴 것이 없으면 빈칸이다(UE, "Ready" 제거) |
| 9 | 2026-12-24 | 진행 영역 펼침 목록이 상태 표시줄과 창 테두리를 덮지 않는다: 영역이 줄 높이를 채우고 `AboveRight`·틈 2로 연다(28.5절 4) |
