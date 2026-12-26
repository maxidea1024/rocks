## 35. 스크립트 `Log.*`를 엔진 로그로(개정 410)

[목차](README.ko.md) · VM 언어 함수: [SparksVm 6a절](../SparksVm.ko.md) · 실행 조각 상관: [20.6절 g3-D4](16-EI3g.ko.md)

Sparks `Log.Info`·`Log.Warning`·`Log.Error`·`Log.Debug`와 `Assert`의 실패 메시지를 엔진 로그(Core `Log`)로 보낸다. 지금까지는 VM 실행 기록에만 남아서 엔진에서는 보이지 않았다. 12-EI3b2와 42-LS3의 시험은 그래서 로그 대신 필드 값으로 확인해 왔다.

### 35.1 지금 코드(2026-12-18 확인)

- `VmLibrary::Log`(SparksVm `VmLibrary.cpp`)는 메시지를 `VmExecution`의 기록 버퍼(`logs_`·`logText_`)에 넣는다. 실행 하나에 상한 1 MiB(`VmMaxLogBytes`)가 있고, 넘는 기록은 빠진 수(`DroppedLogs`)로 센다.
- 버퍼는 다음 `Call` 전까지 유효하다(`LogCount`·`LogLevel`·`LogMessage`). 이를 읽는 곳은 SparksTestHost의 `.run` golden(`RunGolden.cpp`)뿐이다. 엔진 host(`ScriptHost`)는 읽지 않는다.
- `Assert` 실패는 `Error` 수준 기록 하나를 남기고 `AssertFailed` fault를 낸다.
- 초기값 캡처 중에는 `Log.*`가 막혀 있다(`VmLibrary::Capturable` — 4장 캡처 중 금지).
- 실행 조각마다 Core 상관 스택에 칸이 있어서(g3-D4), 조각 안의 엔진 로그는 그 instance의 상관 id를 갖는다.
- 위치 정보의 선례는 `VmHost::OnIgnored`(`VmIgnoredSite` — 모듈·함수·주소·줄·열·instance)다.

### 35.2 결정

- **lg-D1 host 가로채기.** `VmHost`에 가상 함수 `bool OnScriptLog(const VmLogSite& site, VmLogLevel level, StringView message)`를 더한다.
  - true면 host가 받은 것이다. 이때 VM은 실행 기록에 남기지 않는다.
  - false면 지금처럼 실행 기록에 남긴다.
  - 기본 구현은 false다. 그래서 단독 VM과 SparksTestHost의 `.run` golden은 바뀌지 않는다.
  - host가 없는 실행(링크에 host 없음)은 기록에만 남긴다.
  - 이 함수 안에서 VM을 다시 부르지 않는다.
  - 1 MiB 상한은 실행 기록 버퍼에만 걸린다. host 경로에는 VM 상한이 없다. 한 실행의 메시지 수는 명령 예산이 이미 묶는다. 출력량은 엔진 로그의 필터·sink가 다룬다.
- **lg-D2 위치(`VmLogSite`).** 들어 있는 것: 모듈(`VmLinkedModule*`), 함수 번호, 함수 첫 단어부터의 주소, 원문 위치(줄·열), instance handle.
  - 위치는 `CALLL` 명령의 위치다. dispatch가 명령 단어 번호를 언어 함수 문맥(`VmLibraryContext::word`)으로 넘긴다.
  - instance는 session 실행 조각의 관찰 문맥(`CurrentViewer` — b2-D7)이다. session 밖이나 instance 없는 호출이면 0이다.
  - frame이 없거나 단어가 위치 표 밖이면, 그 칸은 기본값(모듈 null·번호 없음·줄 0)으로 둔다.
  - `VmLogLevel`과 `VmLogLevelName`은 `Vm.h`에서 `VmHost.h`로 옮긴다(`Vm.h`가 `VmHost.h`를 포함하므로 쓰는 쪽은 그대로다).
- **lg-D3 엔진 기록.** `ScriptHost::OnScriptLog`는 범주 `Sparks`(`LogCategory{"Sparks"}`)에 기록하고 true를 돌려준다.
  - 수준은 그대로 대응한다: `Info` → Info, `Warning` → Warning, `Error` → Error, `Debug` → Debug.
  - 템플릿은 `"{Message} ({Module}:{Line}:{Column} in {Function})"`이다.
  - 스크립트 문자열은 템플릿이 아닌 인자(`Message`)로만 넘긴다. 그래서 메시지 안의 `{`·`}`가 템플릿으로 해석되지 않는다.
  - `Module`은 bytecode 모듈 경로(확장자 없는 모듈 이름 — 예 `Main`)이고, `Function`은 함수 이름이다(OnIgnored와 같은 출처). 둘 중 없는 것은 빈 문자열이다.
  - instance는 문구에 넣지 않는다. 실행 조각의 상관 id(g3-D4)가 기록에 실려 instance를 가리킨다.
- **lg-D4 `Assert` 실패.** `Assert`의 메시지도 같은 경로로 `Error` 기록이 된다. fault 기록·통지(`AssertFailed`)는 따로 그대로 남는다(fault의 로그는 35.4절).
- **lg-D5 바뀌지 않는 것.** 다음은 이 장에서 바꾸지 않는다.
  - 캡처 중 금지(`Capturable`). `Log.*`는 캡처 중 막혀 있고, 캡처 중에도 도는 `Assert`가 실패하면 그 메시지는 host를 부르지 않고 실행 기록에만 남는다(33장 캡처 중 host 호출 금지 — `HostCallsBlocked`).
  - `.run` golden의 `log` 줄 표기.
  - SparksTestHost의 기록 방식.
  - 빌드 구성별 제거: Shipping에서 `Log.Debug`를 남길지는 엔진 로그의 컴파일·실행 하한(`LogCompiledMinimum`·카테고리 필터)이 정한다. VM은 따로 거르지 않는다.

### 35.3 시험

- **VM(`ScriptLogTests.cpp` — ScriptRuntime 시험, host를 붙인 `VmSession`):** 실행 기록용 host(`OnScriptLog`가 위치·수준·메시지를 적고 설정한 값을 돌려준다)로 확인한다. 클래스를 묶으려면 host가 있어야 하므로 host 없는 링크(lg-D1 마지막 항목)는 따로 시험하지 않는다. 그 경로는 기존 SparksVm·`.run` golden 시험이 덮는다.
  - (a) true면 실행 기록이 비고(`LogCount` 0), host가 수준 넷과 메시지·줄·열·함수 번호를 받는다.
  - (b) false면 host가 받은 뒤에도 실행 기록에 남는다(지금과 같다).
  - (c) `Assert(false, "m")`은 `Error` 하나를 host에 넘기고, 결과는 `AssertFailed` fault다.
  - (d) 메시지의 `{x}`는 그대로 전달된다.
  - (e) 초기값 캡처 중 실패한 `Assert`는 host를 부르지 않고 실행 기록에 `Error` 하나로 남는다. 캡처 결과는 `NeedsInit`이다.
- **엔진(`ScriptLogTests.cpp` — ScriptRuntime 시험):** 범주 `Sparks` 기록을 수준·메시지·속성과 함께 복사하는 sink를 Manual LogSystem에 붙인다. Sparks 클래스의 메서드가 `Log.*` 넷을 부른다.
  - 기록 넷의 수준이 Info·Warning·Error·Debug이다. Debug는 컴파일 하한(`LogCompiledMinimum` — Release는 Info)보다 낮으면 빠지므로, 그때는 셋이다.
  - 렌더 메시지가 `"<메시지> (<모듈 경로>:<줄>:<열> in <함수>)"`이다(모듈 경로는 리터럴 `Main`으로 비교한다 — 빈 경로가 통과하지 않게).
  - 속성 `Message`는 스크립트 문자열 그대로다(`{`·`}` 포함).
  - 실행 기록(`VmExecution::LogCount`)은 엔진 host 경로에서 쌓이지 않는다(`ScriptRuntime::Session().Execution()`으로 확인).
  - 실패한 `Assert`는 범주 `Sparks`에 메시지 `Error` 하나와 fault `Error` 하나를 남기고, 결과는 `AssertFailed` fault다(lg-D4·lg-D6).

### 35.4 fault와 실행을 끝낸 `try` 실패(개정 425)

언어 8.2절과 8.3절은 fault와 실행을 끝낸 `try` 실패를 위치별로 한 번 알리라고 정한다. 그러나 엔진 로그에는 아무것도 나오지 않았다. fault는 session의 테이블(`VmSession::Faults`)과 trace에만 쌓였고, `try` 실패는 어디에도 기록되지 않았다. host 함수가 낸 fault만 host가 원인을 로그로 남겼다. 그래서 0 나눗셈이나 유한하지 않은 값(`NonFinite`)으로 Tick이 멈춰도 사용자는 이유를 볼 수 없었다.

- **lg-D6 fault.** `VmHost`에 가상 함수 `void OnFault(const VmFault& fault, uint64 instance)`를 더한다.
  - session이 새 위치(모듈·링크 세대·함수·주소·종류)를 기록할 때 한 번 부른다. 같은 위치의 다음 fault는 횟수만 는다.
  - `ScriptHost`는 범주 `Sparks`에 `Error`로 남긴다: `"Script fault {Fault} ({Module}:{Line}:{Column} in {Function}, object #{Object}). Later faults here are counted, not logged"`.
  - host 함수가 낸 fault는 지금처럼 host가 원인을 먼저 남기고, 이 기록이 스크립트의 위치를 더한다.
  - `object`는 그 instance의 객체 slot이다. instance가 없으면(최상위 함수) `object #{Object}` 자리에 `no object`를 쓴다(개정 427 — slot 0도 쓰는 번호라 0으로 적으면 구별되지 않는다). `try` 실패(lg-D7)도 같다. fault는 실행 조각이 끝난 뒤에 기록되므로 조각의 상관 id(g3-D4)에 기대지 않는다.
- **lg-D7 `try` 실패.** `Result`를 돌려주지 않는 함수·handler의 `try` 실패(`ENDEXEC`)를 session이 위치별로 기록한다(`VmSession::FailedTrySites` — `VmFailedTrySite`, 모듈·링크 세대·함수·주소마다 첫 오류 코드와 횟수). 처음이면 `VmHost::OnTryFailed`를 부른다.
  - `ScriptHost`는 범주 `Sparks`에 `Warning`으로 남긴다: `"'try' failed with Error.{Error} and ended the execution (…). Later failures here are counted, not logged"`.
  - 하위 실행만 끝나는 경우도 같은 기록이다.
  - fault가 아니다. 격리 집계와 Tick 중지에 들지 않는다. `Awake`·`Enable`·`Start` 안의 `try` 실패는 fault(`HookTryFailed`)이므로 lg-D6이 알린다.
  - session 없는 실행은 기록하지 않는다(부른 쪽이 결과의 `Ended`와 오류 코드를 본다).
- **lg-D8 기록하지 않는 때.** 초기값 캡처, reload의 새 기본값 만들기, 디버거의 식 평가는 둘 다 기록하지 않는다. 캡처 결과(`NeedsInit`)·reload 결과·평가 오류가 따로 알린다. 테이블에 넣지 못하면(할당 실패) 기록과 알림을 함께 버린다.
- 두 함수 모두 VM을 다시 부르지 않는다. 기본 구현은 아무것도 하지 않으므로 단독 VM과 SparksTestHost의 golden은 바뀌지 않는다.
- **시험(`ScriptLogTests.cpp`):**
  - `ScriptLog_FaultReportedOncePerSite`: 같은 위치는 한 번, 다른 위치는 새로 알린다. 종류·모듈·함수·줄·열·instance를 확인한다.
  - `ScriptLog_FailedTryReportedOncePerSite`: 격리되는 fault 수보다 많이 실패해도 알림은 한 번이고 상태는 정상이다. `CloseSession`이 테이블을 비운다.
  - `ScriptLog_CaptureFailedTryIsNotReported`: 캡처 중에는 host를 부르지 않고 기록도 없다.
  - `ScriptLog_EngineFaultAndFailedTry`: 엔진 로그의 수준과 문구, 다시 나도 새 기록이 없음.
