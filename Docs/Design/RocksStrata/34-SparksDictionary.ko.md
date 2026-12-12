## 34. Sparks 리터럴 사전 내보내기(ST13a 상세 설계)

[목차](README.ko.md)

### 34.1 목적과 출처

- Sparks 컴파일러·언어 서버는 `Tag`·`Action`·`CVar` 리터럴을 `--schema` 폴더의 `*.sparkdict.json`과 대조한다([ScriptRuntime 24장](../ScriptRuntime/24-EI5h.ko.md) 28.2절 h-D1·h-D2).
- 사전 파일은 Developer 모듈 `SparksDictionaryExport`의 `ExportSparksDictionary`가 쓴다(같은 장 28.6절 h2-D3). Sandbox는 `--export-sparks-dictionary`로 부른다(h2-D4).
- Strata는 에디터 시작 때와 사전 원천이 바뀔 때 같은 함수로 프로젝트의 사전 폴더에 쓴다(h2-D5). 이 장이 그 연결이다.
- UE에는 같은 기능이 없다. 가까운 것은 GameplayTags 편집기가 태그 원천 변경을 다시 읽는 것이다(`GameplayTagsManager` — ini 원천을 다시 읽고 사전을 다시 만든다).

### 34.2 결정

| 번호 | 결정 |
|---|---|
| STD170 | **원천은 Strata가 직접 짓는다.** Strata는 엔진·GameInstance를 띄우지 않으므로 엔진이 쓰는 같은 원천으로 사전을 짓는다. 태그는 등록된 C++ 선언(`TryAddRegisteredNatives`)과 `<엔진>/Config/Tags`·`<프로젝트>/Config/Tags`다([TagDictionary](../TagDictionary.ko.md) 7절의 엔진·프로젝트 원천 폴더). 액션은 `<엔진>/Config/InputActions`·`<프로젝트>/Config/InputActions`다([InputActions](../InputActions/08-ActionNames.ko.md) 8.5절). CVar는 호스트 설정 문맥이다. 엔진 전용 실행은 엔진 폴더 하나다(같은 폴더를 두 번 읽지 않는다). |
| STD171 | **파일 자리는 `<Intermediate>/Sparks/Project.sparkdict.json`이다.** `ProjectLayout::IntermediateDirectory()` 아래다(엔진 전용이면 엔진 Intermediate). 빌드 출력 `Metadata`(binding schema 폴더)는 엔진 빌드가 여러 프로젝트에 같이 쓰므로 프로젝트 태그를 넣지 않는다. 언어 서버에는 사용자가 이 폴더를 `sparks.server.schemas`에 더한다(Strata가 자동으로 넘기지 않는다 — 작업 공간 설정 파일(`SparksWorkspace.json5`)이 자리를 알리는 것은 SparksTools 13절 후속). 주의: 같은 종류 절이 schema 묶음의 두 파일에 있으면 S1121로 두 사전이 다 버려진다(h-D1) — Sandbox `--export-sparks-dictionary` 출력과 이 파일을 한 schema 묶음에 같이 넣지 않는다. |
| STD172 | **시기는 시작과 원천 바뀜이다.** 셸이 모든 기능 모듈을 올린 뒤(CVar가 다 등록된 뒤) 한 번 쓴다. 그 뒤로는 원천 폴더를 감시해 바뀌면 다시 쓴다. CVar 목록은 쓸 때마다 설정 문맥에서 다시 열거한다(Strata 기능 모듈은 시작 뒤 Freeze라 실제로는 바뀌지 않는다 — CVar만 바뀌어서는 다시 쓰지 않는다). |
| STD173 | **감시는 `platform::DirectoryWatcher`다.** 엔진·프로젝트 `Config` 폴더를 하위까지 감시한다. 경로(Renamed는 옛 경로도)가 `Tags`·`InputActions`이거나 그 아래면 원천 바뀜이다. Overflow는 그 경로가 원천을 덮을 때(빈 경로 — 루트 전체, 원천의 조상·원천 자신·그 아래)만, RootRemoved는 늘 원천 바뀜이다(RootRemoved는 감시를 닫고 Warning). 저장 한 번이 여러 이벤트로 오므로 마지막 바뀜 뒤 0.5초(`SparksDictionaryRefreshDelaySeconds`)가 지나면 한 번 다시 쓴다. 바뀜이 끊이지 않아도 첫 바뀜 뒤 2초(`SparksDictionaryRefreshMaxWaitSeconds`)가 지나면 쓴다(Poll 실패가 이어지는 경우 포함 — 사전이 멈추지 않는다). Poll 실패는 원천 바뀜으로 보고 실패가 이어지는 동안 감시마다 Warning 한 번이다(성공하면 풀린다). 감시를 열지 못하면 Warning이고, 시작 때 쓴 사전으로 계속한다. 실제 반영은 지연에 셸 유휴 대기 상한(`UiWindowSet` 1초)이 더해질 수 있다. |
| STD174 | **실패해도 깨진 사전을 쓰지 않는다.** 원천 오류(빌더 InvalidArgument)는 Warning과 빌더 보고이고 파일은 그대로 둔다. 컴파일러는 지난 사전을 계속 본다. 원천이 다시 바뀔 때까지 기다린다. 그 밖의 실패(원천 읽기 IO 오류·파일 쓰기 실패 — 다른 프로세스가 파일을 쥐고 있는 경우)도 Warning이고 지연 뒤 `SparksDictionaryRetryLimit`(5)번까지 다시 해 본다. 그래도 안 되면 Warning 한 번 뒤 원천이 바뀔 때까지 기다린다. 쓴 뒤 디스크 비우기 실패(`notDurable`)는 보지 않는다(다음 실행이 다시 쓰는 사본이다). 바뀐 내용이 없으면 다시 쓰지 않는다(`written = false` — Info도 남기지 않는다). 사람 없는 실행(self-test·스냅샷)은 파일을 쓰지 않는다(STD36). self-test는 메모리에 지은 사전 글자를 본다. |

### 34.3 구조

- EditorFramework private `Shell/ShellSparksDictionary`다. 프레임 갱신(`SetFrameUpdate`)이 `Tick(nowSeconds)`를 부른다.
  - `ShellSparksDictionary(allocator, layout, settings)`: 배치(`ProjectLayout`)와 호스트 설정 문맥(null 가능)을 빌린다.
  - `Start(SparksDictionaryOutput)`: 원천 폴더 목록을 정한다. `Text`는 메모리 글자만(사람 없는 실행), `File`은 처음 쓰고 표시 뒤 다시 쓰되 감시하지 않는다(시험 — 감시 이벤트 도착 시점에 단언이 흔들리지 않게), `WatchedFile`은 감시를 연 뒤 처음 쓴다(사람 실행 — 감시를 먼저 열어 그 사이 바뀜을 놓치지 않는다). 오류: 두 번 부르면 AlreadyExists, 할당 실패. 원천·쓰기 실패는 STD174대로 Warning이다.
  - `MarkStale(nowSeconds)`: 원천이 바뀌었다고 표시한다(감시가 부른다 — 시험도 직접 부른다).
  - `NoteChange(change, nowSeconds)`: 감시 이벤트 하나를 STD173 규칙으로 판정해 표시한다(Poll 콜백·시험).
  - `Tick(nowSeconds)`: 감시 이벤트를 받아 표시하고, 표시 뒤 지연(또는 첫 표시 뒤 최대 대기)이 지났으면 다시 쓴다. 다시 해 보기가 정해졌으면 먼저 표시한다.
  - `WriteText(out)`: 지금 원천으로 사전 글자를 짓는다(self-test·시험).
  - 원천 경로 판정 `IsSparksDictionarySourcePath(path)`(감시 루트 기준 상대 경로 — `Tags`·`InputActions`와 그 아래)는 따로 시험한다.
- EditorFramework 의존에 `SparksDictionaryExport`·`Tags`·`InputActions`를 더한다.
- 한계: 게임 호스트(Sandbox)는 아직 `Config/Tags`·`Config/InputActions`를 원천으로 넘기지 않는다(`EngineConfig::tagDirectories`·`GameInstanceConfig::actionNameDirectories`가 비어 있다). 그래서 Strata 사전에 있는 프로젝트 태그를 게임 실행이 모를 수 있다. 호스트가 같은 폴더를 넘기는 것은 런타임 쪽 후속이다. Strata 사전의 CVar는 에디터 프로세스에 올라온 모듈의 CVar다(에디터 전용 CVar가 섞일 수 있다).

### 34.4 시험

- EditorTests `ShellSparksDictionary_*`:
  - 임시 프로젝트(Config/Tags·Config/InputActions JSON5)에서 Start가 파일을 쓰고 태그·액션 이름이 들어 있다.
  - 원천을 고친 뒤 MarkStale → 지연 전 Tick은 그대로, 지연 뒤 Tick은 다시 쓴다.
  - 원천 오류는 파일을 바꾸지 않는다.
  - 내용이 같으면 다시 쓰지 않는다.
  - `IsSparksDictionarySourcePath` 양성·음성.
  - 엔진·프로젝트 두 원천을 합치고, 엔진 전용 실행은 같은 폴더를 한 번만 읽는다.
  - 감시 이벤트 판정(`NoteChange` — 원천·옛 경로·원천 밖·Overflow 경로·RootRemoved).
  - 표시가 끊이지 않아도 최대 대기에 쓴다.
  - 쓰기가 막히면 한도만큼 다시 해 본 뒤 멈추고, 막힘이 풀린 뒤 원천이 바뀌면 쓴다.
- Strata self-test: `WriteText`가 format·tags·actions·cvars 절을 쓰고 셸 CVar(Name이 아닌 첫 변수) 이름이 들어 있다.

### 34.5 단계

| 단계 | 내용 | 확인 |
|---|---|---|
| ST13a | `ShellSparksDictionary`, 셸 연결, 시험 | EditorTests, Strata self-test |

### 34.6 ST13a 구현 기록(개정 2)

- 셸은 자동 저장 다음에 만든다(`Start(headless ? Text : WatchedFile)`). 시작 오류(할당 실패)는 WindowFailed다.
- 프레임 갱신 delegate는 대상 포인터 묶음(`FrameTargets`) 하나를 담는다. 포인터 일곱 개는 delegate 안 저장소를 넘는다.
- 감시 Poll 실패는 원천 바뀜으로 본다. 다음 Poll이 Overflow부터 보낸다(DirectoryWatcher 계약). 실패가 이어져도 최대 대기가 다시 쓰기를 보장한다(개정 3).
- 원천 경로 비교는 ASCII 대소문자를 가리지 않는다(Windows 파일 이름 규칙 — `StringView::StartsWith` 기본값).
- 시험은 시각을 직접 넘기고(`MarkStale`·`NoteChange`·`Tick(nowSeconds)`) 감시를 열지 않는다(`File`). 개정 2까지는 실제 감시를 열어 감시 이벤트가 Tick 때 늦게 오면(macOS FSEvents 지연) 표시 시각이 밀려 단언이 바뀔 수 있었다 — 교차검증 반영.
  - `ShellSparksDictionary_SourcePathsAreTagsAndInputActions`·`_WritesAndRefreshesAfterTheDelay`·`_HeadlessStartWritesNothing`·`_EngineAndProjectSourcesMerge`·`_WatchChangesMarkOnlySources`·`_ContinuousChangesWaitAtMostTheMaximum`·`_FailedWriteRetriesThenWaitsForSources`
- self-test `CheckSparksDictionary`: 파일을 쓰지 않았고(`WriteCount` 0) 메모리 글자에 format·tags·actions 절과(설정 문맥이 있으면) cvars 절, 셸 CVar 이름 하나가 있다.
- 시험이 없는 것: 실제 감시의 RootRemoved 뒤 닫기·Poll 실패 Warning(플랫폼 감시를 결정적으로 실패시킬 방법이 없다 — 판정은 `NoteChange` 시험이 본다).

### 34.7 개정 이력

| 개정 | 날짜 | 내용 |
|---|---|---|
| 3 | 2026-12-12 | 교차검증 반영: `SparksDictionaryOutput`(시험은 감시 없는 File — 타이밍 의존 제거), `NoteChange`·Overflow 경로 판정, 최대 대기 2초, Poll 실패 Warning, 원천 오류 아닌 실패 다시 해 보기 5번, self-test가 셸 CVar 이름 확인, STD171 언어 서버 설정은 사용자 몫·S1121 주의, STD172 CVar 열거 시기, 34.3절 Start 오류, 시험 넷 더함 |
| 2 | 2026-12-12 | ST13a 구현 기록(34.6절) |
| 1 | 2026-12-12 | 설계: STD170–STD174, 구조·시험·단계 ST13a |
