## 21. 로그 패널(ST5b 상세 설계)

ST5b(09장)의 기준이다. 셸의 Output Log 자리 패널(16.3절 4)을 실제 로그 보기로 바꾼다. 상태: 개정 2(2026-12-08 — ST5b 리뷰 반영). 개정 1(설계와 ST5b1 구현).

### 21.1 확인한 사실

| 사실 | 근거 | 설계에 주는 영향 |
|---|---|---|
| 로그 보기 부품 `OutputLog`(검색·Filters 메뉴 — 수준 묶음·분류, Mono 줄 목록, 경고·오류 색, 고르기·복사·Clear Log, 선택적 콘솔 입력)와 최근 로그 고리 `RingLogSink`(어느 스레드에서나 Write·Read, 판으로 다시 읽기)가 있다. 부품은 0.2초마다 판이 바뀌었을 때만 다시 읽는다 | `ConsoleUi/OutputLog.h`(2027-01-01에 ToolElements에서 옮김 — [게임 안 콘솔](../GameConsole.ko.md) 2장), `Core/Diagnostics/RingLogSink.h`, UI 툴킷 37장(OL1) | 셸은 연결만 한다(부품을 새로 만들지 않는다) |
| UiDemo는 도구 로그 시스템(`ApplicationContext::ToolLog`)에 고리 sink를 달고 Output Log 탭이 읽는다. 명령 해석(`help`·`clear`·`log`·CVar)은 앱 몫이다 | `Programs/UiDemo/Private/Main.cpp:237-260`, `OutputLogView.h` | Strata도 같은 길. Strata에는 아직 명령 체계가 없다 |
| Strata 호스트는 `ToolLogging::Stderr`라 `ToolLog()`가 설치된 로그 시스템을 준다. 셸 인자 `EditorShellArgs`에는 로그 칸이 없다 | `Programs/RocksStrata/Private/Main.cpp:240-248`, `Launch/Application.h:181-183`, `EditorShellApi/EditorShell.h` | 호스트가 고리 sink를 만들어 셸에 넘긴다 |
| `LogSystem::Flush`는 그때까지 넣은 기록이 sink에 닿을 때까지 기다린다(sink 콜백 밖) | `Core/Diagnostics/LogSystem.h:249` | self-test가 결정적으로 줄을 확인한다(시간 기다림 없음) |
| UE는 Output Log 모듈이 시작할 때 `FOutputLogHistory`를 `GLog`에 달아 그 뒤 모든 줄을 모은다 | UE 5.8.4 `OutputLogModule.cpp`(`FOutputLogHistory`) | 고리를 가능한 한 일찍 단다 — 호스트 `Run` 맨 앞 |

### 21.2 결정

| ID | 결정 | 대안 | 상태 |
|---|---|---|---|
| STD38 | **호스트가 고리를 단다.** 호스트 `Run` 맨 앞에서 `RingLogSink`(최근 `StrataOutputLogCapacity` 10000건)를 만들어 도구 로그에 달고, `EditorShellArgs`의 `logs`(로그 시스템)·`logSink`(고리)로 넘긴다. `Run`이 끝나면 뗀다. 셰이더 호스트·backend·셸 모듈 적재 로그도 패널에 보인다 | 셸 `RunShell`에서 단다 — 부트 로그가 빠진다 | 확정(권장안) |
| STD39 | **패널 내용은 `OutputLog` 부품.** 셸 Output Log 패널(`OutputLog` ID 그대로)이 고리를 읽는 `OutputLog`다. 콘솔 입력 줄은 두지 않는다(명령 체계는 ST5d 전역 명령·CVar 연결 뒤 — 입력 줄만 있고 실행할 것이 없는 상태를 만들지 않는다) | UiDemo처럼 `help`·`log`만 두는 입력 줄 — 에디터 명령과 겹친다 | 확정(권장안) |
| STD40 | **고리가 없으면 안내 패널.** 호스트가 고리를 주지 못하면(도구 로그 시작 실패·할당 실패) 셸은 Warning을 남기고 Output Log 패널을 안내 글자("Log output is not available in this run.")로 연다(조용히 빈 목록을 보이지 않는다) | 셸이 시작을 거부 — 로그 보기가 없다고 에디터를 못 쓰게 할 까닭이 없다 | 확정(권장안) |

### 21.3 연결

1. `EditorShellArgs`(EditorShellApi): `LogSystem* logs`, `SharedPtr<RingLogSink> logSink`(둘 다 없을 수 있다 — 함께 있거나 함께 없다. 일부만이면 `RunShell`이 `InvalidArguments`).
2. 호스트 `Run`: `ToolLog()`가 있으면 고리를 만들고 `AddSink`, 범위 끝에서 `RemoveSink`. 실패는 Warning이고 두 칸을 비운 채 셸을 부른다. `RemoveSink`가 실패하면(출력 스레드가 sink에서 돌아오지 않음 — Busy) Error를 남기고 고리를 일부러 놓지 않는다(등록된 채 부수면 Fatal — 프로세스 끝까지 둔다).
3. 셸 `RegisterShellPanels`: 고리가 있으면 Output Log 패널 내용 함수가 `OutputLog`를 만든다(셸 글꼴의 `FontTextShaper`, 클립보드 `platform::ReadClipboardText`·`WriteClipboardText`). 만든 부품은 `ShellOutputLog`가 약한 참조로 기억한다(self-test가 읽는다 — 탭을 닫으면 부품이 사라진다). 고리가 없으면 STD40 안내 패널이다.
4. 기본 배치(20.9절 STD157로 바뀜 — 지금은 레벨 뷰포트 자리 아래): Tool Parts 위, Output Log 아래(높이 30% — UE 기본 배치처럼 로그는 아래 따로). 한 묶음 탭이면 Output Log가 가려 처음에 보이지 않는다. 기본 배치가 바뀌므로 `ShellLayoutVersion`을 2로 올린다(20장 STD32 — 저장된 판 1 배치는 기본 배치로 돌아간다). 기본 배치를 만들려고 `PanelRegistry::Dock`(등록 패널을 다른 패널 옆에 붙임)을 더한다.
5. 셸 문자열: `Panel.OutputLog.Unavailable`("Log output is not available in this run."). 앞의 자리 안내 `Panel.OutputLog.Hint`는 지운다.

### 21.4 시험

- self-test(16.6절 검사에 더함): 호스트가 준 고리가 있다, Output Log 패널 내용이 `OutputLog`다, 표지 Info 로그(`Shell self-test log marker`)를 남기고 `logs->Flush()` 뒤 `Refresh`하면 그 줄이 보이는 줄에 있다, 그 줄의 수준이 Info다.
- 부품 자체(거르기·검색·복사)는 ToolElements 시험(UI 툴킷 37장)이 본다 — 셸은 다시 시험하지 않는다.

### 21.5 한계와 후속

- 호스트 `Run` 전의 로그(Launch·모듈 로더 시작)는 고리에 없다(stderr·로그 파일에는 있다).
- 거르기·검색 상태는 저장하지 않는다(UE는 Output Log 설정에 둔다). 설정 화면(ST5f) 때 사용자 설정으로 더한다.
- 콘솔 입력은 ST5d(전역 명령) 또는 CVar 연결 뒤다.

### 21.6 단계

| 단계 | 내용 | 완료 기준 |
|---|---|---|
| ST5b1 | `EditorShellArgs` 로그 칸, 호스트 고리, 셸 Output Log 패널 `OutputLog`, 안내 패널, 기본 배치(Output Log 아래 — 판 2), `PanelRegistry::Dock`, self-test 로그 검사 | `RocksStrata --self-test`, EditorTests 빌드 |

### 21.8 UE Output Log와 맞춤(개정 3)

- 줄 글자는 UE `FOutputDeviceHelper::AppendFormatLogLine`(68–95행)과 같은 `분류: 수준: 글`이다. 수준은 Info(UE Log)가 아닐 때만 붙는다.
- 위 줄의 차례와 폭은 UE `SOutputLog` 1336–1427행과 같다: 검색 상자(남는 폭의 몫 0.65), Filters, 빈칸(1), Dock in Layout(1, 오른쪽 정렬), Settings. Filters와 Settings는 아래 화살표가 있는 단순 콤보다. 위 줄의 위 여백 4, 목록 안 여백 (8, 3, 8, 4), 입력 줄은 목록에 붙는다.
- Settings 메뉴: `Timestamp Mode: {Mode}` 하위 메뉴(None, UTC, Time since application start, Local time)와 `Clear on Tryout`. 시각은 UE와 같은 모양이고 둘째 대괄호는 프레임 번호의 끝 세 자리다. UE와 달리 이미 있는 줄에도 바로 붙는다.
- 수준과 분류 거르기, 시각, Clear on Tryout은 사용자 설정 `OutputLogSettings`(`Editor.OutputLog`)에 남는다. 꺼 둔 분류는 로그가 아직 오지 않았어도 기억한다. 검색 글자는 남기지 않는다(다시 켰을 때 로그가 비어 보이는 까닭을 알기 어렵다).
- 아직 없는 UE 항목: Enable Word Wrapping(목록의 행 높이가 고정이다), Open Source Location·Open In External Editor·Show Log File in Explorer(에디터가 로그 파일을 쓰지 않는다 — `ToolLogging::Stderr`), Timecode(엔진에 타임코드가 없다), 분류 강조.

### 21.7 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 4 | 2027-01-03 | 독 탭의 입력 줄 앞에 상태 표시줄과 같은 실행기 콤보 "Cmd"를 둔다. 두 입력 상자의 글꼴은 로그와 같은 Mono 9다. 행 메뉴의 분류 강조와 검색 글자 강조는 UiToolkit 37.3절이다 |
| 3 | 2027-01-03 | 21.8절: 줄 글자, 위 줄 배치, Settings 메뉴, 거르기 기억. 21.5절의 "거르기는 저장하지 않는다"를 바꾼다 |
| 2 | 2026-12-08 | ST5b 리뷰 반영(권장 1·참고 1): Output Log 재료를 등록부보다 먼저 만듦(내용 함수가 날 포인터로 쥠), `RemoveSink` 실패 시 Error·고리 유지 |
| 1 | 2026-12-08 | 설계(STD38–STD40)와 ST5b1 |
