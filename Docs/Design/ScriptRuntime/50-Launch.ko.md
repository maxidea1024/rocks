## 37. 떼어 낸 async 실행 `Launch`(개정 413)

[목차](README.ko.md) · 비동기 규칙: [SL 6장](../SparksLanguage/06-TimeAndAsync.ko.md) · 동기 호출: [43장 EI10c](43-EI10c.ko.md) · 취소: [46장 so-D9](46-ScriptObjects.ko.md) · 요청: Components AI7a(UE `BTTask_BlueprintBase` latent 실행)

동기 함수(`override fn` 본문 — 엔진 C++가 CallSync로 부른다, 동기 handler)에서 같은 instance의 `async fn`을 시작할 길이 없다. `Later();`처럼 await 없이 부르면 S0422(`unawaited`)이고, 동기 함수 안에서는 `await`할 수 없다. UE Blueprint는 BT task의 `ReceiveExecute`에서 `Delay`를 걸고 그 뒤 `FinishExecute`를 부르는 latent 실행을 쓴다. 그 실행은 owner 객체에 묶이고 `AbortTask`·`OnTaskFinished`가 지운다(`AbortLatentActions`). 이 장은 그 길을 언어에 더한다.

### 37.1 지금 코드(2026-12-19 확인)

- **하위 실행.** `CALLW`(SparksBytecode 표 — 같은 창 규칙의 호출)는 하위 실행 경계다. `All`·`Race` 인자만 쓰고, 부모 실행이 그 끝을 기다린다. 중첩 진입(CallSync)에서는 fault다(`nestedDepth_ != 0` — 하위 실행을 만들 수 없다, 29.18절 b-D4).
- **시작 instance.** 실행마다 시작 instance가 있다. `CancelExecutions(instance, frames)`·`CancelWaitingCalls(instance)`(so-D9)·Disable·파괴·격리·reload Cancel이 그것으로 실행을 지운다.
- **진입 끝 콜백.** ScriptSession은 가장 바깥 진입이 끝날 때 할 일을 돈다. World 지연 변경 적용과 스크립트 객체의 미룬 파괴(so-D5)가 이 자리를 쓴다.
- **실행 수 예산.** 넘치면 새 실행을 fault 없이 건너뛰고 횟수를 센다(SL 6.1).

### 37.2 결정

- **dl-D1 문법 — prelude 함수 `Launch`.** `Launch(Later(a, b));`는 `this`의 void `async fn` 호출 하나를 떼어 내 시작한다. 결과는 `void`이고, 문장으로만 쓴다.
  - 인자는 `this`의 결과가 `void`인 async 메서드 호출 하나다(`Later()`·`this.Later(x)` — 상속한 Sparks 메서드 포함). 인자 식은 `Launch`를 부르는 자리에서 평가해 값으로 넘긴다.
  - 쓸 수 없는 것: 다른 객체의 메서드, 최상위 `async fn`, 값을 돌려주는 async, 기본 대기(`Delay`·`NextTick`·이벤트·로드)와 `All`·`Race`, 동기 함수 호출, 가상 메서드(`open`·`override`·interface — 실행 요청은 함수를 직접 가리킨다, 가상 대상은 필요해지면 따로 정한다). 모두 S0435 `invalid-launch`다.
  - 쓸 수 있는 자리: `this`가 있는 class 메서드·handler·`override fn` 본문이다. 동기 본문이든 async 본문이든 된다. `this`가 없는 자리(최상위 함수·struct 메서드·static)는 S0435다.
  - 식 자리(`let x = Launch(...)`)는 결과 없는 값의 지금 진단이다(S0435가 아니다).
  - 문맥 규칙: 새 효과 "떼어 낸 실행"이다(SL 3.13). 막는 곳은 `on Awake`·`on Enable`·`on Disable`·`on Destroy`·`on Validate`·최상위·`@pure`·`@worker`·`@deterministic`·const 재정의와 그것이 부르는 함수다(S0602). `on Start`·`on Tick`·`Changed` handler는 허용한다(대기와 달리 그 실행을 멈추지 않는다). `F`의 효과는 떼어 낸 실행의 것이라 부른 본문에 오지 않는다. 초기값 캡처 중에는 host 호출처럼 막힌다(ContractViolation).
  - 이름 `Launch`는 prelude 값 이름이 된다(사용자 선언 이름으로 쓸 수 없다 — 03.07).
- **dl-D2 시작 시점 — 진입 끝.** `Launch`는 실행 요청을 session 큐에 넣는다. 그 자리에서 실행을 만들지 않는다.
  - 큐는 그 session의 가장 바깥 진입이 끝날 때 요청 순서대로 비운다. 자리는 진입 끝 콜백의 처음으로, 미룬 파괴(so-D5)보다 앞이다. 그래서 같은 진입에서 `Launch`한 뒤 자기를 파괴하면, 시작 전에 파괴의 취소(dl-D3)가 그 요청을 지운다.
  - 큐의 요청 하나는 실행 하나를 만들고 첫 정지나 끝까지 돈다. 시작 instance는 그 `this`다.
  - `VmSession::StartLaunches` 한 번은 부른 때 큐에 있던 요청만 시작한다. 시작한 조각이 또 `Launch`한 요청은 큐에 남아 다음 부름이 시작한다(재귀 없음). 자기를 다시 `Launch`하는 함수도 한 부름을 끝없이 늘리지 못한다.
  - ScriptRuntime은 `EndLifecycleEntry`의 통지 순회마다 처음에 부른다(시작한 조각의 필드 통지도 같은 round가 낸다). 순회는 큐가 빌 때까지 돌고 상한(`MaxFlushRounds`)에서 멈춘다. 남은 요청은 다음 진입 끝에 시작한다. 그래서 연쇄 `Launch`는 보통 같은 진입 끝에 모두 시작하고, 끝없는 연쇄도 프레임을 멈추지 않는다.
  - 수명 진입 밖의 VM 진입(엔진 Event 발행 등)이 넣은 요청은 다음 수명 진입 끝에 시작한다.
  - 근거: 중첩 진입(CallSync — 엔진이 `override fn`을 부른 자리)은 정지할 수 없고 하위 실행도 만들 수 없다(e10c). 진입 끝에 시작하면 VM 상태가 깨끗하다. UE latent도 `Delay` 앞 부분은 그 자리에서 돌지만, 그 순서 차이는 같은 진입 안이라 관찰되지 않는다. 진입 끝은 엔진 호출이 돌아온 직후, 같은 프레임 같은 단계다.
- **dl-D3 소유·취소.** 떼어 낸 실행의 시작 instance는 `this`다. 그래서 다른 실행과 같은 원인으로 취소된다: `CancelWaitingCalls`·`ScriptRuntime::CancelPendingCalls`(so-D9), Disable·파괴·격리, reload Cancel, World 끝, Tryout Stop.
  - 큐에서 아직 시작하지 않은 요청도 같은 취소가 지운다(그 instance의 요청을 시작하지 않는다). `CancelWaitingCalls`가 돌려주는 수에 지운 요청 수를 더한다.
  - reload는 옛 revision 함수를 가리키는 요청을 지운다(되돌릴 수 없는 확정 단계, 옛 revision 정리 앞). 모듈 제거·session 닫기도 지운다. 시작할 때 instance가 떼어졌거나 파괴 대기면 버린다.
  - 비활성 instance의 요청도 시작한다. 엔진이 비활성 객체의 `override fn`을 부르면 그 안의 `Launch`는 시작한다. 그 실행은 다음 Disable·파괴가 취소한다. 같은 자리의 직접 async 호출(정지한 실행이 남는다)과 같은 규칙이다.
  - 큐의 요청은 인자 값을 쥔다. Ref는 GC가 따라가는 값이고 Buf는 참조를 센다. 요청을 지우거나 시작할 때 놓는다.
- **dl-D4 한도.**
  - 큐 상한은 session당 `VmMaxPendingLaunches`(256)다. 넘치면 그 `Launch`는 `BudgetExceeded` fault다. 한 진입 안의 폭주는 프로그램 오류라서다.
  - 시작할 때는 실행 수 예산을 따른다. 넘치면 그 요청을 fault 없이 건너뛰고 건너뛴 수에 센다(SL 6.1 — 새 실행 거부와 같다).
- **dl-D5 bytecode — 형식 24, `CALLD Bx`.**
  - `CALLW`와 같은 창 규칙이다. 인자는 호출 창에 놓이고, `this`는 Ref 창 0번이다. Bx는 함수 참조(같은 모듈 `Function`·`ImportedFunction`)다.
  - VM은 창의 인자를 큐에 복사하고 다음 명령으로 간다. 결과 레지스터는 없다.
  - verifier: 대상이 void 결과의 함수이고 매개변수에 `this`가 있다(Ref 0번). 실행 중 대상이 맞지 않으면 ContractViolation이다.
  - 중첩 진입에서도 쓸 수 있다(큐만 쓴다). session이 없으면(단독 VM) ContractViolation이다.
  - 형식은 지금 규칙대로 같은 버전만 읽는다. 형식 23 모듈은 다시 컴파일한다.
- **dl-D6 엔진 API.** 새 API는 없다. 쓰는 쪽(Components BT task)은 `override fn ReceiveExecute(...) { Launch(Later()); }`로 시작한다. `AbortTask`·`OnTaskFinished`는 지금처럼 `CancelPendingCalls(object)`로 끊는다(시작 전 요청 포함).

### 37.3 시험

- **컴파일러(Conformance — 양성·음성):**
  - 양성: 동기 메서드·`override fn`(Sparks open 재정의)·async 메서드·`on Start`·`on Tick`·`Changed` handler 안의 `Launch(Later())`, `Launch(Step(2))`, 상속한 async 메서드(자기 멤버에 `this.`는 쓰지 않는다 — S0423).
  - 음성(S0435):
    - 다른 객체의 메서드.
    - 최상위 async.
    - 값을 돌려주는 async.
    - `Launch(Delay(1.0))`, `Launch(All(...))`.
    - 동기 함수.
    - `open`·`override` 메서드, `base.F()`.
    - 인자 0개·2개, 호출이 아닌 인자.
    - 최상위 함수·struct 안.
  - 음성(S0602): `on Awake`·`on Enable`·`on Disable`·`on Destroy`·`on Validate`·`@pure`·`@worker`·`@deterministic`·const 엔진 재정의·최상위 함수 안.
  - 값 자리(`let x = Launch(...)`)는 S0405다.
  - `Launch` 없이 `Later();`는 여전히 S0422다.
- **VM(Conformance `Run/Launch.run` — session):** 러너의 `launch`(진입 끝 자리)는 요청을 시작하고 시작한 실행을 `  launch` 줄로 쓴다. `cancel #n`은 `CancelWaitingCalls`다.
  - 진입 끝에 요청 순서대로 시작하고 첫 조각이 돈다. 부른 쪽은 기다리지 않는다.
  - 다음 `NextTick` 뒤 재개된다.
  - 첫 조각의 `Launch`는 남았다가(`left`) 다음 round에 시작한다.
  - 시작 전 `CancelWaitingCalls`가 요청을 지우고 그 수를 센다.
  - 시작 뒤 대기 중 취소.
  - 큐 상한(256) fault.
  - 실행 수 예산을 넘으면 건너뛴다(`budget`의 건너뜀 수).
  - 인자 Buf가 시작한 실행에 넘어간다.
  - 인자 Ref는 session이 쥔 값이다(`refs`에 보이고 `remap`이 바꾼다).
  - Disable·detach가 시작 전 요청을 지운다.
  - reload(`Launch.v2.spark`)가 옛 revision 요청을 지우고, 뒤 요청은 새 revision으로 돈다.
- **verifier(`SparksBytecodeFileTests.cpp`):** CALLD의 함수가 아닌 참조, this 창(Ref 0번) 없음, 결과가 있는 대상, this 없는 대상을 거부한다.
- **엔진 경로(`ScriptWorldObjectTests.cpp` `ScriptObjects_LaunchFromOverride`):** fixture `ScriptObjectProbe`의 재정의를 C++가 부르면 Sparks `override fn Ping`이 `Launch(Later(value))`를 한다. 첫 조각은 그 진입 끝에 돈다. `Later`는 `NextTick` 뒤 엔진 함수(`Probe.Signal`)를 부르고 다음 프레임에 그 호출이 닿는다. 진입 안의 `CancelPendingCalls`(시작 전)와 시작 뒤의 `CancelPendingCalls`는 둘 다 그 뒤에 아무것도 닿지 않게 한다.
