# Sparks 도구 — LC8d 시험 실행기

[목차](README.ko.md)

## 9. LC8d 설계(개정 7)

### 9.1 실행기 API(SparksTestHost)

- `SparksTestHost/TestRunner.h`(공개): `Result<void> RunTests(Allocator&, const Compilation&, const SourceSet& sources, Span<const uint32> modules, const TestOptions&, TestReport& out)`. compilation은 진단 없이 끝난 것(모든 단계 — `ModuleBytecode`가 모든 모듈에 있다)이고, modules는 시험을 찾을 모듈 번호(진단 경로 byte 순으로 호출자가 정한다)다. 링크는 compilation의 모든 모듈을 한 host로 묶고 `LinkImports`로 모듈 사이 호출을 푼다(시험 모듈이 다른 모듈 함수를 부른다). 실패: 링크 거부(InvalidArgument — 사유는 `out.reason`), 할당 실패(OutOfMemory). 시험 하나의 실패는 실행기 실패가 아니라 결과다.
- **시험 찾기:** 모듈마다 `Symbols()` 중 그 모듈의 최상위 `Function`이고 `@test` attribute가 있는 것을 선언 순서(원문 위치)로. `@test`는 인자와 반환 타입이 없는 함수다(개정 8 — 반환 타입이 있으면 S0621: 실행기가 반환 값을 보지 않으므로 `Result` 오류 반환이 조용히 통과하지 않게. SL 3.13 표도 "인자·반환 타입 없는 최상위 함수"로 고쳤다 — 개정 9). 컴파일러 공개 API `Compilation::HasAttribute(symbol, name)`(언어 서버도 쓴다)을 더한다. bytecode 함수는 같은 이름의 최상위 함수(이름에 `.`가 없는 것)다.
- **결과(`TestResult`):** 모듈·시험 심볼·결과 종류·위치(SourceId와 byte 범위 — 없으면 시험 이름)·상세 글자·진행한 프레임 수. 종류: `Passed`, `Faulted`(VM fault 종류 — `AssertFailed` 포함), `EndedWithError`(`Result`가 아닌 시험의 `try` 실패 — SL 8.2절, 오류 코드), `NeedsEngine`(엔진 기능 이름), `DidNotFinish`(프레임 상한).
- **옵션(`TestOptions`):** `maxFrames`(기본 `DefaultTestMaxFrames` = 600 — 60 Hz 10초), 시험 프레임 시간은 `TestFrameSeconds` = 1/60.

### 9.2 headless host

- FakeHost의 묶기(`Bind` — schema 구동 서술자 대조)·리터럴(`MakeLiteral` — 이름 표)·이름 표기(`AppendName`·`AppendEnumName`)를 그대로 쓰고, 엔진 객체를 만들거나 읽는 호출은 모두 거부한다: `GetContext`(`World`·`Session` …), `GetField`·`SetField`, `CallNative`, `ResolveVirtual`, `InitializeStruct`(엔진 struct 기본값), `StartLoad`(0 — 계약 위반, 거부 이름 `Soft.Load`), 객체를 만드는 리터럴(Ref bank — 값 리터럴 `Tag`·`Name`은 만든다). 거부는 `ContractViolation` fault이고 host가 처음 거부한 묶음 이름(`World`·`Actor.Destroy` …)을 기억한다 — 실행기는 그 시험의 결과를 `NeedsEngine`으로 바꾼다(fault 위치 그대로). 살아 있는 객체가 없으므로 `IsAlive`·`IsA`는 거짓, `ReleaseHeld`는 할 일이 없다.
- 엔진 연동(EI)은 같은 실행기에 World fixture host를 끼운다(그때 `TestOptions`에 host 선택을 더한다 — 지금은 headless 하나).

### 9.3 실행

- 시험마다 새 `VmSession`(host·링크는 공유 — 시험 사이 상태는 host의 "처음 거부한 이름"뿐이고 시험마다 지운다)에 모든 링크 모듈을 `AddModule`하고 `CallFunction`으로 부른다. 반환이면 통과, fault·`Ended`면 그 결과다.
- 정지(`Suspended`)면 프레임을 진행한다. 프레임 하나 = `FixedStep()` → `Advance(TestFrameSeconds, TestFrameSeconds)` → `ApplyRequests()` → `EndFrame()`(SL 5.4 순서의 고정 재개 → 가변 재개 → 적용 → 끝 정리 — instance가 없어 뒤 둘은 할 일이 없지만 엔진 fixture와 같은 틀). 프레임마다 `Deliveries()`에서 이 시험 실행의 끝(재개 기록 중 하위 실행이 아닌 것 — `Delivery::child` 거짓, 결과가 정지가 아님)을 찾는다. `maxFrames` 프레임 뒤에도 정지해 있으면 `DidNotFinish`(위치는 시험 이름)이고 session을 닫아 실행을 취소한다. 끝 기록은 FixedStep·Advance·ApplyRequests·EndFrame 뒤마다 찾고, 끝 기록 없이 정지 실행이 사라지면(엔진 fixture의 취소 경로) 실행기 거부(InvalidArgument — `a test execution was cancelled without a result`)다(조용히 `DidNotFinish`가 되지 않게).
- 시험 뒤 `CloseSession` — 실행 문맥 ledger가 0이어야 한다(아니면 실행기 버그 — `ContractViolation` 결과가 아니라 실행기 실패 InvalidArgument). 대기·정지 실행은 session과 함께 사라진다.
- **순서·결정성:** 모듈 순서는 호출자, 모듈 안은 원문 위치 순. 시험 사이 공유 상태가 없으므로 결과는 시험 하나만 돌려도 같다. 시계는 프레임 수로만 진행한다(실제 시간 없음 — SL 13.1).

### 9.4 VM 최상위 진입(SparksRuntime 2.8절)

- `VmSession::CallFunction(module, function, scalars, refs, buffers)`: instance 없이(this 없음) 최상위 함수를 부른다(메서드 — 이름 `Owner.Name` — 는 InvalidArgument). `Call`과 같은 진입 규칙(발행 전달·반환 값 보관·fault 기록)이고 다른 점은 instance가 없다는 것뿐이다 — 정지 실행의 instance는 `NoBytecodeIndex`(동시 실행 상한·격리 대상 아님 — instance 예산이 없다), fault는 위치 기록(`Faults()`)만 남고 격리 계수가 없다. `Detach`·`DetachAll`이 건드리지 않으며 `CloseSession`이 취소한다. `Detach`의 "이 instance를 this로 쓰는 frame" 판정은 클래스 메서드 frame(이름 `Class.Name`의 Class가 그 모듈 클래스)만 본다 — 최상위 함수·struct 메서드 frame의 Ref 0번은 this가 아니다(개정 8 리뷰 반영, 전에는 모든 frame의 Ref 0번을 this로 보았다).
- `Delivery::child`: 재개 기록이 하위 실행(CALLW — `All`·`Race` 인자)의 것인지다. 하위 fault로 부모가 끝난 기록은 부모의 것이다(`child`는 부모가 하위 실행인지).
- 엔진 연동에서 최상위 진입을 쓰는 곳은 `@test`(World fixture)와 편집기 명령(요구 시)이다 — 게임 실행 경로는 언제나 instance가 있다.

### 9.5 test 명령

- `sparks test [--schema <폴더>]... [--max-frames <N>] <경로>...` — check와 같이 작업 공간 전체를 컴파일하고(진단이 있으면 진단과 요약, 시험은 돌리지 않는다 — 1), 인자 아래 모듈(8.3절 대상 규칙)의 시험을 돌린다. `--max-frames`는 `test`에만, 한 번만, 1–`MaxTestFrames`(1,000,000)의 10진수다(사용법 오류: `'--max-frames' is only for 'test'`, `'test' takes one --max-frames`, `'--max-frames' needs a number from 1 to 1000000`).
- **출력(표준 출력):** 실패한 시험마다 진단과 같은 형식(SL 8.1 — `AppendSourceReport`)으로 한 보고: 첫 줄 `<경로>:<줄>:<열>: error <종류>: Test '<이름>' failed.`(종류 자리는 S코드 대신 결과 이름 — `AssertFailed`·`IntegerOverflow`·…·`EndedWithError`·`NeedsEngine`·`DidNotFinish`), 원문 줄과 밑줄(fault 위치의 토큰 — 위치가 없으면 시험 이름), 설명 줄(종류별 — `NeedsEngine`은 `'<이름>' needs the engine; tests run on the headless host until engine integration (EI).`, `DidNotFinish`는 `The test was still waiting after <N> frames.`, `EndedWithError`는 `A 'try' failed with 'Error.<case>'.`(컴파일러가 해석한 엔진 타입 `Error`의 case — 찾지 못하면 `error code <N>`), 다른 fault는 `The test stopped with the fault '<종류>'.`). 보고 순서는 시험 순서. 끝 줄 `<P> passed, <F> failed`(시험이 없으면 `no tests`).
- 종료: 0(모두 통과·시험 없음), 1(컴파일 진단·실패한 시험·실행기 거부 — 표준 오류 `sparks: cannot run the tests: <사유>`, 링크·import 거부 등), 2(사용법), 3(입출력·할당).
- 컴파일러에 `AppendSourceReport(out, sources, source, hasSpan, span, code, message, explanation, fix)`(공개)를 더하고 `AppendDiagnostic`이 그것을 쓴다(같은 원문 줄·밑줄·제어 문자 처리 — 형식이 갈라지지 않게).

### 9.6 시험(LC8d)

- 실행기(`SparksTestHost/Tests`): 통과(동기·`async` — `NextTick`·`Delay`·`NextFixedTick`·`All`·`Race`·다른 모듈 함수), `Assert` 실패(위치), 다른 fault(정수 넘침·0 나눗셈·색인), `try` 실패(`EndedWithError`), 엔진 기능마다 `NeedsEngine`(문맥·native 함수·필드·로드 — 이름), 끝나지 않음(`while` + `NextTick` — 프레임 상한과 정확한 프레임 수), 하위 실행 fault가 부모 결과로, 시험 사이 독립(앞 시험의 정지 실행·거부 이름이 뒤 시험에 남지 않음 — 같은 모듈을 다시 돌려도 결과 같음), 여러 모듈 순서, 할당 실패 전수(결과가 기준과 같거나 OutOfMemory).
- VM(`SparksTestHost` 시험 — 원문을 컴파일해 쓰므로 컴파일러가 있는 곳): `CallFunction` — 동기 반환, 정지·재개, 하위 실행의 `child` 표시, fault 기록, `CloseSession` 취소 뒤 ledger 0, this가 있는 함수·잘못된 인자 모양 거부.
- 명령(`SparksTools`): 출력 golden(통과·실패 섞임 — 보고 형식, 요약), 진단 있는 작업 공간(시험 안 돎, 1), 시험 없음(0), `--max-frames` 사용법 오류 셋과 적용, 할당 실패 전수.

### 9.7 구현과 리뷰 반영(개정 8)

- **파일:** `SparksTestHost` — `Public/SparksTestHost/TestRunner.h`, `Private/TestRunner.cpp`(headless host `TestHeadlessHost` — FakeHost 묶기 위임, 실행 루프, 보고), FakeHost `BindingAt`. `SparksTools` — `Private/TestCommand.cpp`, `Command.cpp`(`--max-frames`). `SparksVm` — `VmSession::CallFunction`·`Enter`(Call과 공통 진입)·`Delivery::child`, `CancelExecutions`의 this frame 판정. `SparksCompiler` — `Compilation::HasAttribute`, `AppendSourceReport`(`AppendDiagnostic`이 쓴다), `@test` 반환 타입 S0621.
- **엔진 enum 값 수정(컴파일러 버그):** 엔진 enum case 값이 schema 전체 case 표의 번호(`Symbol::item`)로 내려가고 있었다(규격은 그 enum 안의 case 번호 — SparksBytecode 2절 `Error` case 번호 + 1, host `AppendEnumName`). `IrBuilder::EnumIndex`가 enum의 첫 case를 뺀다. conformance golden 7개(`Codegen/Edges`·`Flow`의 `.ir`·`.bc`, `Run/Async`·`Structs`·`Values`의 `.run`)가 그 값만 바뀌었다. 엔진 연동 host(EI)도 native·로드 오류를 "enum 안 번호 + 1"로 낸다.
- **리뷰 반영:** `Result`를 반환하는 `@test`의 오류 반환이 통과로 세어짐 → 반환 타입 금지(S0621, conformance `Rules/Attributes` 사례). instance 없는 정지 실행이 `Detach`의 this frame 판정으로 조용히 취소될 수 있음 → 판정을 클래스 메서드 frame으로 좁히고 실행기는 끝 기록 없는 소멸을 거부. 링크 거부 종료 코드 3 → 1. `CallFunction`의 메서드 거부와 시험. 밑줄을 구문 트리 토큰으로. 로드 거부 이름 `Soft.Load`. `Error` case 이름은 컴파일러 심볼로. 엔진 struct 기본값·로드 거부·Tag 값 리터럴·색인 fault 시험. 프레임 수 해석은 상한을 넘는 순간 멈춘다(자리 수 상수 대신 — 앞의 0은 된다).
- **한계:** 최상위 함수에는 문맥 이름이 없어(S0321) `@test`가 `World`를 쓸 수 없다 — headless World fixture(SL 13.1)는 EI에서 `@test` 문맥 규칙(SL 개정)과 함께 정한다. `Assert` 문구는 원문 줄로만 보인다(설명 줄에 따로 넣지 않는다). 시험의 `Log` 출력은 보이지 않는다(요구 시 `--verbose`). 정지 실행의 재개 순서에서 instance 없는 실행은 생성 번호 0이라 같은 프레임의 instance 실행보다 먼저다(결정적).
- **시험:** `SparksTestRunner_ResultsOfEachKind`(11가지 — 프레임 수·위치), `SparksTestRunner_EngineRefusalsAndIndexFault`, `SparksTestRunner_ReportFormat`(보고 golden), `SparksTestRunner_TestsAreIndependent`, `SparksTestRunner_RejectsBadInput`, `SparksTestRunner_CallFunctionSession`, `SparksTestRunner_AllocationFailureEverywhere`, `SparksTools_TestRunsAndReports`·`SparksTools_TestNoTestsAndDiagnostics`·`SparksTools_TestAllocationFailure`, `SparksTools_UsageErrors`(`--max-frames` 8가지). 수동 확인(2026-11-23 Windows): `SparksCli test`(통과·Assert·0 나눗셈·끝나지 않음·엔진 필요 섞임 — 1).
