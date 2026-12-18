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
  - 쓸 수 없는 것: 다른 객체의 메서드, 최상위 `async fn`, 값을 돌려주는 async, 기본 대기(`Delay`·`NextTick`·이벤트·로드)와 `All`·`Race`, 동기 함수 호출. 모두 S0435 `invalid-launch`다.
  - 쓸 수 있는 자리: `this`가 있는 class 메서드·handler·`override fn` 본문이다. 동기 본문이든 async 본문이든 된다. `this`가 없는 자리(최상위 함수·struct 메서드·static)는 S0435다.
  - 문맥 규칙: `Launch`의 효과는 `await`와 같은 금지표(SL 6.3)를 따른다. 그래서 await를 금지하는 hook(`on Awake`·`on Enable`·`on Disable`·`on Destroy`·`on Validate`·`@deterministic`)과 그 hook이 부르는 함수에서는 S0435다. 초기값 캡처 중에는 host 호출처럼 막힌다.
  - 이름 `Launch`는 prelude 값 이름이 된다(사용자 선언 이름으로 쓸 수 없다 — 03.07).
- **dl-D2 시작 시점 — 진입 끝.** `Launch`는 실행 요청을 session 큐에 넣는다. 그 자리에서 실행을 만들지 않는다.
  - 큐는 그 session의 가장 바깥 진입이 끝날 때 요청 순서대로 비운다. 자리는 진입 끝 콜백의 처음으로, 미룬 파괴(so-D5)보다 앞이다. 그래서 같은 진입에서 `Launch`한 뒤 자기를 파괴하면, 시작 전에 파괴의 취소(dl-D3)가 그 요청을 지운다.
  - 큐의 요청 하나는 실행 하나를 만들고 첫 정지나 끝까지 돈다. 시작 instance는 그 `this`다. 그 조각이 또 `Launch`하면 같은 비우기가 이어서 처리한다(재귀 없음).
  - 근거: 중첩 진입(CallSync — 엔진이 `override fn`을 부른 자리)은 정지할 수 없고 하위 실행도 만들 수 없다(e10c). 진입 끝에 시작하면 VM 상태가 깨끗하다. UE latent도 `Delay` 앞 부분은 그 자리에서 돌지만, 그 순서 차이는 같은 진입 안이라 관찰되지 않는다. 진입 끝은 엔진 호출이 돌아온 직후, 같은 프레임 같은 단계다.
- **dl-D3 소유·취소.** 떼어 낸 실행의 시작 instance는 `this`다. 그래서 다른 실행과 같은 원인으로 취소된다: `CancelWaitingCalls`·`ScriptRuntime::CancelPendingCalls`(so-D9), Disable·파괴·격리, reload Cancel, World 끝, Tryout Stop.
  - 큐에서 아직 시작하지 않은 요청도 같은 취소가 지운다(그 instance의 요청을 시작하지 않는다). `CancelWaitingCalls`가 돌려주는 수에 지운 요청 수를 더한다.
  - 큐의 요청은 인자 값을 쥔다. Ref는 GC가 따라가는 값이고 Buf는 참조를 센다. 요청을 지우거나 시작할 때 놓는다.
- **dl-D4 한도.**
  - 큐 상한은 session당 `VmMaxPendingLaunches`(256)다. 넘치면 그 `Launch`는 `BudgetExceeded` fault다. 한 진입 안의 폭주는 프로그램 오류라서다.
  - 시작할 때는 실행 수 예산을 따른다. 넘치면 그 요청을 fault 없이 건너뛰고 건너뛴 수에 센다(SL 6.1 — 새 실행 거부와 같다).
- **dl-D5 bytecode — 형식 24, `CALLD Bx`.**
  - `CALLW`와 같은 창 규칙이다. 인자는 호출 창에 놓이고, `this`는 Ref 창 0번이다. Bx는 함수 참조(같은 모듈 `Function`·`ImportedFunction`)다.
  - VM은 창의 인자를 큐에 복사하고 다음 명령으로 간다. 결과 레지스터는 없다.
  - verifier: 대상이 void 결과의 함수이고 매개변수에 `this`가 있다(Ref 0번). 실행 중 대상이 맞지 않으면 ContractViolation이다.
  - 중첩 진입에서도 쓸 수 있다(큐만 쓴다). session이 없으면(단독 VM) ContractViolation이다.
  - 형식 23 모듈은 그대로 읽는다(`CALLD`가 없다).
- **dl-D6 엔진 API.** 새 API는 없다. 쓰는 쪽(Components BT task)은 `override fn ReceiveExecute(...) { Launch(Later()); }`로 시작한다. `AbortTask`·`OnTaskFinished`는 지금처럼 `CancelPendingCalls(object)`로 끊는다(시작 전 요청 포함).

### 37.3 시험

- **컴파일러(Conformance — 양성·음성):**
  - 양성: 동기 메서드·`override fn`·async 메서드·handler 안의 `Launch(Later())`, `this.Later(1)`, 상속한 async 메서드.
  - 음성(S0435):
    - 다른 객체의 메서드.
    - 최상위 async.
    - 값을 돌려주는 async.
    - `Launch(Delay(1.0))`, `Launch(All(...))`.
    - 동기 함수.
    - 식 자리(`let x = Launch(...)`).
    - 최상위 함수·struct 안.
    - `on Awake`·`on Destroy` 안.
  - `Launch` 없이 `Later();`는 여전히 S0422다.
- **VM(`VmLaunchTests.cpp` — SparksVm, session):**
  - 진입 끝에 요청 순서대로 시작하고 첫 조각이 돈다.
  - 다음 `NextTick` 뒤 재개된다.
  - 첫 조각의 `Launch`는 같은 비우기에서 시작한다.
  - CallSync(중첩) 안의 `Launch`.
  - 시작 전 `CancelWaitingCalls`가 요청을 지우고 그 수를 센다.
  - 시작 뒤 대기 중 취소, 파괴의 취소.
  - 큐 상한 fault.
  - 실행 수 예산을 넘으면 건너뛴다.
  - 인자 Ref·Buf가 시작한 실행에 넘어가고, 지운 요청은 놓인다.
  - 형식 23 모듈을 읽는다.
- **ScriptRuntime(`ScriptLaunchTests.cpp`):** 재정의 가능 함수가 있는 fixture(`ScriptObjectProbe`)를 쓴다. C++가 재정의를 부르면 Sparks `override fn`이 `Launch(Later())`를 한다. `Later`는 `NextTick` 뒤 엔진 함수를 부른다. 다음 프레임에 그 호출이 닿는다. `CancelPendingCalls(object)`를 그 전에 부르면 닿지 않는다(시작 전·시작 뒤 둘 다).
