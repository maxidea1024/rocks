# ScriptRuntime 설계 — EI10 native 재정의·interface 구현

## 33. 계획(EI10 — 개정 385, 설계 리뷰 반영 포함)

연동 목록 EI10 행(SparksEngineIntegration 3절)의 설계다. 다음 둘을 구현하고, World 밖 객체의 Sparks instance 경계를 정한다.

- C++ 가상 함수를 Sparks `override fn`이 재정의하는 dispatch: 함수 리플렉션 FR3 `ScriptOverridable`. 동기 호출·반환이고, bool 반환은 FD13대로 `Result<bool>`이다.
- Sparks class의 엔진 interface 구현: 인터페이스 리플렉션 IF3 `ScriptImplemented`.

기다리는 소비자는 AiRuntime AI7(AID63 — BT 스크립트 노드)과 StateTree SR7(스크립트 노드)이다.

### 33.1 지금 코드(2026-12-17 확인)

| 부분 | 있는 것 | 없는 것 |
|---|---|---|
| 메타 컴파일러 | `ScriptExtensible`(실효 — 상속 포함, descriptor flag), FD1의 "부모 리플렉션 함수 재선언 금지", IR-D14의 interface 구현 override 리플렉션 | `ROCKS_FUNCTION(ScriptOverridable)`(지금은 RMC2000 모르는 지정자 — FD12 예약), 대리 클래스 생성, schema `overridable` 출력 |
| ObjectRuntime | `RuntimeFunctionOps::invokeBase` 칸(null 예약 — interface 등록만 거부, `TypeRegistryRegisterInterface.cpp:39`, 생성 코드는 안 씀), `InterfaceImplFlags::ScriptImplemented`(조회 쪽은 `ObjectCast`가 `Success(nullptr)` — `Interface.h:102`, `ObjectRegistry.cpp:360`) | 대리 생성 함수, 스크립트 dispatch hook, ScriptImplemented 항목 등록 |
| Sparks 컴파일러 | schema 함수 `overridable` 읽기(`BindingSchema.cpp:798`), `override fn`의 대상·시그니처 검사(S0314–S0316 — `BindDeclarations.cpp` `CheckOverride`, `override fn`도 다시 재정의 대상 — SL 3.2), 엔진 interface 구현 검사(S0324, NativeOnly 거부 S0322), 효과 문맥(S0602) | 기반 구현 호출 문법, 순수 가상 엔진 함수의 구현 강제, const 재정의 규칙, bytecode의 재정의·interface 표 |
| bytecode(형식 20) | `VirtualFunction` 참조(Sparks `open`·`override`·interface 메서드) | 클래스가 재정의한 엔진 FunctionId, 구현한 엔진 interface |
| SparksVm | `VmExecution::CallNested`(`Vm.cpp:158` — 깊이별 예비 stack, 예산·깊이 공유), session의 hook·`$init` 사슬과 spawn 범위(`BeginSpawn` — 열린 범위의 instance만)가 쓴다. `Call`은 실행 중이면 거부 | 아무 instance나 받는 동기 중첩 호출, 반환 값 꺼내기 |
| ScriptRuntime | Sparks 클래스 ops가 기반 `construct`를 그대로 씀, 추상 C++ 기반은 Unsupported "a proxy class arrives with FR3"(`ScriptClasses.cpp:5954`), 묶이지 않은 Registry의 생성은 Attach가 WrongContext | 재정의 dispatch, interface 구현 등록 |

### 33.2 UE 대응

| UE | 위치(UE 5.8) | Rocks |
|---|---|---|
| `BlueprintNativeEvent`(C++ `_Implementation` 본문 + BP 재정의) | `EpicGames.UHT/Specifiers/UhtFunctionSpecifiers.cs:60` | 본문 있는 `virtual` + `ScriptOverridable` |
| `BlueprintImplementableEvent`(본문 없음) | 같은 파일 88행 | 순수 가상(`= 0`, `Abstract` 클래스) + `ScriptOverridable` |
| 생성 thunk가 `ProcessEvent`로 BP 재정의를 찾고 없으면 `_Implementation` | `UhtHeaderCodeGeneratorCppFile.cs:2429`·2480행 | 생성 대리 클래스 `ScriptProxy<X>`가 재정의를 찾고 없으면 기반 C++ 구현 |
| BP "Add call to parent function" | `K2Node_CallParentFunction` | Sparks `base.F(...)`(e10-D5) |
| const BP 함수의 멤버 쓰기 컴파일 오류 | Kismet 컴파일러 | const 엔진 함수 재정의의 객체 쓰기 S0602(e10-D6) |
| BP 자식이 부모 BP의 NativeEvent 구현을 다시 재정의 | — | Sparks `override fn`의 재정의(SL 3.2 그대로, e10-D10) |
| BP가 구현한 interface(`FImplementedInterface::bImplementedByK2`) | `Runtime/CoreUObject/Public/UObject/Class.h:3788` | `InterfaceImplFlags::ScriptImplemented` 항목(IF3) |
| `Cast<IFoo>`가 BP 구현에서 null, `Execute_` 정적 함수로 호출 | `Casts.h:146`, 생성 `Execute_*` | `ObjectCast<I>`가 null, interface 함수 `FunctionCall`(IF1c thunk)이 dispatch |

### 33.3 결정

- **e10-D1 C++ 표시와 제약(UiToolkit 7.3 (f)·FD13 정본, 구체화).** `ROCKS_FUNCTION(ScriptOverridable)`은 다음을 모두 만족해야 한다. 어기면 메타 오류이고, 번호는 함수 대역 27xx에 잇는다.
  - RMC2710: 함수가 `virtual`이고 `final`이 아니다.
  - RMC2711: 소유 클래스가 실효 `ScriptExtensible`이고 `final`이 아니다.
  - RMC2712: 순수 가상(`= 0`)이면 소유 클래스가 `Abstract`이고 반환이 `void`나 `Result<T>`다.
  - RMC2713: `Static`·`Cheat`·`Authority`·`EditorOnly`와 같이 쓸 수 없다. EditorOnly 함수는 게임 빌드에 대리 칸이 없다.
  - RMC2714: interface에 선언한 함수에는 쓸 수 없다. Sparks 구현은 IF3 slot 표가 맡는다.
  - interface 구현 override(IR-D14):
    - 구현 클래스 C가 interface 함수의 override를 리플렉션하면 `ScriptOverridable`을 붙일 수 있다. 그러면 Sparks가 C의 native 구현을 재정의한다(IR-D14 그대로).
    - 그 함수의 FunctionId와 대리 재정의 표의 키는 interface 함수 ID다(slot ID와 같다 — IR-D4 개정 8).
    - binding schema는 C의 항목에 그 함수를 interface 함수 ID·`overridable: true`·새 key `interface`(interface 이름)로 싣는다. Sparks 이름 공간에는 interface 멤버로 한 번만 보인다(RMC2605 그대로).
  - 파생 클래스의 재표시는 따로 번호를 두지 않는다. 부모 리플렉션 함수를 파생이 다시 `ROCKS_FUNCTION`으로 선언하면 FD1이 이미 오류로 막는다(UE `UhtFunction.cs:862-873`). 그래서 재정의 가능 여부는 처음 선언한 클래스가 정한다. 파생의 리플렉션하지 않은 C++ override는 허용한다.
  - `ScriptOverridable`은 노출을 포함한다: binding schema 함수 항목에 `overridable: true`로 나오고 Sparks가 부를 수 있다(`ScriptCallable`을 따로 쓰지 않는다).
    - 순수 가상이면 `abstract: true`를 더한다.
    - `const` 멤버 함수면 `const: true`를 더한다.
    - 둘 다 새 key이고(SL 10.2 함수 표), binding schema 버전과 descriptor schema 버전을 하나씩 올린다.
  - 런타임 schema는 `FunctionFlags::ScriptOverridable`(새 bit)을 싣는다(링크 대조 — e10-D11).
  - 매개변수·반환 형식 규칙은 `ScriptCallable` 함수와 같다(SparksBinding B4·B14). `async`는 없다(엔진 함수는 동기다). 그래서 Sparks `async override fn`은 기존 S0316 시그니처 불일치로 막힌다.
- **e10-D2 대리 클래스 `ScriptProxy<X>`.** Core에 선언만 둔다: `template <class T> class ScriptProxy;`(새 `Object/ScriptProxy.h`). 메타 컴파일러는 `ScriptOverridable` 함수가 있는(상속 포함) 실효 `ScriptExtensible` 클래스 X마다 X의 생성 .cpp에 다음을 만든다.
  - `template <> class ScriptProxy<X> final : public X`와 `using X::X;`.
  - 필드를 더하지 않는다: `static_assert(sizeof(ScriptProxy<X>) == sizeof(X) && alignof(ScriptProxy<X>) == alignof(X))`.
  - 사슬의 모든 `ScriptOverridable` 함수를 재정의한다. 본문은 33.4절이다.
  - 접근: `ROCKS_GENERATED_BODY`가 `template <class> friend class ScriptProxy;`를 선언해 private 가상 함수도 재정의·기반 호출할 수 있다. 접근 수준 제한은 두지 않는다(FD1 그대로).
  - 대리는 등록하지 않는다. TypeId·스키마·생성 메타데이터가 없다(7.3 (f)).
- **e10-D3 실행 정보 `RuntimeTypeOps::scriptProxy`.** 새 struct `RuntimeScriptProxyOps`를 둔다.
  - `construct`: X의 `construct`와 같은 시그니처로 `ScriptProxy<X>`를 만든다. X가 추상이어도 있다.
  - `baseCalls`: `Span<const RuntimeScriptBaseCall>`이고 항목은 `{Guid functionId; invoke}`다.
    - `invoke`는 `RuntimeFunctionOps::invoke`와 같은 시그니처다. 대리의 직접 기반으로 한정 호출(`self->X::F(...)`)한다. C++ 이름 조회가 X와 그 조상 가운데 가장 가까운 구현을 고른다. X가 리플렉션하지 않고 다시 구현한 것도 포함한다.
    - 순수 가상 함수는 항목이 없다.
  - 등록은 `construct`가 있으면 `baseCalls` 함수가 클래스 사슬의 `ScriptOverridable` 함수(또는 IR-D14 interface 함수)인지 본다(InvalidArgument).
  - Sparks 클래스 등록(SR-D8)은 기반 ops의 `scriptProxy`를 그대로 물려받고, `ops.construct`에 `scriptProxy.construct`를 쓴다. 대리가 없는 기반(재정의 함수 없음)은 지금처럼 `construct`다.
  - native 파생 등록(`RegisterNativeClass` — `NativeClass.h`)은 `scriptProxy`를 물려받지 않는다. 물려받으면 파생 Z 대신 `ScriptProxy<X>`를 만든다.
  - Sparks는 native 파생 클래스를 기반으로 삼을 수 없다. native 파생은 binding schema에 없다. 그래서 재정의가 조용히 dispatch되지 않는 경로는 없다.
  - 추상 C++ 기반:
    - `scriptProxy.construct`가 있으면 받는다. 구체 Sparks 클래스가 모든 `abstract` 함수를 재정의했는지는 컴파일러가 보장한다(e10-D6).
    - 대리도 없으면 지금 Unsupported를 둔다. 문구는 "the C++ base class is abstract and has no script overridable functions"로 고친다.
  - 클래스 기본값 레코드는 지금처럼 X의 생성자로 만든다(7.3 (f) — vtable만 다르다). 추상 X의 기본값은 `scriptProxy.construct`로 만든다. 레코드는 같다.
- **e10-D4 `RuntimeFunctionOps::invokeBase` 칸은 없앤다(FD13 개정).**
  - 기반 구현은 "가장 가까운 C++ 구현"이어야 한다. Sparks 클래스가 X의 C++ 파생 Y를 기반으로 하고 Y가 F를 다시 구현했으면 `base.F()`는 `Y::F`를 불러야 한다. 함수 ops(X 소유)의 칸은 이것을 알 수 없고, 대리(`ScriptProxy<Y>`)만 안다. 그래서 기반 호출은 e10-D3 `baseCalls`가 맡는다.
  - `FunctionCall::InvokeBase()`(새 API)는 대상 실제 타입의 lease ops에서 `scriptProxy.baseCalls`의 그 FunctionId 항목을 찾아 부른다. 대상 해석 규칙과 오류는 `Invoke`와 같다. 항목이 없으면 Unsupported다(순수 가상이거나 재정의 함수가 아니다).
  - 예약 칸과 interface 등록의 거부 검사는 지운다(legacy 고려 없음). FunctionReflection FD7·FD13 문장도 고친다.
- **e10-D5 Sparks 기반 구현 호출 `base.F(args)`.** `base`를 예약어로 둔다(SL 3.7 부록 A — `this`와 같은 자리, 이름으로 쓰면 기존 예약 이름 진단).
  - `base.F(...)`는 `override fn F`의 본문 안에서 같은 이름 F만 부른다.
  - 다른 함수, 다른 자리, `base` 단독 식은 새 S0327이다. UE parent 호출과 같은 범위이고, 다른 함수의 기반 호출은 아직 쓸 곳이 없다.
  - 대상은 정적으로 고른다. 기반 사슬에서 가장 가까운 F다.
    - Sparks `open fn`·`override fn`이면 비가상 `Function`·`ImportedFunction` 참조다(새 형식 없음).
    - 엔진 함수면 새 참조 종류 `NativeBaseFunction`이다(형식 21 — 선언 ID·주인 TypeId를 싣는다). host는 `FunctionCall::InvokeBase`로 묶는다.
    - 엔진 함수가 `abstract`면 S0327이다. 부를 본문이 없다.
- **e10-D6 Sparks 컴파일 규칙 둘.**
  - 순수 가상 구현 강제: 구체 Sparks class가 기반 사슬에 남은 `abstract` 엔진 함수를 `override fn`으로 구현하지 않으면 새 S0328이다. S0324 interface 미구현과 같은 모양으로, 빠진 함수마다 하나다. Sparks에는 추상 class가 없으므로 모든 class가 구체다.
  - const 재정의: schema `const: true` 엔진 함수의 `override fn` 본문은 새 문맥 "an override of a const engine function"이다. SL 3.13 문맥 표에 행을 더한다. 객체 쓰기(this 필드 쓰기 포함)와 생성·발행·자원 획득을 쓸 수 없고, 어기면 S0602다(직접이면 그 자리, 호출이 가져오면 그 호출). 호출자의 const 계약(frame invoke가 Resolve 읽기)을 지킨다.
  - S0329: 엔진 기반이 이미 C++로 구현한 interface를 Sparks class가 다시 base 목록에 쓴다. IR 단일 하위 객체 규칙과 맞추고, C++ 구현의 재정의는 IR-D14 `ScriptOverridable` override로만 한다.
- **e10-D7 bytecode 형식 21.**
  - CLASS 항목에 `firstNative`·`nativeCount`를 더한다. 범위는 새 `classNatives` 표다.
  - 항목은 `{kind(Override·Interface), owner(BytecodeStableId), function(BytecodeStableId — 엔진 FunctionId, IR-D14 재정의와 interface 구현은 interface 함수 ID), body(uint32 — 이 모듈 함수 표 번호)}`다.
    - `owner`는 재정의면 함수를 선언한 엔진 클래스 TypeId이고, IR-D14 재정의면 구현 클래스 C이고, interface 구현이면 interface TypeId다.
  - interface 구현은 그 class가 직접 base 목록에 쓴 엔진 interface와 그 조상 interface의 모든 함수를 펼쳐 싣는다. 상속분은 기반 Sparks class의 항목이다. (정정 — 41장 33.8.2: 물려받은 interface 함수를 이 class가 재정의하면 그 항목도 싣고, 물려받은 구현은 body NoIndex다.)
  - 참조 종류 `NativeBaseFunction`을 더한다(`BytecodeRefCarriesStableId` 참).
  - verifier 규칙:
    - `body`는 그 class의 메서드여야 한다(이름 `Class.Name`).
    - kind·owner·function은 0이 아니어야 한다(발급 대기 엔진 ID는 없다).
    - 같은 class 안에서 (kind, function)이 겹치면 안 된다.
  - 덤프·읽기·쓰기를 같이 고친다. corpus를 재생성한다.
  - 형식 21보다 옛 bytecode는 읽지 않는다(지금 버전 규칙 그대로).
- **e10-D8 VM 동기 호출 `VmSession::CallSync`.**
  - `Result<VmSyncResult> CallSync(uint32 instance, const VmLinkedModule& module, uint32 function, Span<const uint64> scalars, Span<const uint64> refs, Span<VmBuffer* const> buffers) noexcept`.
  - 실행 중이 아니면 `Call`과 같은 새 진입이다. 실행 중(host 호출 안)이면 `CallNested` 중첩 진입이고, 부른 조각과 예산·호출 깊이를 나누며 발행은 부른 조각 뒤에 전달된다. spawn 범위와 달리 아무 붙은 instance나 받는다. 아래 불변식이 그 근거다.
  - 동기 함수라 정지(Suspended)가 없다. 생기면 verifier 위반이라 InvalidArgument다.
  - `VmSyncResult`는 `VmCallResult`에 반환 값을 더한다. 반환 shape(함수 표의 반환 bank별 slot)만큼 scalar·ref 값을 담고, buffer는 참조 하나를 쥔다(호출자가 놓는다).
  - 격리된 instance는 `skipped`다(지금 규칙).
  - 기존 `Call`의 "실행 중 거부"는 그대로다. 비동기 진입은 중첩하지 않는다.
  - **중첩 불변식과 시험:**
    - (a) 같은 instance 재진입: 바깥 frame이 같은 `this`일 수 있다. VM은 host 호출을 가로질러 필드 값을 레지스터에 캐시하지 않는다. GETF·SETF가 매번 instance 저장소를 읽고 쓴다(지금 구현 — 시험으로 고정한다: 바깥이 읽은 뒤 중첩이 쓴 값을 바깥이 다시 읽는다).
    - (b) 중첩 fault는 그 중첩 실행만 끝낸다. 바깥 frame은 이어서 돈다. fault 계수와 격리(지금 NoteFault 규칙)는 다음 진입부터 효력이 있다. 같은 instance의 바깥 frame은 끝까지 돈다(진행 중인 실행을 중간에 끊지 않는다).
    - (c) 중첩 중 예산 소진은 정지할 수 없으므로 BudgetExceeded fault다. 동기 hook(Awake 등)과 같은 규칙으로 계수한다. 동기 실행의 같은 규칙을 하나로 둔다.
    - (d) native 재귀 상한: VM 깊이 상한은 VM frame 수라 C++ ↔ VM 핑퐁의 native 스택과 다른 session으로 가는 진입(새 진입이라 깊이 0부터)을 막지 못한다. ScriptRuntime dispatch가 스레드 단위 동기 진입 깊이를 센다(`VmMaxSyncNesting = 32` — spawn의 `VmMaxSpawnNesting`과 같은 자리). 넘으면 VM을 부르지 않는다(33.4절 행).
- **e10-D9 dispatch 경로(Core).**
  - `RuntimeExternalInstanceOps`에 둘을 더한다:
    - `overrides(self, functionId) -> bool`: 이 Sparks 타입이 그 엔진 함수를 재정의(또는 interface 구현)했는지. 할당 없음.
    - `invoke(self, ObjectHandle, const Guid& functionId, void* frame) -> ExternalInvokeOutcome`.
  - `ExternalInvokeOutcome{bool called; ErrorCode reason;}`.
    - `called`면 frame에 결과(값 또는 `errorOffset`의 ErrorCode)를 썼다.
    - 아니면 VM을 돌리지 않았거나 결과를 쓰지 못했고, `reason`이 33.4절 표의 원인이다.
    - 실패를 따로 두지 않는다. 변환 실패도 원인 하나로 이 값에 담긴다.
  - 생성 대리와 interface thunk는 Core 함수 `detail::ScriptOverrides(const Object&, const Guid&) -> ScriptOverrideCheck`와 `detail::InvokeScript(Object&, const Guid&, void* frame) -> ExternalInvokeOutcome`을 부른다.
  - **스레드 판정이 먼저다.** `ScriptOverrides`는 먼저 `registry_`의 소유 스레드인지 본다. 아니면 타입 정보를 읽지 않고 `OffThread`를 돌려준다(reload의 revision 등록과 경쟁하지 않는다).
    - 그다음 슬롯의 타입 레코드를 읽는다. Registry 소유 스레드 상태라 잠금이 없다(`TypeRegistry::Acquire`를 쓰지 않는다).
    - 결과는 `{NotOverridden, Overridden, OffThread, NotReady}`다. Registry 밖 객체(기본값 레코드·직접 construct)는 `NotOverridden`이다. 생성자 안 가상 호출은 동적 타입이 아직 대리가 아니라 대리에 닿지 않고, 물리 소멸 중(Reclaiming)은 `NotReady`다(개정 390).
  - 함수 ID 상수는 생성 코드가 `static constexpr Guid`로 갖는다(대리가 schema를 찾지 않는다).
  - **수명 불변식:**
    - 대리를 부르는 C++ 호출자는 그 객체에 닿을 수 있는 문맥이다(Borrow, 또는 소유 스레드의 생존 보장 문맥 — Object 참조를 쥔 C++ 코드의 지금 규칙). Borrow는 공유 계수라 Sparks의 `this` 필드 접근을 막지 않는다.
    - `CallSync` 동안 GC Collect와 reload 적용은 없다. 둘 다 VM 실행 밖에서만 돈다(Collect는 프레임 경계, reload 적용은 실행 중이면 Busy — 지금 규칙, 시험으로 고정).
    - 재정의 안에서 Sparks가 `this`를 Destroy하면 DestroyRequested까지만이다(지연 파괴 — 지금 규칙). 그래서 C++ 호출자의 `this`는 호출이 끝날 때까지 살아 있다.
    - Detach는 실행 중이면 InvalidArgument이고, release hook의 Detach는 물리 파괴(실행 밖)에서만 일어난다. 그래서 중첩 안에서 같은 instance가 떼어지지 않는다.
- **e10-D10 ScriptRuntime dispatch(host).**
  - 클래스 레코드는 형식 21 `Override` 항목으로 `FunctionId → (모듈, 함수 번호)` 표를 만든다.
    - 사슬을 합친다: 기반 Sparks class 표 뒤에 자기 표를 놓고, 같은 ID는 자기 것이다.
    - Sparks 재정의를 다시 재정의하는 것은 SL 3.2 규칙(`override fn`도 재정의 대상)이 허용한다.
    - `overrides`는 이 표의 이진 탐색이다.
    - 기반 Sparks 모듈이 R1·R2로 바뀌면 그 기반을 쓰는 파생 class 레코드의 합친 표도 다시 만든다(의존 재구성 — 등록 순서의 지금 의존 표를 쓴다).
  - Sparks 안의 호출 경로(엔진 함수 F를 재정의한 class에서):
    - 정적 수신자 타입이 Sparks class이고 이름 조회가 Sparks 메서드(그 `override fn`)를 잡으면 `VirtualFunction` 참조다. VM 안에서 수신자 사슬로 고르고 host를 거치지 않는다.
    - 정적 타입이 엔진 타입이면 `NativeFunction`이다. `FunctionCall::Invoke` → 가상 호출 → 대리 → 중첩 진입이다.
    - 둘 다 같은 구현에 닿는다.
  - `invoke` 순서:
    1. 묶음 상태를 본다(33.4절 표 — runtime·session·instance·모드·깊이).
    2. frame 매개변수를 VM 인자로 바꾼다. `InvokeFromWindow`(VM 창 → frame)의 역방향이고 같은 칸 규칙을 따른다: 수학 미러, 엔진 struct는 struct 버퍼, 객체는 Ref bank, Text·Name·Tag는 각 경로.
    3. `CallSync`로 부른다.
    4. 반환 값을 frame 결과 칸에 쓴다. `WriteFunctionResult`(frame → VM 창)의 역방향이다. `Result<T>`의 Sparks `Error` case(`Ended`·`errorCode`)는 frame `errorOffset`의 ErrorCode다(EI2f1 case 번호 규칙의 역).
  - 비용: 호출마다 frame 생성과 struct·문자열 인자의 VM buffer 할당이 생긴다(UE `ProcessEvent` Parms와 같은 급). 재정의가 없으면 `overrides` 탐색 하나만 든다.
  - 런타임 매개변수 형식 표는 등록 때 한 번 만든다. 엔진 함수 schema의 `parameters`와 `RuntimeParameterOps`다.
- **e10-D11 링크 대조.** 재정의 표는 컴파일 때 엔진 schema로 검사했지만, 그 뒤 C++ 시그니처가 바뀔 수 있다. host는 클래스 등록 때 `classNatives` 항목마다 다음을 대조하고, 어긋나면 클래스 등록 거부다(원인 Error — "Sparks class {Class} overrides {Function}, which is no longer overridable or has a different signature; recompile the script").
  - 함수가 owner 타입 사슬(또는 interface)에 있다.
  - `FunctionFlags::ScriptOverridable`(interface 구현이면 interface 함수)이다.
  - VM 함수의 매개변수·반환 bank 모양이 엔진 schema 매개변수의 변환 모양과 같다.
- **e10-D12 IF3 interface 구현 등록과 호출.**
  - dispatch 원천은 하나다: 형식 21 `Interface` 항목이다. 등록이 그 항목으로 TypeSchema `slots`를 만들므로 둘이 어긋나지 않는다.
  - Sparks 클래스 TypeSchema의 `interfaces`는 기반 표 뒤에 자기 `ScriptImplemented` 항목을 더한 펼친 표다.
    - 항목은 `{interfaceType, thisOffset = 0, slots, flags = ScriptImplemented}`다.
    - `slots[i]`는 C++ 항목과 같이 interface 함수 i 자신의 ID다(45장 e-D2 정정 — 원문은 "구현한 Sparks 함수의 FunctionId"였으나 구현 메서드의 manifest ID는 bytecode에 없고 발급 대기면 0이며, 호출은 host 표가 interface 함수 ID로 잇는다). 조상 interface 항목도 같은 규칙으로 따로 싣는다(C++ 표와 같은 펼침).
    - 등록은 `ScriptImplemented` 항목을 `externalInstance.invoke`가 있는 클래스에서만 받는다(아니면 InvalidArgument). slot 수가 interface 함수 수와 같아야 한다.
  - IF1c interface thunk는 항목을 찾은 뒤 분기한다.
    - C++ 항목은 지금처럼 `ObjectCast`와 가상 호출이다. IR-D14 재정의는 그 가상 호출이 대리에 닿는다.
    - `ScriptImplemented` 항목은 `detail::InvokeScript(object, interface FunctionId, frame)`다.
  - host는 interface FunctionId를 `Interface` 항목 표로 Sparks 함수에 잇는다. 재정의 표와 같은 표에 kind로 둔다(45장 e-D4 정정 — 원문은 "따로"). IR-D14 재정의도 키가 interface 함수 ID라 같은 class에서 두 표에 같은 ID가 있을 수 없다(S0329).
  - 결과 규칙은 순수 가상과 같다(33.4절 — interface 함수는 본문이 없다).
  - C++의 `ObjectCast<I>`는 null을 돌려준다(IR-D7 그대로). `Implements`·Sparks `is`·`as?`는 표로 참이다.
- **e10-D13 reload.**
  - 재정의·interface 구현 표는 클래스 레코드의 실행 정보다. dispatch가 호출 때 레코드를 읽으므로 R1(본문)·R2(제자리)는 새 표로 바꾸기만 한다. 대리 클래스와 vtable은 같다.
  - 재정의 추가·삭제도 R2다. 재정의를 지우면 다음 호출부터 C++ 기반 구현이다. 순수 가상의 구현 삭제는 S0328로 컴파일이 막는다.
  - 구현한 interface 집합이 바뀌면 TypeSchema `interfaces`가 바뀐다. 이것은 새 타입 revision이므로 필드 모양 변경과 같은 R3 instance 재생성으로 적용한다(EI6c — `RegisterRevision` 뒤 재생성). 거부하지 않는다. VM plan은 엔진 interface를 보지 않으므로(기반 이름만 본다) 모듈 판정과 겹치지 않는다.
- **e10-D14 World 밖 경계.**
  - Sparks instance(VM 저장소가 붙은 객체)는 ScriptRuntime이 묶인 Registry에만 있다: 게임·Tryout World, 편집 World(편집 모드), BindRegistry 임시 Registry. 묶이지 않은 Registry에서는 Attach가 WrongContext로 생성을 막는다(지금 코드 — 바꾸지 않는다).
  - 에셋 범위 Registry에는 Sparks 클래스 객체가 없다. 에셋이 Sparks 동작을 쓰려면 클래스 참조(`ClassRef<X>` — Sparks 클래스 TypeId)와 값 묶음(`PropertyBag` — Sparks 필드 값)을 저장한다. 실행 쪽(World 범위)이 그 클래스의 객체를 World Registry에 만들고 값을 적용한다. UE BP 노드 `bCreateNodeInstance`를 component마다 만드는 것과 같다.
  - 값 묶음의 저장·편집 형식과 instance 수명(공유·instance마다)은 첫 소비자 AI7(AID63)과 SR7이 각 설계에서 정한다. EI10은 그 둘이 쓸 기반을 확인하는 시험만 둔다: World 범위 생성, `ClassRef` 왕복, PropertyBag 값 적용.
  - Sparks 노드는 Game lane 전용이다. worker 스레드에서 도는 실행(UE Mass StateTree 같은 것)은 33.4절 첫 행에 걸린다. AI7·SR7 알림에 넣는다.
- **e10-D15 편집 모드.**
  - 편집 모드(편집 World·임시 Registry)에서 스크립트는 Construct hook만 실행한다(35장 f3c). 그래서 dispatch는 VM이 이미 실행 중일 때만 VM을 부른다. 즉 Sparks hook 실행 안에서 C++을 거쳐 온 중첩 호출이다. UE construction script가 BP 함수를 부르는 것과 같다.
  - VM 밖에서 온 호출(편집기 C++이 객체의 가상 함수를 부름)은 VM을 부르지 않는다(33.4절 행). 부르는 쪽이 구간을 열어 허용하는 길은 EI13a다([55장](55-EI13.ko.md) — 구현 전).

### 33.4 대리 함수 본문과 결과 규칙

본문 있는 F의 생성 본문:

```cpp
Result<bool> ScriptProxy<BtDecoratorScript>::CheckCondition(const BtConditionContext& context) {
    const ScriptOverrideCheck check = rocks::detail::ScriptOverrides(*this, CheckConditionId);
    if (check == ScriptOverrideCheck::OffThread) {
        rocks::detail::ReportOffThreadOverride(ProxyName, "CheckCondition", offThreadReported_CheckCondition);
    }

    if (check != ScriptOverrideCheck::Overridden) {
        return BtDecoratorScript::CheckCondition(context);
    }

    BtDecoratorScript_CheckConditionFrame frame(...);   // FD7 frame — 매개변수 복사
    const ExternalInvokeOutcome invoked = rocks::detail::InvokeScript(*this, CheckConditionId, &frame);
    if (!invoked.called) {
        return BtDecoratorScript::CheckCondition(context);
    }

    return frame.TakeResult();   // 결과 칸 또는 errorOffset의 ErrorCode
}
```

순수 가상 `Result<T>`의 생성 본문(`void`면 `!called`·`NotOverridden`에서 아무것도 하지 않고 돌아간다):

```cpp
Result<bool> ScriptProxy<BtDecoratorScriptBase>::Evaluate(const BtConditionContext& context) {
    const ScriptOverrideCheck check = rocks::detail::ScriptOverrides(*this, EvaluateId);
    if (check == ScriptOverrideCheck::OffThread) {
        rocks::detail::ReportOffThreadOverride(ProxyName, "Evaluate", offThreadReported_Evaluate);
        return Result<bool>::Failure(ErrorCode::WrongThread);
    }

    if (check == ScriptOverrideCheck::NotOverridden) {
        return Result<bool>::Failure(ErrorCode::WrongContext);   // Registry 밖 객체 — 아래 표
    }

    BtDecoratorScriptBase_EvaluateFrame frame(...);
    const ExternalInvokeOutcome invoked = rocks::detail::InvokeScript(*this, EvaluateId, &frame);
    if (!invoked.called) {
        return Result<bool>::Failure(invoked.reason);
    }

    return frame.TakeResult();
}
```

| 상황 | `reason` | 진단 | 본문 있는 F | 순수 가상 `void` | 순수 가상 `Result<T>` |
|---|---|---|---|---|---|
| Registry 소유 스레드(Game lane)가 아님 — 대리는 Sparks 객체에만 있으므로 재정의 여부와 무관하게 계약 위반 | WrongThread | Error 한 번(대리 클래스·함수마다 — "A script overridable function {Class}.{Function} of a Sparks object was called off the game thread") | C++ 구현 | 아무것도 안 함 | WrongThread |
| Registry 밖 객체(기본값 레코드·직접 construct — 개정 390) | — (`NotOverridden`) | 없음(스크립트 instance가 없다) | C++ 구현 | 아무것도 안 함 | WrongContext |
| 공개 전 객체(생성 트랜잭션 staged — VM 해석이 StaleHandle) | NotReady | 없음 | C++ 구현 | 아무것도 안 함 | NotReady |
| instance가 붙지 않음(Attach 전·Attach 실패) 또는 뗌(Detach 뒤 — 수명 끝의 C++ 가상 호출) | NotReady | 없음 | C++ 구현 | 아무것도 안 함 | NotReady |
| runtime·session 없음(EndWorld 뒤, 묶이지 않음) | NotReady | 없음 | C++ 구현 | 아무것도 안 함 | NotReady |
| 다른 접근 문맥(다른 World 범위의 호출) | WrongContext | Error(계약 위반 — 지금 접근 검사 문구) | C++ 구현 | 아무것도 안 함 | WrongContext |
| 편집 모드이고 VM 밖에서 온 호출(e10-D15 — 레벨 편집 World의 `EditorScriptScope` 안은 제외, [55장](55-EI13.ko.md)) | WrongContext | 없음(정의된 편집 계약) | C++ 구현 | 아무것도 안 함 | WrongContext |
| 스레드 동기 진입 깊이 초과(e10-D8 (d)) | CapacityExceeded | Error 한 번(클래스·함수마다) | C++ 구현 | 아무것도 안 함 | CapacityExceeded |
| reload 재생성 종료 중(`ending_`) | Busy | 없음 | C++ 구현 | 아무것도 안 함 | Busy |
| 격리된 instance(`skipped`) | DependencyFailed | 격리 때 이미 남김 | C++ 구현 | 아무것도 안 함 | DependencyFailed |
| VM fault(예산 소진 포함 — e10-D8 (b)·(c)) | DependencyFailed | session fault 로그(지금 규칙) | C++ 구현 | 아무것도 안 함 | DependencyFailed |
| 인자·반환 변환 실패 | 그 오류(OutOfMemory 등) | Error(계약 위반, 원인 코드) | C++ 구현 | 아무것도 안 함 | 그 오류 |

- Sparks가 반환한 `Error` case는 실패가 아니다(`called` 참). 그 ErrorCode가 결과다(스크립트의 정상 실패).
- `void` 순수 가상이 결과를 낼 길이 없는 것은 UE ImplementableEvent(구현 없으면 아무것도 안 함)와 같다.
- interface thunk(`ScriptImplemented`)는 순수 가상 열을 따르고, 대상 해석 오류(IR-D7 목록)는 지금처럼 thunk가 먼저 돌려준다.

### 33.5 단계

| 단계 | 내용 | 완료 조건 |
|---|---|---|
| EI10a C++ 표시·대리 | 메타(clang 앞단과 헤더 앞단 둘 다): `ScriptOverridable` 지정자·RMC2710–2714·IR-D14 표시·schema `overridable`·`abstract`·`const`·`interface`·descriptor flag·`FunctionFlags::ScriptOverridable`, `ScriptProxy<X>` 생성(e10-D2)·`static_assert`, `RuntimeScriptProxyOps`(e10-D3) 생성. Core: `Object/ScriptProxy.h`, `RuntimeExternalInstanceOps::overrides`·`invoke`, `detail::ScriptOverrides`·`InvokeScript`·`ReportOffThreadOverride`, `FunctionCall::InvokeBase`, `invokeBase` 칸 삭제(e10-D4), 등록 검사 | meta 시험(규칙마다 양성·음성, 생성 코드 컴파일, sizeof 단언, private 가상, IR-D14 override), ObjectRuntime 시험(가짜 external ops로 재정의 있음·없음·OffThread·`called` 거짓, InvokeBase가 가장 가까운 C++ 구현 — X·Y 사슬과 리플렉션하지 않은 재구현, 추상 기반 대리 생성, native 파생이 대리를 물려받지 않음) |
| EI10b 언어·bytecode(41장 33.8절 — b1 형식 21, b2 언어: b2a `base`·b2b 재정의 규칙·b2c const 재정의) | `base` 예약어·`base.F` 검사(S0327)·순수 가상 구현 강제(S0328)·const 재정의 문맥(S0602 새 행)·이미 구현한 interface(S0329), schema 새 key 읽기, SL 문서(3.2·3.7·3.9·3.13·10.2), 형식 21 `classNatives`·`NativeBaseFunction`(e10-D7), verifier·덤프·corpus | 컴파일러 시험(규칙마다 양성·음성·golden), conformance expect 재생성, verifier 음성 |
| EI10b3 ScriptHost 가상 호출(EI2 잔여 — 41장 33.8.7) | ScriptHost `VirtualFunction` 묶기·`ResolveVirtual`(Sparks 클래스 메서드 표 사슬 합침) | ScriptRuntime 시험: 엔진에서 `open`·`override` fn과 Sparks interface 호출(같은 모듈·다른 모듈 기반), 파생 재정의 선택, 죽은 수신자, 표에 없는 이름 |
| EI10c VM 동기 호출(43장 33.9절) | `CallSync`·`VmSyncResult`(e10-D8) | VM 시험(소스 컴파일이 필요해 `ScriptRuntime/Tests` — e10c-D8): 새 진입·중첩 진입(예산·깊이 공유, 발행 순서), 같은 instance 재진입의 필드 재읽기, 중첩 fault 뒤 바깥 계속, 중첩 예산 소진, 반환 bank별, buffer 소유, 격리 skipped |
| EI10d FR3 dispatch(44장 33.10절 — d1 등록·d2 호출·reload — d3는 d2에 합침) | ScriptRuntime 재정의 표·`overrides`·`invoke`(e10-D10), 링크 대조(e10-D11), 33.4절 결과 표, 스레드 동기 진입 깊이, 편집 모드(e10-D15), 추상 기반 수용, `NativeBaseFunction` 묶기, reload 표 교체·의존 재구성(e10-D13) | ScriptRuntime 시험: fixture `ScriptExtensible` 클래스(본문 있는 `void`·값 반환·`Result<bool>`·순수 가상·const)를 Sparks가 재정의 — C++ 호출·Sparks 호출(`VirtualFunction`·중첩)·`base.F`·Y 사슬·Sparks 재정의의 재정의, 33.4절 행마다, 링크 대조 거부, R2로 재정의 추가·삭제, Collect·reload가 실행 중 돌지 않음 |
| EI10e IF3 | `ScriptImplemented` 항목 등록·thunk 분기·host 연결(e10-D12), Interface 항목 NoIndex 잇기(41장 33.8.2), IR-D14 재정의, interface 집합 변경 R3 재생성(e10-D13) | ScriptRuntime 시험: Sparks class가 엔진 interface 구현 → interface `FunctionCall`, `Implements`·`is`, `ObjectCast` null, 조상 interface, IR-D14 C++ 구현 재정의, 33.4절 순수 가상 열, reload로 interface 추가·삭제 |
| EI10f 경계·정리 | e10-D14 기반 시험(World 범위 생성·`ClassRef`·PropertyBag), 연동 목록 EI10 행·SE 항목, FunctionReflection FD7·FD13·InterfaceReflection IR-D4·IR-D14·IF3 문장, AiRuntime·StateTree 알림(Game lane 전용 포함) | 시험 통과, 문서 |

순서는 a → b(b1 → b2 → b3) → c → d → e → f다. a·b·c는 서로 의존하지 않지만, 리뷰를 한 단계씩 받으므로 이 순서로 간다. 단계마다 상세 절(33.6 이후)을 먼저 쓰고 구현한다.

### 33.6 EI10a 상세 — C++ 표시와 대리 클래스(개정 386, 리뷰 반영 387)

코드 확인(2026-12-17):
- 함수 frame struct(`RocksFrame_…`)는 소유 클래스의 생성 .cpp에만 있다. invoke thunk는 생성 헤더의 `GeneratedType<T>` 안에 선언되고 .cpp에 정의된다(`CppEmitter.Functions.cs:42-48`).
- 빌드 기본 메타 앞단은 header다(`Rocks.Build.Cli/MetadataFrontEnd.cs` — clang을 돌리지 않는다). shadow는 두 앞단 생성물을 byte로 대조한다.
- 클래스 생성 ops는 `construct(void*, Allocator&) -> Object*`이고, `destroy`는 `static_cast<T*>(object)->T::~T()`다(`RuntimeTypeOps.h:1431-1446`). `~Object`는 가상이 아니다.
- Sparks 클래스 등록은 `ops.destroy = baseOps.destroy`를 물려받는다(`ScriptClasses.cpp:6641`).
- clang AST의 `"virtual"`은 키워드를 썼는지다. `override`만 쓴 override는 `OverrideAttr`로 본다. clang 앞단에는 `final`(`FinalAttr`) 판정이 아직 없다.
- 헤더 앞단의 리플렉션 함수는 `ParsedFunction`이다(`Virtual`, `TrailingTokens`의 `= 0`·`override`·`final`). 같은 이름 멤버와 표지 없는 함수는 `ParsedType.OtherFunctions`(`ParsedMemberFunction`)에 있다.
- `Object::registry_`·`handle_`·`ValueAllocator()`는 private이다(friend는 `ObjectRegistry`·`SetterAccess` — `Object.h:155-166`).
- `String`은 복사 생성·대입이 지워져 있다(`Core/Text/String.h:17-18`). 값 복사는 `detail::TryCopyValue`(`Object/ValueCopy.h`)다.
- 슬롯 조회 `FindSlot`은 잠금 없이 동작한다(`ObjectRegistryInternal.h:630`). `slot->type`은 소유 스레드만 바꾼다. Reclaiming 슬롯은 type을 비운다(`ObjectRegistryGcReclaim.cpp:190`). 그 동안에도 `registry_`는 설정된 채다.
- `FunctionFlags`는 bit 8까지 쓴다(`KnownFunctionFlags = (1u << 9) - 1`). descriptor 형식은 20이다.
- 생성 .cpp는 base·이벤트 조상의 생성 헤더를 include한다(import 포함 — `CppEmitter.cs:367-395`). class 생성 헤더는 base 생성 헤더를 include하지 않는다.

- **a-D1 지정자·모델.**
  - `Specifiers.Function`이 `ScriptOverridable`(값 없는 flag)을 받는다.
  - `FunctionModel`에 셋을 더한다:
    - `IsVirtual`. clang은 `virtual` 키워드 또는 `OverrideAttr`이고, 헤더는 `ParsedFunction.Virtual` 또는 끝 토큰 `override`다.
    - `IsPureVirtual`. clang은 `pure`이고, 헤더는 끝 토큰 `= 0`이다.
    - `IsFinal`. clang은 `FinalAttr`(새로 읽는다)이고, 헤더는 끝 토큰 `final`이다.
  - 두 앞단의 모델 덤프 비교(shadow)에 새 칸을 넣는다.
  - RMC2710–2714와 아래 둘은 `SchemaValidator`가 사슬(가져온 기반 포함)을 보고 검사한다.
    - RMC2716: 같은 모듈 안의 C++ 파생 클래스 Y가 재정의 가능 F를 리플렉션 없이 `final`로 다시 구현한다(`ScriptProxy<Y>`가 재정의할 수 없다). Y가 `ScriptExtensible`이 아니게 할 수 없으므로(실효 상속) 오류다.
    - RMC2717: 같은 모듈의 Y가 F와 이름이 같은 다른 멤버 함수로 F를 가린다(대리의 한정 기반 호출 `Y::F(args)`가 실패한다).
    - 헤더 앞단은 둘 다 `OtherFunctions`로 본다. 다른 모듈의 조상 함수는 descriptor에 그 정보가 없으므로, 생성 `static_assert` 메시지가 두 규칙을 말한다.
  - RMC2713 금지 조합을 늘린다:
    - `EditorOnly`: 게임 빌드에 대리 칸이 없어 e10-D11 링크 대조가 Sparks 클래스를 거부하게 된다.
    - `Pure`: 관찰 가능한 상태 불변이라는 약속을 Sparks 본문이 지킨다는 보장이 없다. UE BlueprintPure 이벤트도 없다.
  - IR-D14 재정의(구현 클래스 C가 interface 함수 이름으로 리플렉션한 override):
    - C::F의 schema 함수 ID는 지금처럼 자기 manifest ID다(`SchemaValidator.cs:1668-1700` — 바꾸지 않는다).
    - interface 함수 ID는 dispatch 키로만 쓴다: 대리 상수, `baseCalls`, `classNatives`, `overrides`·`invoke` 키다.
    - 모델에는 `InterfaceFunction`(그 interface 함수 ID와 interface 타입)을 더한다. 대리는 interface I의 호출 helper(a-D3)를 쓴다.
- **a-D2 flag·schema·descriptor.**
  - `FunctionFlags::ScriptOverridable = 1u << 9`, `ScriptAbstract = 1u << 10`(순수 가상). `KnownFunctionFlags`는 `(1u << 11) - 1`이다.
  - 등록 검사:
    - `ScriptAbstract`는 `ScriptOverridable`과 함께만 쓴다.
    - `ScriptOverridable`은 `Static`·`EditorOnly`·`Pure`와 같이 쓸 수 없다.
    - 위반은 InvalidArgument다.
  - descriptor 형식 21: 함수 flags에 `ScriptOverridable`·`ScriptAbstract`, IR-D14 항목에 `interfaceFunction`(ID)과 `interface`(타입)를 싣는다. 시그니처 철자는 싣지 않는다(a-D4 — 형질로 선언한다). 옛 형식은 거부한다(지금 규칙).
  - binding schema(`SparksBinding.Functions.cs`)는 다음을 낸다(SparksBinding 버전 하나 올림 — SL 10.2 함수 표 개정):
    - `overridable: true`
    - `abstract: true`
    - `const: true`
    - `interface: "<Interface>"`
  - `ScriptOverridable` 함수는 `ScriptCallable` 없이도 schema `functions`에 나온다(e10-D1 — 노출 포함). IR-D14 항목은 schema `id`가 interface 함수 ID다(Sparks 이름 공간에서 interface 멤버로 한 번만 보이고, 재정의 키가 그 ID다).
- **a-D3 호출 helper — frame은 .cpp에 둔다.**
  - 소유 클래스 X(또는 interface I)는 `ScriptOverridable` 함수(interface는 모든 리플렉션 함수)마다 생성 헤더의 `GeneratedType<X>` 안에 helper를 선언하고 .cpp에 정의한다. 지금 `RocksInvoke_` 선언과 같은 자리다.
  - 선언:

    ```cpp
    static ScriptCallOutcome<R> RocksScriptCall_F(Object& self, P0 p0, …) noexcept;
    ```

    `R`·`Pn`은 a-D4 형질이다. `const` 함수는 `const Object& self`다(nit — `InvokeScript`도 const 판을 둔다).
  - 정의(X의 .cpp — frame struct가 보인다):
    1. frame을 생성 할당자(a-D6 `detail::ObjectValueAllocator(self)`)로 만든다.
    2. 인자마다 `detail::TryCopyValue(frame.pN.Get(), pN, allocator)`로 복사한다. 문자열 view는 실패할 수 있는 `String` 대입을 쓴다. 실패하면 `{called = false, reason = 그 오류}`를 돌려준다(33.4절 변환 실패 행).
    3. `detail::InvokeScript(self, Id, &frame)`를 부른다.
    4. `called`면 결과를 옮긴다. 결과 칸은 `Move(frame.result.Get())`이고, `Result<T>`는 `frame.error`가 None이 아니면 그 실패다.
  - `ScriptCallOutcome<R>`(Core `Object/ScriptProxy.h`) = `{bool called; ErrorCode reason; Optional<R> value;}`이고, `R = void`면 value가 없다.
  - 그래서 frame·변환 코드가 한 곳(소유 클래스)에 모이고, 헤더가 커지지 않는다. 대리 쪽은 소유 클래스의 생성 헤더만 include하면 된다. 다른 모듈도 같다. 생성 .cpp가 이미 base 생성 헤더를 include하는 규칙에 선언 클래스(IR-D14면 interface와 C 둘 다)를 더한다.
- **a-D4 대리 시그니처 — 형질로 선언한다.**
  - 철자를 쓰지 않는다. 두 앞단이 같은 글자를 내야 하고(shadow byte 대조), 정규 철자는 앞 `::`가 없어 `namespace rocks` 안에서 이름 조회가 틀어질 수 있기 때문이다.
  - Core `Meta/GeneratedType.h`에 형질을 둔다:
    - `detail::MemberParamT<decltype(&::X::F), I>`(참조·const 그대로)
    - `detail::MemberResultT<decltype(&::X::F)>`
  - 대리 override 모양:

    ```cpp
    detail::MemberResultT<decltype(&::X::F)> F(detail::MemberParamT<decltype(&::X::F), 0> p0, …) [const] noexcept override
    ```

    - `const`는 `FunctionFlags::Const`에서 쓴다.
    - `noexcept`는 늘 쓴다(RMC2701 — 리플렉션 함수는 noexcept).
    - 참조 한정자는 RMC2701이 이미 거부한다.
  - `&::X::F`는 private이어도 된다. 대리가 X의 friend이기 때문이다(a-D5 `ROCKS_GENERATED_BODY`).
- **a-D5 생성 코드(X의 생성 .cpp — 대리).**
  - `template <> class ScriptProxy<X> final : public X`.
  - 생성자는 `explicit ScriptProxy(Allocator& allocator) noexcept : X(allocator) {}`(X 생성 분기가 allocator를 받지 않으면 `X()`)를 명시한다. `using X::X`는 쓰지 않는다. protected 생성자(추상 기반에 흔하다)를 대리 안에서 부르기 위해서다.
  - 함수마다 다음을 둔다.
    - `static constexpr Guid` ID
    - 꺼진 진단 한 번 표지 `static constinit platform::Atomic<uint32>`
  - override 본문(33.4절 모양):
    1. `ScriptOverrides`로 판정한다.
    2. `Overridden`이면 소유 클래스 helper `GeneratedType<Owner>::RocksScriptCall_F(*this, pN…)`를 부른다.
    3. `called` 거짓이면 기반 구현 `X::F(pN…)`(본문 있음)이나 결과 규칙(순수 가상)으로 간다.
  - `RuntimeScriptProxyOps`는 대리의 static 멤버 함수로 둔다. friend 문맥이라 protected 생성자에 닿는다.
    - `construct`: `::new (memory) ScriptProxy<X>(allocator)`. 형질 판정(allocator 생성자 유무)은 `ScriptProxy<X>`로 한다. 추상 X에는 X 분기가 없다.
    - `destroy`: `static_cast<ScriptProxy<X>*>(object)->~ScriptProxy()`. 대리 객체를 X의 소멸자로 부수지 않는다(`~Object`가 가상이 아니다).
    - `baseCalls`: 본문 있는 함수마다 `{id, thunk}`. thunk는 FD8 대상 해석(const면 Resolve, 아니면 ResolveForWrite) 뒤 X의 frame을 helper와 같은 생성 코드로 읽어 `static_cast<X&>(*target).X::F(args)`를 부른다(대리의 직접 기반으로 한정 — e10-D3).
    - `baseCalls` thunk가 X의 frame을 읽어야 하므로, thunk 몸통은 소유 클래스 .cpp의 `GeneratedType<Owner>::RocksScriptBase_F(registry, access, self, frame, call)`이고, 대리는 `call`(실제 한정 호출 lambda — `static_cast<X&>(t).X::F(…)`)만 준다.
  - `static_assert`:
    - 크기·정렬 같음.
    - `!IsAbstractV<ScriptProxy<X>>`. 메시지는 "리플렉션하지 않은 순수 가상 함수가 있다(`ScriptOverridable`로 표시하거나 구현하라)"다.
    - RMC2716·2717 보조 메시지.
  - `ROCKS_GENERATED_BODY`에 `template <class> friend class ::rocks::ScriptProxy;`를 더한다. 전방 선언 `template <class> class ScriptProxy;`는 매크로가 include하는 `Meta/GeneratedType.h`에 둔다(MetaSchema — 한정 friend는 앞선 선언이 필요하다).
  - 빌드 비용: 실효 `ScriptExtensible`이 상속되므로 모든 C++ 파생 클래스가 물려받은 재정의 함수 수만큼 대리 함수를 낸다. EI10a 끝에 메타 생성물 크기와 엔진 빌드 시간을 재고(구간별), 큰 증가는 보고한다.
- **a-D6 Core.**
  - 새 `Object/ScriptProxy.h`:
    - `enum class ScriptOverrideCheck {NotOverridden, Overridden, OffThread, NotReady}`
    - `ScriptCallOutcome<R>`
    - `detail::ScriptOverrides(const Object&, const Guid&)`
    - `detail::InvokeScript(Object&, const Guid&, void*)`와 const 판
    - `detail::ReportOffThreadOverride(const char* type, const char* function, platform::Atomic<uint32>& reported)`. Error 한 번 — 카테고리 `LogObject`, 문구는 33.4절이다.
    - `detail::ObjectValueAllocator(const Object&)`
  - `NotReady`는 슬롯이 Live·Retired가 아니거나 공개 전이다. 대리는 이것을 33.4절 NotReady 행으로 다룬다(본문 있으면 C++ 구현, 순수 `Result`면 NotReady).
  - `Object`는 `detail::ScriptObjectAccess`(struct)를 friend로 둔다. 위 함수들이 그것으로 `registry_`·`handle_`·`ValueAllocator()`에 닿는다.
  - `ObjectRegistry` friend 함수 `detail::ScriptTypeOpsOf(const Object&) -> ScriptTypeLookup{const RuntimeTypeOps* ops; ScriptOverrideCheck state;}`:
    1. 소유 스레드가 아니면 `OffThread`이고 슬롯을 읽지 않는다.
    2. `FindSlot(handle)`(잠금 없음)으로 찾는다. 세대가 같고, 상태가 Live 또는 DestroyRequested이고, `slot->object == &object`이고, 공개됐으면 `slot->type`의 ops다.
    3. 그 밖(Reserved·staged, Reclaiming — type이 비었다, Retired)은 `NotReady`다.
    4. `AcquireTypeSelf`(`gate_` 잠금 + borrow 요구)를 쓰지 않는다.
  - `RuntimeTypeOps`: `RuntimeScriptProxyOps scriptProxy{construct, destroy, baseCalls}`.
  - `RuntimeExternalInstanceOps`:
    - `overrides(const RuntimeExternalInstanceOps&, const Guid&) -> bool`
    - `invoke(const RuntimeExternalInstanceOps&, ObjectHandle, const Guid&, void* frame) -> ExternalInvokeOutcome`
    - 합류 host(EI6f3b2 — 레코드를 공유한다)는 `invoke`의 `ObjectHandle.registry`로 그 Registry의 runtime을 찾는다(EI10d).
  - `ExternalInvokeOutcome{bool called; ErrorCode reason;}`.
  - `FunctionCall::InvokeBase()`: `Prepare` 뒤, 대상 타입 ops의 `scriptProxy.baseCalls`에서 함수 ID를 찾아 그 thunk로 `Invoke`와 같은 경로를 탄다. 오류 목록은 같고, 항목이 없으면 Unsupported다.
  - `RuntimeFunctionOps::invokeBase` 칸과 `TypeRegistryRegisterInterface.cpp`의 그 검사를 지운다. 생성 코드의 `nullptr` 위치 인자도 지운다.
  - 등록 검사(`TypeRegistry::Register`):
    - `scriptProxy.construct`·`destroy`는 둘 다 있거나 둘 다 없다. `construct`가 없으면 `baseCalls`는 비어 있다.
    - `baseCalls`의 ID는 겹치지 않는다. 그 ID는 사슬의 `ScriptOverridable`·비`ScriptAbstract` 함수 ID이거나, 클래스 구현 표에 있는 interface 함수 ID(IR-D14)다.
    - `baseCalls` 완전성: 사슬의 본문 있는 `ScriptOverridable` 함수(IR-D14 포함)마다 항목이 있다. 빠지면 `InvokeBase`가 조용히 Unsupported가 되기 때문이다.
    - `externalInstance.overrides`·`invoke`는 둘 다 있거나 둘 다 없고, 있으면 `attach`도 있다.
    - 위반은 InvalidArgument다.
  - `baseCalls`의 수명: `functions`와 같이 등록이 깊게 복사한다(`TypeRegistryRegister.cpp:1291`의 함수 표 복사와 같은 자리). 그래서 모듈 정적 저장소 수명에 기대지 않는다.
  - 런타임 `TypeFlags`에는 `ScriptExtensible`이 없다(descriptor flag뿐). 그래서 "대리는 확장 클래스에만"은 메타가 보장하고 등록은 보지 않는다.
  - native 파생(`RegisterNativeClass`)은 `MakeRuntimeTypeOps<T>`로 ops를 새로 만들므로(`NativeClass.h:291`) `scriptProxy`가 비어 있다. 시험으로 고정한다.
- **a-D7 이 단계의 소비자.** ScriptRuntime은 아직 `scriptProxy`를 쓰지 않는다(EI10d). EI10d에서 Sparks 클래스 ops는 `construct`·`destroy` 둘 다 대리 것으로 바꾸고, 추상 X의 기본값 레코드 생성·소멸도 그렇게 한다. 그래서 EI10a의 동작 시험은 ObjectRuntime 안에서 가짜 `externalInstance`(context에 재정의 표·호출 기록)로 한다.
  - fixture: `Core/Source/Developer/ReflectionTestFixtures`에 새 헤더 `ScriptOverrideFixture.h`를 두고 `ScriptExtensible` 클래스 셋을 넣는다.
    - X: 본문 있는 `void`·값 반환·`Result<bool>`·const·`String` 인자·`Array` 인자 함수
    - 추상 A: protected 생성자, 순수 가상 `void`·`Result<int32>`
    - X를 상속한 Y: F를 리플렉션 없이 재구현
  - 가짜 타입 등록: X의 schema·ops를 복사해 TypeId만 바꾸고 `construct`·`destroy`를 `scriptProxy` 것으로 바꾼 클래스를 `Register`한다. ScriptRuntime SR-D8과 같은 합성이다.
- **a-D8 시험.**
  - meta(규칙마다 양성·음성, 두 앞단 — shadow byte 일치 포함):
    - RMC2710: 가상 아님, `final` 함수, `override`만 쓴 가상의 양성
    - RMC2711: 비확장·`final` 클래스
    - RMC2712: 순수 가상의 비Abstract·반환
    - RMC2713: `Static`·`EditorOnly`·`Pure`·`Cheat`·`Authority`
    - RMC2714: interface 선언
    - RMC2716: 파생 `final` 재구현
    - RMC2717: 이름 가림
    - IR-D14 표시(C::F ID 유지, schema id는 interface ID)
    - 생성 코드 컴파일과 `static_assert`
    - private 가상 함수
    - 다른 모듈 기반의 상속 함수 대리(descriptor 왕복)
    - schema·descriptor golden
  - ObjectRuntime:
    - 재정의 없음 → C++ 구현
    - 재정의 있음 → `invoke` 호출과 frame 인자·결과 왕복(값·`String`·`Array`·`Result` 실패 코드·const 함수)
    - 인자 복사 OOM 주입 → `called` 거짓·OutOfMemory
    - `called` 거짓의 순수 가상 `void`·`Result` 원인 전달
    - 다른 스레드 → OffThread·Error 한 번·C++ 구현
    - Registry 밖 객체(직접 construct)
    - staged 객체 → NotReady
    - Reclaiming 슬롯(회수 관찰자 안의 가상 호출) → NotReady
    - `InvokeBase`가 Y에서 `Y::F`
    - 추상 A(protected 생성자)의 대리 생성·소멸
    - 등록 거부마다(완전성 포함)
    - native 파생이 대리를 물려받지 않음

### 33.7 EI10a 구현에서 정한 점(개정 389)

- **대리 대상.** 대리는 실효 `ScriptExtensible`이고 `final`이 아니며 사슬(가져온 기반 포함)에 `ScriptOverridable` 함수가 있는 클래스에만 만든다. 재정의 함수가 없는 확장 클래스는 대리가 없다(`scriptProxy` 세 칸이 비고, Sparks 클래스는 지금처럼 기반 ops를 쓴다 — 재정의할 것이 없어 결과가 같다). 실효 확장 `final` 클래스가 재정의 가능 함수를 물려받으면 RMC2711이다(`NotScriptExtensible`이나 `final` 제거).
- **대리 생성자.** a-D5의 명시 생성자 대신 `using X::X;`로 X의 생성자를 물려받는다. 메타는 X에 allocator 생성자가 있는지 모르고, 물려받은 생성자는 접근 수준이 그대로라 protected 생성자도 대리의 멤버 템플릿 `RocksConstruct<>`(requires 식으로 allocator 생성자를 먼저 고른다 — `MakeRuntimeTypeOps`와 같은 선택)가 부른다. 기본 생성자는 암시 생성자가 X()를 부른다.
- **IR-D14 helper.** a-D3의 "interface I의 helper"를 쓰지 않는다. C::F 자기 frame·helper를 쓰고 dispatch 키만 interface 함수 ID다. 두 frame은 RMC3311 시그니처 `static_assert`로 같은 형식 목록이라 배치가 같다. 그래서 interface는 helper를 내지 않는다(모든 interface 함수에 helper를 내는 비용이 없다).
- **RMC2713.** `Cheat`·`Authority` 지정자는 아직 없어(쓰면 "unsupported FUNCTION specifier") 시험하지 않는다 — 생기는 단계에서 같은 규칙에 더한다. `Notify`(Pure 전용)·`ScriptGetter`·`ScriptSetter`도 금지한다. `ScriptName`·`ScriptEffects` 등 부속 지정자는 `ScriptOverridable`과 함께 쓸 수 있다(노출 포함).
- **RMC2716·2717 판정.** 같은 모듈 클래스 L(대리가 생기는 P부터 F 선언 클래스 직전까지)의 표지 없는 같은 이름 멤버 함수를 본다(두 앞단 같은 범위 — 암시 멤버·생성자·소멸자·연산자·변환 함수 제외, 함수 템플릿 포함). `final`이면 2716, `override`가 없으면 2717(시그니처가 같아도 `override`를 쓰게 한다 — 두 앞단이 시그니처를 대조하지 않고 같은 답을 낸다). 순수 재정의 가능 함수(`ScriptAbstract`)의 C++ 구현(`override`)도 2716이다(구현 없음 약속). 다른 모듈의 L은 대리 안의 `SameMemberSignatureV` `static_assert`(2717 문구)만 본다. 다른 모듈 L의 `ScriptAbstract` 함수 C++ 구현은 볼 수 없어 대리가 순수 규칙(33.4절)을 따른다 — descriptor에 표지 없는 함수를 싣지 않는 한계로 적어 둔다.
- **schema.** binding schema 형식 번호는 올리지 않는다(`overridable`·`abstract`·`const`·`interface`는 선택 key라 옛 schema가 그대로 유효하다 — 번호를 올리면 손으로 쓴 시험 schema 101개가 바뀐다). Sparks schema 읽기(`BindingSchema.cpp`)는 이번 단계부터 새 key를 받아 `SchemaFunction.isAbstract`·`isConst`·`interfaceName`에 담는다(overridable 없이 쓰면 거부). 쓰는 규칙은 EI10b다. `const`는 재정의 가능 함수에만 싣는다.
- **off-thread 진단 범주.** `Object.ScriptOverride`(ObjectRuntime 로그 범주 — `LogObject`는 이 모듈에 없다).
- **구현 리뷰 반영(개정 390).**
  - 등록 완전성의 IR-D14 키는 함수를 선언한 레코드가 구현한 interface(상속 포함 표)의 같은 C++ 이름 함수로만 바꾼다(RMC3311이 같은 C++ 이름을 보장한다). 등록하는 타입이 더한 interface(EI10e Sparks 구현)는 키를 바꾸지 않는다.
  - IR-D14 override의 `baseCalls`는 두 항목이다: interface 함수 ID와 클래스 함수 자신의 ID(같은 thunk). 그래서 interface 함수 handle과 클래스 함수 handle 둘 다 `InvokeBase`할 수 있다. 등록은 둘 다 있어야 받는다.
  - 다른 모듈 중간 클래스가 순수(ScriptAbstract) F를 C++로 구현하면 대리의 `static_assert(IsSameV<decltype(&Owner::F), decltype(&X::F)>)`가 RMC2716 문구로 거부한다(대리가 그 구현을 조용히 덮지 않는다). 같은 모듈은 메타가 먼저 거부한다.
  - 표지 없는 함수의 두 앞단 범위: clang은 표지(`annotate`)가 붙은 멤버와 `rocksReflectedSelf`를 뺀다(헤더 앞단은 매크로를 펼치지 않는다). 생성 접근자(`ROCKS_SETTER`·`ROCKS_GETTER`) 이름은 SparksBinding이 두 앞단의 같은 `Accessors`에서 RMC2716·2717 대상에 더한다.
  - 33.4 표의 Registry 없음 행은 "Registry 밖 객체(기본값 레코드·직접 construct)"다. 생성자 안 가상 호출은 대리에 닿지 않고, 물리 소멸 중은 Reclaiming이라 NotReady다.
  - 남김: `InvokeScript`는 host `invoke` 동안 슬롯 type의 `externalInstance`를 쥔다(reload 적용은 실행 중 Busy — e10-D9 불변식). X에 protected `X(Allocator&)`와 public `X()`가 함께 있으면 기본값 레코드(public 문맥)와 대리(friend 문맥)의 생성자가 갈린다(드문 경우 — 주석으로 남김). binding schema가 `overridable`을 싣지만 Sparks 클래스 ops는 EI10d까지 대리를 쓰지 않아 Sparks `override fn`은 C++ 호출에서 불리지 않는다(지금 사용처는 fixture뿐). EI10b가 `base.F`와 함께 이 공백과 IR-D14 binding의 interface 멤버 중복 표시를 정한다.
  - binding schema reader: IR-D14 override(`overridable`·`interface`)의 `id`는 구현한 interface 함수 ID라 그 interface 항목과 같다. reader는 이 자리를 ID 중복 대조에서 뺀다(`interface` key가 없으면 같은 ID는 그대로 중복). Sparks 쪽에서 이 항목을 interface 멤버와 같은 것으로 묶는 일은 EI10b가 정한다.
