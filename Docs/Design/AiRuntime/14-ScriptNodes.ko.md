# AI 런타임 — 14. 스크립트 노드(AI7)

[목차](README.ko.md)

## 14. 스크립트 노드(AI7)

설계일 2026-12-18. 1장 AI7 행(AID63)이 기다리던 함수 리플렉션 FR3(Sparks `override fn`으로 C++ 가상 함수 재정의 — [ScriptRuntime 44장 EI10d](../ScriptRuntime/44-EI10d.ko.md))이 push되어(5fc0f8ccf) 설계한다. UE `UBTTask_BlueprintBase`·`UBTDecorator_BlueprintBase`·`UBTService_BlueprintBase`(`AIModule/Classes/BehaviorTree/{Tasks,Decorators,Services}/BT*_BlueprintBase.h`, `Private/…/*.cpp`)와 노드 instance(UE `bCreateNodeInstance` — `BTNode.cpp:90–117`)를 들인다. UE 경로 약어: `AI/` = `Engine/Source/Runtime/AIModule/`(UE 5.8.4). 설계 리뷰 반영(같은 날): 공유 실행 노드의 알림 표지, Sparks 객체 수명 경로(선행 요청 14.2절), 호출마다의 재정의 판정과 빈 본문 표지, 함수 리플렉션 시그니처, 비동기 취소, 클래스 해석 시점, 호출 상태 위치, UE와 다른 점, 시험 보강.

착수 전 결정 둘(1장 AI7 행)을 권장안으로 정한다:
- **노드 instance 경계(AID82)**: 에셋 노드는 Sparks 클래스 참조(`ClassRef`)와 노드별 설정만 갖는다. Sparks 객체는 BT를 돌리는 World에 BT instance마다 만든다. Sparks 클래스 객체는 runtime이 묶은 Registry(World)에만 있을 수 있어서(EI10d d-D6 1행 — `ClassForHandle`), 에셋 Registry 안 노드가 Sparks 객체일 수 없다. UE는 에셋 노드 자체가 BP 클래스 객체이고 그것을 `StaticDuplicateObject`로 복제한다 — Rocks는 복제 원본이 클래스 기본값이고 노드별 값은 AI7c가 덮어쓴다.
- **decorator 조건(AID83)**: `PerformConditionCheck`·`PerformConditionCheckAi` 재정의는 `Result<bool>`이다(FD13 반환 제약 — 1장). 실패(Sparks `Error` case)면 Error 로그 뒤 조건 거짓이다(14.7절).

### 14.1 범위와 단계

| 단계 | 내용 | 선행 |
|---|---|---|
| AI7a | 스크립트 기반 셋(14.3절), 에셋·실행 노드, 노드 instance 수명(14.4절), 호출 규칙(14.5절), task(14.6절) | 14.2절 요청 S1–S3(Sparks 세션) |
| AI7b | decorator·service(14.7·14.8·14.13절) | AI7a |
| AI7c | 노드별 값(`PropertyBag`)·blackboard key selector 필드 해석·decorator 관찰 key, BT 함수 모음(UE `UBTFunctionLibrary`)(14.9절) | AI7b |
| AI7d | 같은 기반을 쓰는 나머지 스크립트 진입: EQS `EnvQueryGenerator_BlueprintBase`·`EnvQueryContext_BlueprintBase`(11장 "기다리는 것"), smart link `ReceiveSmartLinkReached`(10장). 14.15절 | AI7c |

들이지 않는 것: 편집기 표시(`bShowPropertyDetails`·`bShowEventDetails`·노드 그림 — Strata BT 편집기 때), 실행 값 설명(`DescribeRuntimeValues`·`PropertyData` — 디버거 AI9 몫).

### 14.2 선행 기반(Sparks 세션 요청 — AID85·AID88·AID89)

UE BP 노드가 엔진에서 받는 것 가운데 Rocks에 없는 셋이다. 우회하지 않고 기반을 보강한다. 같은 기반을 StateTree SR7(스크립트 노드)이 쓰므로 BT 전용으로 만들지 않는다. 요청은 계약만 정하고 위치·이름은 Sparks 세션이 정한다(아래는 권장안).

**S1 재정의 판정 공개판(ObjectRuntime).** `ScriptOverrideCheck QueryScriptOverride(const Object& object, const Guid& functionId) noexcept` — `detail::ScriptOverrides`와 같은 판정의 공개판(결과 종류 그대로 — enum이라 `Is…`가 아니라 `Query…`). UE는 클래스 초기화 때 구현 비트를 모은다(`FBTNodeBPImplementationHelper`). Rocks는 R2(제자리 reload)가 재정의를 더하거나 지우면 "다음 호출부터" 효력이 있으므로(EI10d d-D10), 살아 있는 객체의 비트를 캐시하면 양쪽으로 틀린다. 그래서 호출 때마다 묻는다(소유 스레드의 slot 조회와 표 하나 — 가볍다, AID85).

**S2 World 범위 스크립트 객체 만들기·파괴(ScriptWorld — World가 보는 추상).** Ai 모듈은 ScriptWorld·ScriptRuntime에 의존하지 않는다(`Ai.Build.cs`). 그래서 World 모듈에 추상을 두고 ScriptWorld가 채운다(권장안 — World 구독 subsystem 꼴):
- `Result<ObjectHandle> CreateScriptObject(TypeId type, ObjectHandle outer, ScriptObjectPrepare prepare)`: Sparks 클래스 객체를 World Registry에 만든다. 순서는 WorldService 생성(`ScriptWorldSubsystem::CreateServices`)과 같다: `NewObject` → 수명 함수표(`externalInstance.lifecycle`) 확인 → `@cvar` 필드 거울 → `prepare`(노드별 값 쓰기 — AI7c, Awake 전) → Awake(fresh)·Enable. Tick·LateTick 수명 hook·`@tick` 인자가 있는 클래스는 거부한다(WorldService와 같은 규칙 — 실행 노드가 tick을 부른다). 실패하면 만든 것을 되돌리고 그 오류다(생성 hook fault는 DependencyFailed).
- `void DestroyScriptObject(ObjectHandle object)`: Disable·Destroy hook(instance 떼기) 뒤 World에서 파괴한다. 대기 중 비동기도 취소한다(S3).
- script session이 없는 World(스크립트 꺼짐)는 추상이 없다 — 만들기는 Unsupported이다.

**S3 객체의 대기 중 비동기 취소.** `void CancelPendingScriptCalls(ObjectHandle object)`: 그 객체를 `this`로 기다리는 Sparks 비동기(`await`)를 취소한다(UE `BlueprintNodeHelpers::AbortLatentActions` — `BTTask_BlueprintBase.cpp:76·125–128·225–229`, `BTService_BlueprintBase.cpp:72`). 노드 객체는 실행이 반복돼도 같은 객체라, 중단된 실행의 늦은 `FinishExecute`가 다음 실행을 끝내지 않게 한다(AID89).

push 때 Sparks 세션에 이 절을 알리고, S1–S3이 들어오면 AI7a를 구현한다. StateTree SR7에도 같은 기반이라고 적는다.

### 14.3 스크립트 기반(Sparks가 파생하는 C++ 클래스)

모듈 `Ai`, `Public/Ai/BehaviorTree/Script/`. 셋 모두 `ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)`이고 공통 기반 `BtScriptNode`(`ScriptType, Abstract`인 `Object` 파생 — 호출 상태와 `OwnerActor`·`OwnerController`, AID103)에서 파생한다(transient World 객체 — 저장·복제하지 않음). 재정의 가능 함수는 `ROCKS_FUNCTION(ScriptOverridable)` 가상 함수이고 C++ 본문은 비어 있다(14.5절 — 조건은 거짓을 준다). 매개변수는 함수 리플렉션 규칙대로 포인터 대신 `WeakObjectRef<T>`이고(null 가능), 기본 인자를 두지 않는다(FunctionReflection — 포인터·기본 인자 거부).

**`BtScriptTask`**(UE `UBTTask_BlueprintBase`):

| 재정의 가능 | UE |
|---|---|
| `ReceiveExecute(WeakObjectRef<Actor> owner)`·`ReceiveExecuteAi(WeakObjectRef<AiController> controller, WeakObjectRef<Pawn> pawn)` | `ReceiveExecute`·`ReceiveExecuteAI` |
| `ReceiveAbort(owner)`·`ReceiveAbortAi(controller, pawn)` | 같음 |
| `ReceiveTick(owner, float deltaSeconds)`·`ReceiveTickAi(controller, pawn, deltaSeconds)` | 같음 |

| 스크립트가 부르는 함수(`ScriptCallable`) | UE | 동작 |
|---|---|---|
| `FinishExecute(bool success)` | `BTTask_BlueprintBase.cpp:131` | 동기 호출 안(`storeFinishResult`)이면 결과 칸에 Succeeded·Failed를 적는다(중단 중 동기 호출이어도 적는다 — 그래서 `ReceiveAbort` 안의 `FinishExecute`는 `AbortTask` 결과를 Succeeded로 만든다, UE 그대로). 밖이면 실행 중이고 중단 중이 아닐 때 `FinishLatentTask`. 밖에서 실행 중이 아니거나 중단 중이면 Warning "Behavior tree script task {Node} FinishExecute was called while the task is not executing"(UE는 조용히 무시 — AID84) |
| `FinishAbort()` | `:146` | 같은 규칙으로 동기 호출 안이면 결과 칸에 Aborted(`ReceiveExecute` 안이면 `ExecuteTask` 결과가 Aborted — UE 그대로), 밖이면 중단 중일 때 `FinishLatentAbort`, 밖에서 중단 중이 아니면 Warning |
| `SetFinishOnMessage(StringView message)`·`SetFinishOnMessageWithId(StringView message, int32 requestId)` | 이름 형식(Sparks에는 Name 타입이 없어 `string` — SparksBinding B4. World 이름 pool에 넣어 Name으로, 넣기 실패는 아래 Error) | `RegisterMessageObserver`(지금 component·노드·위치). id는 UE `FAIRequestID(int32)`처럼 uint32로 바꾼 `AiRequestId::FromValue`라 UE의 `RequestID = -1`(uint32 최댓값)은 `AiRequestId::Invalid()`(아무 요청 id)다(개정 66 — `AiRequestId` struct 대신 UE 그대로 int32, Sparks 노출 문제 없음). 등록 실패는 Error "Behavior tree script task {Node} could not wait for message {Message} ({Error})" |
| `IsTaskExecuting()`·`IsTaskAborting()` | 같음 | `IsTaskExecuting`은 자기 BT instance의 task 상태 Active(UE `GetTaskStatus`). `IsTaskAborting`은 호출 상태의 중단 표지(UE `bIsAborting` — `AbortTask`가 켜고 다음 `ExecuteTask`가 끈다. 그래서 `ReceiveAbort` 안에서 참이고, 중단이 끝난 뒤에도 다음 실행까지 참이다 — 개정 66) |
| `OwnerActor()`·`OwnerController()` | `ActorOwner`·`AIOwner` | `WeakObjectRef` 읽기 |

**`BtScriptDecorator`**(UE `UBTDecorator_BlueprintBase`): 재정의 가능 `PerformConditionCheck(owner) → Result<bool>`·`PerformConditionCheckAi(controller, pawn) → Result<bool>`, `ReceiveExecutionStart(owner)`·`…Ai`, `ReceiveExecutionFinish(owner, BtNodeResult result)`·`…Ai`(`BtNodeResult`는 그래서 `ROCKS_ENUM(ScriptType)`), `ReceiveObserverActivated(owner)`·`…Ai`, `ReceiveObserverDeactivated(owner)`·`…Ai`, `ReceiveTick(owner, dt)`·`…Ai`. 호출 가능 `IsDecoratorExecutionActive()`(UE `IsExecutingBranch`)·`IsDecoratorObserverActive()`(UE `IsAuxNodeActive`), `OwnerActor()`·`OwnerController()`.

**`BtScriptService`**(UE `UBTService_BlueprintBase`): 재정의 가능 `ReceiveTick`·`ReceiveSearchStart`·`ReceiveActivation`·`ReceiveDeactivation`과 각 `…Ai`. 호출 가능 `IsServiceActive()`, `OwnerActor()`·`OwnerController()`.

**호출 상태(객체 native 칸 — UE도 노드 객체에 둔다):** 소유 `BehaviorTreeComponent` handle, 실행 노드 포인터, 트리 instance id(`BtInstanceId` — `knownInstances` id. 부를 때 stack 번호로 찾는다, push마다 memory 블록이 바뀌고 탐색 되돌림이 블록을 복사하므로 memory 주소는 쥐지 않는다), `storeFinishResult`·`isAborting`·`currentCallResult`, 빈 본문 표지. 호출 가능 함수는 component를 handle로 Resolve해 부른다(파괴 대기면 Warning 뒤 무시).

### 14.4 에셋 노드·실행 노드·노드 instance 수명

**에셋 노드**(BehaviorTree 에셋의 하위 객체 — 3장 꼴): `BtTaskScriptNode : BtTaskNode`, `BtDecoratorScriptNode : BtDecorator`, `BtServiceScriptNode : BtService`.
- 공통 필드: `scriptClass`(`ClassRef<BtScriptTask>` 등 — Sparks `Class<T>`), `customDescription`(String — UE `CustomDescription`. UE처럼 편집기 데이터다: `#if ROCKS_WITH_EDITOR_DATA` 안 EditorOnly 필드이고, 쿠킹 실행 노드의 설명은 기본값이다 — 개정 66. 편집기 표시는 Strata 때).
- task: `tickInterval`(float, 기본 −1 — UE `FIntervalCountdown` 기본 `Interval = -1`, 0 이하면 매 tick, `BTTask_BlueprintBase.h:55`·`AITypes.h:600`). decorator: 중단 모드·반전은 기반 decorator 필드. `checkConditionOnlyBlackboardChanges`(UE `bCheckConditionOnlyBlackBoardChanges`, 기본 거짓)는 blackboard key selector가 있을 때만 뜻이 있어 AI7c가 key selector와 함께 더한다. service: 간격·`callTickOnSearchStart`·`restartTimerOnEachActivation`은 기반 service 필드.

**template 만들기(`CreateRuntimeNode`):**
- `scriptClass`가 null이면 InvalidArgument "Behavior tree script node {Node} has no script class". 기반 자신(`BtScriptTask` 등)이면 InvalidArgument "… must use a Sparks class derived from {Base}"(UE 기반은 Abstract·이벤트는 BlueprintImplementableEvent — C++ 재정의가 없다).
- 클래스는 persistent TypeId만 쥔다(lease 없음). template은 World 밖에서 만들어 공유하고(AID79), Sparks 클래스는 World의 script session이 묶을 때 등록되므로 그 순서를 가정하지 않는다. 해석은 instance 만들기 때다(AID90).
- 함수 ID: C++ 기반 클래스(늘 등록)에서 `context.Types().FindFunctionByName(TypeIdOf<BtScriptTask>(), "ReceiveExecute")`(`BtBuildContext`의 TypeRegistry 멤버 — 대소문자 무시·interface까지 찾으므로) 결과가 `ScriptOverridable`이고 그 기반에 선언된 함수인지 확인한다. 아니면 InvalidArgument "Behavior tree script node {Node} cannot find the overridable function {Function} on {Base}". ID 표는 실행 노드가 쥔다.

**실행 노드**(`BtRuntimeScriptTask` 등 — 공유, 3.2절):
- 알림 표지는 공유 노드 생성자가 정하므로 instance마다 다를 수 없다. 그래서 스크립트 실행 노드는 알림 표지(task tick·task finished, 보조 노드 relevant·cease·tick, service search)를 모두 켜고, 처리기가 호출 때의 구현 판정(14.5절)과 memory 비트로 거른다(AID86). UE와 다른 점: tick을 구현하지 않은 스크립트 노드도 component tick을 깨운다(성능 차이 — 14.10절).
- node memory(task): `{ObjectHandle instance; float tickTimeLeft; bool missingReported}` — `missingReported`는 있어야 할 객체를 빌리지 못한 Error를 남겼는지다(memory마다 한 번 — 14.12절). 경고 표지(NotReady·AI 전용·조건 Error 기록함)와 호출 상태는 객체에 있다(14.3절·AID93·AID104). decorator·service memory는 `{instance; missingReported}`뿐이다(`BtScriptNodeMemory` — task는 여기에 `tickTimeLeft`를 더한 `BtScriptTaskMemory`).

**노드 instance 수명**(UE `BTNode.cpp:90–117`, `BehaviorTreeTypes.cpp:92–115`):
- `InitializeMemory(Initialize)`: World의 TypeRegistry로 TypeId를 해석한다(R2 뒤에도 같은 persistent id — 새 revision). 등록되지 않았거나, Sparks 클래스가 아니거나(외부 instance 함수표 없음), 기반의 파생이 아니면 만들기 실패다. 객체는 S2 `CreateScriptObject`(outer = 소유 `BehaviorTreeComponent` — UE `GetOuter`)로 만든다. 만든 뒤 호출 상태를 채운다.
- 참조: `BehaviorTreeComponent`의 `scriptNodeObjects`(reflected Transient strong 참조 배열 — 저장하지 않음, UE `NodeInstances`)에 넣어 GC 수명을 잡는다. `ObjectRefArray`에는 미리 확보하는 API가 없어서 만든 뒤 넣고, 넣기가 실패하면 만든 객체를 `DestroyScriptObject`로 되돌린 뒤 만들기 실패다(14.12절 AID95).
- `InitializeMemory(RestoreSubtree)`: 보관했던 같은 객체를 다시 쓴다(UE `NextInstancedIndex` 재사용 — memory byte 복사라 handle이 그대로다). 호출 상태(트리 instance id·component)는 다시 채운다(UE도 매번 `SetOwner`·`InitializeFromAsset` — `BTNode.cpp:107–114`).
- `CleanupMemory(StoreSubtree)`: 객체를 남긴다. 대기 중 비동기는 취소한다(S3 — UE는 Store 때도 `OnInstanceDestroyed`를 부른다).
- `CleanupMemory(Destroy)`: S2 `DestroyScriptObject`로 파괴하고 목록에서 뺀다(AID87). 강제 정지(`StopTree` Forced — `BehaviorTreeComponent.cpp:251–258`)는 latent 중단이 끝나지 않은 채 여기 올 수 있다 — 파괴가 대기 중 비동기를 취소하므로 늦은 Finish가 없다.
- 호출 중 파괴: `Receive*` 안에서 `StopLogic`·`Cleanup`을 불러도 그 객체는 World 파괴 경계(미룬 파괴)라 호출 동안 살아 있다.
- 만들기 실패(해석 실패·S2 오류·목록 확보 실패·script session 없음): Error "Behavior tree {Tree} could not create script node {Node} ({Error})" 뒤 node memory의 instance가 null이다. 그 노드는 task면 Failed, decorator면 조건 거짓, service면 할 일 없음이다(AID91).

### 14.5 호출 규칙(구현 판정·호출 결과·AI 버전)

- **구현 판정**: 각 처리기는 부르기 직전에 AI 버전과 일반 버전 각각을 S1로 묻는다(AID85). `Overridden`만 구현 있음이다. `NotReady`는 Warning 한 번(객체마다) 뒤 구현 없음으로 본다(`OffThread`는 생기지 않는다 — BT는 World 게임 스레드).
- **호출 결과(개정 66 — AID98)**: 처리기는 가상 호출 대신 생성 호출 helper `GeneratedType<기반>::RocksScriptCall_F(object, args)`(Object/ScriptProxy.h `ScriptCallOutcome` — 대리 dispatch와 같은 판정)로 스크립트 구현을 부른다. `called`가 거짓이면(격리 skipped·Detach·EndWorld·편집 모드 등 EI10d d-D6 행 — `reason`이 원인) 그 호출을 구현 없음과 같게 처리한다: task는 결과 칸을 Failed(실행)·Aborted(중단)로, decorator는 거짓, service는 할 일 없음. Warning 한 번(객체·함수마다) "Behavior tree script node {Node} could not run {Function} ({Error}); it is treated as not implemented". 이로써 task가 InProgress로 영원히 멈추지 않는다. 기반의 C++ 본문은 비어 있다 — 스크립트의 `base.F(...)`(EI10 e10-D5)는 구현 안에서 그 본문을 부를 뿐이므로 실패로 보지 않는다(개정 65의 "빈 본문 표지"는 `base.` 호출과 대리 실패를 가르지 못해 버렸다).
- **AI 버전 선택**: owner가 AiController면 AI 버전이 구현됐을 때 AI 버전, 아니면 일반 버전(UE 순서). AI 버전만 구현했고 owner가 AiController가 아니면 UE는 아무것도 부르지 않는다(task는 InProgress로 남는다). Rocks는 UE 결과를 지키되 Warning 한 번(객체마다) "Behavior tree script node {Node} implements only the AI version of {Function} but its owner is not an AI controller"를 남긴다(AID92).

### 14.6 task 실행(UE `BTTask_BlueprintBase.cpp`)

- `ExecuteTask`(`:47–70`): 결과 칸 = (실행 또는 tick 구현이 있으면) InProgress, 아니면 Failed. 중단 표지 끔. 실행 구현이 있으면 `storeFinishResult`를 켜고 AI·일반 선택(14.5절)대로 부른 뒤 끄고 결과 칸을 돌려준다.
- `AbortTask`(`:72–98`): 대기 중 비동기 취소(S3 — UE `:76`). 결과 칸 = 중단 구현이 있으면 InProgress, 아니면 Aborted. 중단 표지 켬. 같은 꼴로 `ReceiveAbortAi`·`ReceiveAbort`.
- `TickTask`(`:100–117`): tick 구현이 없으면 할 일 없음(알림 표지는 켜져 있다 — 14.4절). 카운트다운(UE `FIntervalCountdown` — `AITypes.h:591–633`): 간격이 0 이하면 매 tick 그 dt로 부른다. 아니면 `tickTimeLeft -= dt`, 0 이하가 되면 dt = `interval − tickTimeLeft`(UE `GetElapsedTimeWithFallback`)로 부르고, 부른 **뒤** `tickTimeLeft = interval`(UE `:102–116` — `Reset`이 호출 뒤다. 개정 66). 그래서 실행 첫 tick의 dt는 `interval + dt`이고(memory 0에서 시작), tick 안 `FinishExecute`로 끝나면 `OnTaskFinished`의 0을 `Reset`이 덮어 다음 실행의 첫 tick도 간격 하나를 기다린다(UE 그대로). tick 단계는 위상 변경을 미루므로(SuspendScope) 호출 뒤 memory 쓰기가 안전하다.
- `OnTaskFinished`(`:119–129`): 기반 동작(메시지 관찰 해제 — 8장) 뒤 `tickTimeLeft = 0`(다시 실행되면 첫 tick에 바로). 결과가 InProgress가 아니면 대기 중 비동기 취소(S3 — UE `:125–128`).
- 메시지: `SetFinishOnMessage`가 등록한 메시지가 오면 기반 task 메시지 규칙(8장)으로 끝난다.

### 14.7 decorator 실행(AI7b — UE `BTDecorator_BlueprintBase.cpp`)

- `CalculateRawConditionValue`(`:244–263`): 조건 구현이 있으면 AI·일반 순서로 부른다. `Result` 실패는 Error "Behavior tree script decorator {Node} condition failed ({Error})" 뒤 거짓이다(AID83). 관찰 tick이 매 프레임 부르므로 Error는 객체마다 다음 성공까지 한 번만 남긴다(호출 상태 표지 — AID104). 구현이 없으면 거짓이다(UE `CurrentCallResult = false` — 조건 없는 decorator는 통지용이고 반전으로 참을 만든다).
- 통지(`:21–28`·`:59–63`): 실행 시작·끝(`OnNodeActivation`·`OnNodeDeactivation`), 관찰 활성·비활성(`OnBecomeRelevant`·`OnCeaseRelevant`), tick은 구현 판정으로 거른다. 관찰 활성·비활성 처리(blackboard 관찰 등록 — AI7c)는 늘 한다(UE: 조건 구현이 있거나 `bIsObservingBB`면 늘 켠다).
- `isObservingBlackboard`(UE `bIsObservingBB` — `:44`): 클래스에 blackboard key selector 필드가 있는지다(AI7c — 그 전에는 거짓). 관찰 key 이름은 중단 모드가 None이 아닐 때만 모은다(UE `PostLoad` `:70–76`).
- 조건 tick(`:105–110`·`:143–147`·`:186–222`): "조건 tick 필요" = 조건 구현이 있고 (`isObservingBlackboard`가 거짓이거나 `checkConditionOnlyBlackboardChanges`가 거짓)(UE `GetNeedsTickForConditionChecking` — 헤더 `:224`). 관찰 중 tick마다(tick 재정의를 부른 뒤) 그 자리에서 필요한지 묻고, 필요하면 중단 종류를 다시 판정해 요청한다(UE는 관찰 활성 때 `bNotifyTick`을 켜고 비활성 때 끈다 — Rocks는 tick 표지가 늘 켜져 있어 비트가 필요 없다, AID105)(UE `EvaluateAbortType`·`RequestAbort`): 중단 모드 None이면 할 일 없음, 실행 중인 가지(`IsExecutingBranch`)이고 모드가 Self·Both이며 조건이 반전값과 같으면 `RequestBranchDeactivation`, 실행 중이 아닌 가지이고 모드가 LowerPriority·Both이며 조건이 반전값과 다르면 `RequestBranchActivation`. 조건이 그대로여도 tick마다 판정한다(UE 그대로).

### 14.8 service 실행(AI7b — UE `BTService_BlueprintBase.cpp`)

- `OnBecomeRelevant`·`OnCeaseRelevant` → `ReceiveActivation(Ai)`·`ReceiveDeactivation(Ai)`(비활성은 대기 중 비동기 취소 뒤 — UE `:72`), `OnSearchStart` → `ReceiveSearchStart(Ai)`, `TickNode` → `ReceiveTick(Ai)`(간격은 기반 service).
- 부모 활성(`NotifyParentActivation` — `BTService.cpp:36–64`): UE는 template의 `bNotifyTick`·`bNotifyOnSearch`가 모두 거짓이면(BP는 구현 비트로 정한다 — `BTService_BlueprintBase.cpp:19–22`) 간격 재설정·검색 시작·`callTickOnSearchStart` tick을 통째로 건너뛴다. Rocks 공유 노드는 표지를 켜 두므로, 처리기가 "tick도 검색 시작도 구현 없음"이면 같은 효과를 건너뛴다(기반 `NotifyParentActivation`을 virtual로 두고 스크립트 service가 구현 판정을 넘긴다 — AID106).
- tick 구현이 없는 service도 표지 때문에 tick된다. 그때는 난수를 뽑지 않고 다음 간격(`interval`)까지 쉰다(UE는 tick하지 않는다). 난수 순서는 UE와 같지만, 탐색 시작만 구현하고 `callTickOnSearchStart`를 켠 service는 예외다. UE는 그 tick에서 다음 간격의 난수를 한 번 더 뽑는다.
- 탐색 시작과 `callTickOnSearchStart` tick은 composite에 붙은 service에만 온다. task에 붙은 service는 task를 실행할 때 켜지므로 받지 않고, 뿌리에 붙은 service는 시작할 때 두 번 받는다(UE와 같다).

### 14.9 노드별 값·blackboard key·함수 모음(AI7c)

UE는 노드마다 스크립트 객체를 복제하므로 편집한 값이 이미 객체에 있다. Rocks의 에셋 노드에는 Sparks 객체가 없어(AID82) 값을 묶음에 두고, 객체를 만들 때 옮긴다.

| 단계 | 내용 |
|---|---|
| AI7c1 | 공용 모듈 `PropertyBinding` 분리, 노드별 값 `scriptValues` |
| AI7c2 | `BlackboardScriptKey`, key 해석, decorator 관찰 key와 `checkConditionOnlyBlackboardChanges` |
| AI7c3 | `BtScriptNode`의 blackboard 함수 모음 |
| AI7c4 | `BlackboardComponent`의 스크립트 함수(이름으로 — UE `BlackboardComponent.h`의 `BlueprintCallable`) |

**공용 모듈 `PropertyBinding`(AID107).** 묶음 멤버와 객체 필드 사이를 옮기는 코드는 StateTree 13.4절에 이미 있다. BT가 StateTree에 의존하지 않게 `Engine/Source/Runtime/PropertyBinding`으로 뗀다(UE도 `PropertyBindingUtils` 모듈이 따로다). 의존은 `ObjectRuntime`뿐이고 리플렉션 타입은 없다.

| 옛 이름(StateTree) | 새 이름(PropertyBinding) |
|---|---|
| `StateTreeCopyEnd` | `PropertyCopyEnd` |
| `StateTreeCopyKind` | `PropertyCopyKind` |
| `StateTreePropertyCopy`의 두 끝·종류·승격 칸 | `PropertyCopy`(`StateTreePropertyCopy`는 이것에서 파생해 실행 자리 칸만 더한다) |
| `StateTreeCopyRules` | `PropertyCopyRules`(`ReferenceTypeOf`는 `StateTreePropertyRefType::Of`로 StateTree에 남는다) |
| `StateTreeCopyValues` | `PropertyCopyValues` |
| `StateTreeObjectValueLink` | `PropertyBagObjectLink` |

**노드별 값(AI7c1).** 에셋 노드 셋에 `scriptValues`(`PropertyBag`, 분류 Script)를 둔다. 멤버 이름이 Sparks 필드 이름이고 대소문자를 가린다.
- template은 묶음의 사본을 실행 노드에 둔다. 클래스가 아직 없을 수 있으므로 이름과 형식은 여기서 보지 않는다(AID90).
- 객체를 만들 때 `ScriptObjectPrepare`(필드 초기값 뒤, Awake 전)에서 멤버마다 `PropertyBagObjectLink::ToObject`로 이어 쓴다. 종류와 형식이 같아야 하고 수를 바꾸지 않는다.
- 잇거나 쓰지 못한 멤버는 Error `Behavior tree script node {Node} could not set {Member} ({Error})` 뒤 건너뛰고 나머지는 쓴다. 객체는 만든다(UE도 없어진 변수의 값을 버리고 노드를 돌린다 — AID108).
- 되살린 subtree의 객체에는 다시 쓰지 않는다. 스크립트가 바꾼 값이 남는다(UE도 같은 instance를 다시 쓴다).

**blackboard key(AI7c2).** Sparks에는 `Name`이 없어 `BlackboardKeySelector`를 그대로 보일 수 없다(SparksBinding B4). 스크립트용 `BlackboardScriptKey`(`ROCKS_STRUCT(ScriptType)`)를 둔다: `keyName`(`String`), `noneIsAllowed`(UE `bNoneIsAllowedValue`). Sparks 필드와 `scriptValues` 멤버가 같은 타입을 쓴다(AID109).

```
class Chase : BtScriptTask {
    @edit var Target: BlackboardScriptKey;
    override fn ReceiveExecute(_: Actor?) {
        if (BlackboardValueAsActor(Target) == null) { FinishExecute(false); }
    }
}
```

- 해석(UE `ResolveBlackboardSelectors`): 값을 쓴 바로 뒤, 같은 `prepare`에서 클래스의 `BlackboardScriptKey` 필드를 모두 트리 blackboard로 푼다. 트리에 blackboard가 없으면 하지 않는다. 규칙과 Warning은 `BlackboardKeySelector::ResolveSelectedKey`(2.7절)와 같다 — 이름이 비었고 None이 허용되지 않으면 첫 key를 고르고, 고른 이름을 필드에 쓴다. 허용 종류 목록은 없다(모두 허용).
- 번호는 필드에 두지 않는다. 함수가 부를 때마다 이름으로 찾는다(UE 함수 모음도 `SelectedKeyName`으로 찾는다). 스크립트가 이름을 바꾸면 다음 호출부터 새 key다.
- 관찰(UE `CollectBlackboardSelectors`): decorator가 관찰을 시작할 때 `@edit`이나 `@save`인 `BlackboardScriptKey` 필드(Transient가 아닌 것 — 필드 표지로는 둘을 가르지 못한다)의 key마다 관찰자를 한 번씩 건다. 이름은 그때의 객체 값이다. 중단 모드가 None이면 걸지 않는다. 통지는 14.7절의 조건 tick과 같은 판정을 한 번 한다. 조건 구현이 없으면 판정하지 않는다. 관찰을 끝낼 때 `ReceiveObserverDeactivated`보다 먼저 푼다(UE 순서).
- 관찰자의 주인은 실행 노드가 아니라 스크립트 객체다. 같은 subtree를 두 번 쓰면 실행 노드가 하나라, 한쪽이 끝날 때 다른 쪽 관찰까지 풀린다(AID110).
- `checkConditionOnlyBlackboardChanges`(UE `bCheckConditionOnlyBlackBoardChanges`, 기본 거짓)가 참이고 관찰할 필드가 있으면 조건 tick을 하지 않는다(14.7절의 "조건 tick 필요"). 필드가 있는지는 관찰을 시작할 때 보고 호출 상태에 둔다. 그래서 관찰 중에 R2로 필드를 더하거나 지우면 다음 관찰부터 반영된다. 관찰을 걸지 못하면 필드가 없는 것으로 보아 조건 tick이 대신 본다.

**함수 모음(AI7c3 — UE `BTFunctionLibrary.h:35–117`).** `BtScriptNode`의 `ScriptCallable` 함수라 세 기반이 함께 쓴다.

| 함수 | UE | 값 |
|---|---|---|
| `OwnerComponent()`·`OwnerBlackboard()` | `GetOwnerComponent`·`GetOwnersBlackboard` | 없으면 비었다 |
| `BlackboardValueAs{Object,Actor,Class,Enum,Int,Float,Bool,Vector,Rotator}(key)` | `GetBlackboardValueAs…` | key가 없거나 종류가 다르면 그 종류의 기본값(2.1절). Actor는 Actor가 아닌 객체면 비었다 |
| `BlackboardValueAs{String,Name}(key) → Result<string>` | 같음 | 사본을 만들지 못하면 오류. Name은 문자열로 준다 |
| `SetBlackboardValueAs{Object,Class,Enum,Int,Float,Bool,String,Name,Vector,Rotator}(key, value)` | `SetBlackboardValueAs…` | 실패는 객체마다 한 번 Warning `Behavior tree script node {Node} could not set blackboard key {Key} ({Error})`(UE는 조용히 무시. tick마다 쓰는 스크립트가 로그를 채우지 않는다) |
| `ClearBlackboardValue(key)` | 같음 | key가 없으면 할 일 없음 |

`Class`는 `ClassRef<Actor>`다. Actor 파생이 아닌 클래스 값은 빈 것으로 읽는다(AID112).

**이름 함수(AI7c4 — UE `BlackboardComponent.h`의 `BlueprintCallable`).** `BlackboardComponent`가 key를 문자열 이름으로 고르는 함수를 Sparks에 보인다. C++ 이름은 `Script…`이고 Sparks 이름은 `Script`를 뺀 것이다.

| 함수 | 값 |
|---|---|
| `ValueAs{Object,Actor,Class,Enum,Int,Float,Bool,Vector,Rotator}(key)` | 노드 함수와 같다 |
| `ValueAs{String,Name}(key) → Result<string>` | 사본. 오류는 할당 실패 |
| `SetValueAs{Object,Class,Enum,Int,Float,Bool,String,Name,Vector,Rotator}(key, value) → Result<void>` | key 없음 NotFound, 종류 다름 TypeMismatch(Sparks에서는 `InvalidArgument`). 없는 key에 쓰려던 이름은 이름 pool에 넣지 않는다 |
| `IsVectorValueSet(key)`·`ClearValue(key)` | UE와 같다 |
| `LocationFromEntry(key) → Result<vec3>`·`RotationFromEntry(key) → Result<Rotator>` | 뽑을 수 없으면 NotFound(UE는 bool과 out 인자) |

들이지 않는 것: `ClearBlackboardValueAsVector`·`StartUsingExternalEvent`·`StopUsingExternalEvent`(UE에서 폐기됐고 뒤의 둘은 본문이 비었다).

### 14.10 결정·UE와 다른 점

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| AID82 | 노드 instance 경계 | 에셋 노드는 `ClassRef`·노드별 설정, Sparks 객체는 BT instance마다 World에 | Sparks 객체는 runtime이 묶은 Registry에만 있다(EI10d) |
| AID83 | decorator 조건 | `Result<bool>`, 실패는 Error(다음 성공까지 한 번) 뒤 거짓 | FD13 반환 제약, 실패를 보이게, 매 tick 로그 폭주 방지 |
| AID84 | 실행·중단 중 아닐 때 Finish | Warning 뒤 무시 | UE는 조용히 무시 — 스크립트 실수를 보이게 |
| AID85 | 구현 판정 | 호출마다 S1 `QueryScriptOverride`(캐시 없음) + 호출 helper 결과(AID98) | R2가 재정의를 바꾸면 다음 호출부터(EI10d d-D10). 대리가 C++로 돌아온 호출을 구현 없음으로(멈춤 방지) |
| AID86 | 알림 표지 | 스크립트 실행 노드는 모두 켜고 처리기가 거른다 | 공유 실행 노드의 표지는 instance마다 다를 수 없다 |
| AID87 | instance 파괴 | `CleanupMemory(Destroy)`에서 S2로 명시 파괴, 보관은 유지 | Rocks는 명시 수명(UE는 Destroy 뒤에도 `NodeInstances`에 남겨 재사용하고 `RemoveAllInstances`·`Cleanup`이 치운다) |
| AID88 | 객체 만들기 경로 | World 추상 S2(ScriptWorld가 채움) — 수명 hook·`@cvar` 거울·노드별 값 포함 | WorldService와 같은 수명이어야 instance가 붙는다. Ai는 ScriptWorld에 의존하지 않는다 |
| AID89 | 비동기 취소 | S3, UE `AbortLatentActions` 자리에서 | 같은 객체의 다음 실행을 늦은 Finish가 끝내지 않게 |
| AID90 | 클래스 해석 시점 | template은 TypeId만, instance 만들기 때 World TypeRegistry로 해석 | template은 World 밖·공유, Sparks 등록은 session 묶기 때 |
| AID91 | 만들기 실패 | Error 뒤 task Failed·decorator 거짓·service 무동작 | 실패를 보이게, BT는 계속 돈다 |
| AID92 | AI 버전만 + 비 AiController | UE 결과 그대로, Warning 한 번 | UE는 조용히 아무것도 부르지 않는다 |
| AID107 | 값 옮기기의 자리 | 공용 모듈 `PropertyBinding` | StateTree와 BT가 같은 코드를 쓴다. BT가 StateTree에 의존하지 않는다(UE `PropertyBindingUtils`) |
| AID108 | 맞지 않는 노드별 값 | Error 뒤 그 값만 건너뛴다(StateTree `inputs`는 만들기 실패) | UE BT는 없어진 변수를 버리고 돈다. StateTree 값은 binding 대상이라 빠지면 tree의 뜻이 바뀐다 |
| AID109 | 스크립트의 key 타입 | `BlackboardScriptKey`(이름 문자열) | Sparks에 `Name`이 없다. 번호를 값에 두면 다른 트리의 key를 가리킬 수 있다 |
| AID110 | 관찰자 주인 | 스크립트 객체 | 실행 노드는 같은 subtree 여러 instance가 함께 쓴다 |
| AID112 | 스크립트의 클래스 값 | `ClassRef<Actor>`(UE `UClass*`) | Sparks에 모든 클래스를 뜻하는 형식이 없다(메타 컴파일러가 `ClassRef<Object>`를 거부한다). blackboard에 두는 클래스는 거의 Actor 파생이다. 다른 클래스 값은 C++ 노드가 쓴다 |

UE와 다른 점(정리): (1) tick을 구현하지 않은 스크립트 노드도 component tick을 깨운다(AID86 — 비용만 다르고 결과는 같다). (2) 노드 instance는 Destroy 정리 때 파괴한다(AID87). (3) 재정의 추가·삭제(R2)가 살아 있는 노드에 다음 호출부터 반영된다(UE BP 재컴파일은 instance를 다시 만든다). (4) 실수 진단 Warning(AID84·AID92·호출 실패). (5) decorator가 관찰하는 key는 에셋에 적힌 이름이 아니라 관찰을 시작할 때의 객체 값이다(UE는 에셋을 읽을 때 모은다). 스크립트가 바꾼 이름과, 비어 있어 첫 key로 고른 이름도 관찰한다.

### 14.11 시험

`Ai/Tests/BtScriptNodeTests.cpp`(`BtScript_` 접두). Sparks 모듈을 컴파일해 World에 붙이는 ScriptRuntime 시험 장면(EI10d `ScriptOverrideTests`의 장면 도우미)을 쓴다.
- 기반(S1–S3은 Sparks 세션 시험이 덮고, 여기서는 쓰는 쪽): 수명 hook 없이 만든 객체가 없음(Awake 뒤 재정의가 돈다), Tick hook 클래스 거부, 파괴가 비동기를 취소함.
- template: 클래스 null·기반 자신 거부, 함수 찾기(ScriptOverridable·기반 선언 확인), 등록 전 클래스로 template 만들기(성공 — 해석은 instance 때).
- 수명: 만들기·component 목록·보관/되살림 같은 객체와 필드 값 유지·보관 중 GC 생존·되살림 뒤 문맥 다시 채움·파괴, 재귀 하위 트리(같은 트리가 stack에 둘 — 객체가 각각이고 `IsTaskExecuting`·`IsServiceActive`가 자기 instance), 목록 확보 실패 주입, 만들기 실패 Error·Failed, script session 없는 World, `Receive*` 안 `StopLogic`이 호출 중 객체를 파괴하지 않음, 강제 정지가 latent 중단 중일 때.
- 호출 규칙: 살아 있는 instance의 R2 재정의 추가(다음 호출부터 실행)·삭제(멈추지 않고 구현 없음 결과), 격리 뒤 호출(helper `called` 거짓 → 구현 없음·Warning 한 번), `base.` 호출이 결과를 바꾸지 않음, AI 버전만 + 비 AiController(Warning 한 번·InProgress).
- task: 실행 구현만·tick만·둘 다 없음(Failed)·AI 우선, 동기 `FinishExecute`(결과 칸)·나중 `FinishExecute`(latent), `ReceiveAbort` 안 동기 `FinishExecute` → Succeeded, `ReceiveExecute` 안 동기 `FinishAbort` → Aborted, 실행 중 아님 Warning, 중단(구현 있음 InProgress → `FinishAbort`, 없음 Aborted), 중단 뒤 늦은 비동기 `FinishExecute`가 다음 실행을 끝내지 않음, tick 간격(기본 −1 매 tick, 첫 tick dt = interval + dt, 간격 dt 식), 메시지 끝내기(`AiRequestId::Invalid()` 포함)·등록 실패 Error.
- decorator(AI7b): 조건 참·거짓·Error case(Error 한 번·성공 뒤 다시)·구현 없음 거짓(반전이면 참), 관찰 tick 매 tick 판정과 Self·LowerPriority 중단, 중단 모드 None + key selector 있음(AI7c 뒤), 활성·실행 통지 순서.
- service(AI7b): 활성·검색 시작·tick·비활성(비동기 취소), tick·검색 시작 모두 없음이면 부모 활성 효과를 건너뜀, `callTickOnSearchStart`·`restartTimerOnEachActivation`과 구현 조합.
- AI7c: 14.14절.

### 14.12 AI7a 구현 세부(개정 65)

구현일 2026-12-18. 14.2절 선행 S1–S3은 Sparks 세션이 [ScriptRuntime 46장 33.12절](../ScriptRuntime/46-ScriptObjects.ko.md)(8ec274950)로 넣었고, 에셋 경계는 [47장 33.13절 EI10f](../ScriptRuntime/47-EI10f.ko.md)(6e26624fb)이다. 요청 권장안과 다른 점과 이 단계에서 정한 세부다.

**받은 기반(요청과 다른 점).**
- S1 `QueryScriptOverride(const Object&, const Guid&)`(Object/ScriptProxy.h)는 요청 그대로다.
- S2는 `World::CreateScriptObject(TypeId, ObjectHandle outer, const ScriptObjectPrepare&)`이고 결과는 `Result<RootRef<Object>>`(생성 루트)다. 노드는 루트를 쥔 채 `scriptNodeObjects`에 넣고 범위 끝에서 루트를 놓는다. 순서는 `@cvar` 거울 → `$init` → prepare → Awake → Enable이다(요청은 prepare가 `$init` 앞이었다 — 캡처하지 않는 클래스의 `$init`이 노드별 값을 덮지 않게 Sparks가 정정, AI7c에 맞다). outer가 있으면 이름은 `<Class>_<n>`이다.
- 일반 Object 파생 Sparks 클래스(BT 스크립트 기반 셋)는 수명 hook·`on` handler를 선언할 수 없다(HookUnavailable). 엔진과는 재정의 함수로만 만난다. 그래서 14.2절의 Tick hook 거부는 BT 노드 클래스에서 생기지 않는다(host의 일반 규칙으로 남는다).
- S2 파괴 `World::DestroyScriptObject`는 스크립트 호출 안이면 가장 바깥 진입 끝까지 미룬다(그동안 객체는 산다 — 14.4절 "호출 중 파괴"가 기반으로 보장된다). host가 없는 World(스크립트 session 끝 뒤)는 Registry 파괴 요청만 한다.
- S3 `World::CancelPendingScriptCalls`: 지금 도는 조각은 취소하지 않는다(await 지점에서만 — UE `AbortLatentActions`도 등록된 latent만 지운다).
- EI10f: 에셋 범위 Registry는 Sparks 객체를 만들 수 없다(WrongContext). AID82(에셋 노드는 `ClassRef`·설정만)와 같은 경계다. 노드별 값 묶음의 형식(필드 이름 대응인지 Sparks 필드 manifest ID인지)과 instance 수명(공유 또는 instance마다)은 AI7c가 정한다 — 수명은 AID82대로 BT instance마다다.
- Sparks 노드는 Game lane 전용이다(worker 스레드에서는 재정의가 돌지 않는다). BT는 World 게임 스레드에서만 돈다(14.5절 `OffThread`가 생기지 않는다는 전제와 같다).

**파일.** 스크립트 기반 `Public/Ai/BehaviorTree/Script/BtScriptTask.h`(호출 상태 `BtScriptCallState.h`), 에셋 노드 `Public/Ai/BehaviorTree/Tasks/BtTaskScriptNode.h`, 실행 노드 `Private/BehaviorTree/Tasks/BtRuntimeScriptTask.h`와 `BtScriptTasks.cpp`(template·수명·task), 기반 본문 `Private/BehaviorTree/Script/BtScriptTask.cpp`. decorator·service 기반(`BtScriptDecorator`·`BtScriptService`)과 그 노드는 AI7b가 더한다.

**결정.**

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| AID93 | 호출 상태 | 객체 native 칸 `BtScriptCallState`: World 포인터, 소유 component handle, 실행 노드 포인터, 트리 instance 기록 번호(`instanceIdIndex`), 주인 Actor·controller handle, `storeFinishResult`·`isAborting`·`currentCallResult`, 경고 표지(NotReady·AI 전용·함수별 호출 실패). `CleanupMemory(Destroy)`가 파괴 전에 비운다 — 미룬 파괴 동안 남은 호출 가능 함수는 "실행 중 아님" Warning이고, 풀린 template의 노드 포인터를 쓰지 않는다 | 호출 상태는 UE도 노드 객체에 둔다. 파괴가 미뤄질 수 있다(so-D5) |
| AID94 | 주인 | `OwnerActor` = component 주인 Actor(UE `SetOwner(OwnerComp.GetOwner())`), `OwnerController` = 그 Actor가 AiController면 그것(UE `Cast<AAIController>`), AI 버전의 pawn = 그 controller의 `PawnHandle`(UE `AIOwner->GetPawn()`). Rocks `BrainComponent::AiOwner`의 pawn 경로(pawn에 붙은 brain)는 쓰지 않는다 | UE 기반과 같은 판정 |
| AID95 | 목록 넣기 | 만든 뒤 `scriptNodeObjects`에 넣고, 실패면 `DestroyScriptObject`로 되돌린 뒤 만들기 실패(Error, 14.4절 AID91 결과) | `ObjectRefArray`는 확보 API가 없다 |
| AID96 | 두 번 정리 | `CleanupMemory(Destroy)`는 목록에서 뺀 handle만 파괴한다(목록에 없으면 할 일 없음) | 탐색 되돌림·보관 사본이 같은 handle을 byte로 가질 수 있다 — 두 번째 정리가 host Warning을 내지 않게 |
| AID97 | 자기 instance 상태 | component에 `TaskStatus(task, instanceIndex)`와 `FindInstanceByIdIndex(uint16)`를 더한다. `IsTaskExecuting`·`IsTaskAborting`과 Finish 판정은 자기 instance의 상태다. latent 끝(`FinishLatentTask`·`FinishLatentAbort`)은 기존 경로 그대로다(UE와 같이 노드로 instance를 찾는다) | 재귀 하위 트리(같은 template이 stack에 둘)에서 남의 instance 상태를 보지 않게 |

**로그 문구(그대로).**
- 만들기 실패: Error "Behavior tree {Tree} could not create script node {Node} ({Error})". `{Tree}`는 template 에셋 이름이다.
- template: InvalidArgument와 Error "Behavior tree script node {Node} has no script class", "Behavior tree script node {Node} must use a Sparks class derived from {Base}", "Behavior tree script node {Node} cannot find the overridable function {Function} on {Base}".
- 호출: Warning "Behavior tree script node {Node} could not run {Function} ({Error}); it is treated as not implemented"(객체·함수마다 한 번 — 개정 66), Warning "Behavior tree script node {Node} implements only the AI version of {Function} but its owner is not an AI controller"(객체마다 한 번), Warning "Behavior tree script node {Node} override check for {Function} is not ready; it is treated as not implemented"(NotReady — 객체마다 한 번).
- 호출 가능 함수: Warning "Behavior tree script task {Node} FinishExecute was called while the task is not executing", "Behavior tree script task {Node} FinishAbort was called while the task is not aborting", Error "Behavior tree script task {Node} could not wait for message {Message} ({Error})". 호출 상태가 비었으면(만들기 전·파괴 뒤) `{Node}`는 객체 이름이 아니라 "(detached)"다. 메시지 등록에 닿지 못했으면(떨어짐·component 없음) `{Error}`는 NotReady다.
- 객체 빌리기 실패(개정 66): Error "Behavior tree {Tree} could not use script node {Node} ({Error})"(memory마다 한 번 — handle이 있는데 외부 파괴 등으로 빌리지 못함. handle이 null이면 만들기 실패 Error가 이미 있다), Error "Behavior tree {Tree} script node {Node} could not find its tree instance"(memory가 stack instance 밖 — 생기면 결함).

**시험 장면.** `Ai/Tests/BtScriptNodeTests.cpp`는 Engine 없이 World 하나를 만든다(ScriptWorld 시험 꼴: TypeRegistry에 ScriptWorld·Ai 타입 등록, schema 글 → Sparks 컴파일 → session, `ScriptWorldSubsystem`을 꽂은 Game World, BeginPlay 뒤 `World::Tick`). BT 에셋은 BT 시험 환경(`TreeEnv` — 자기 Registry)에서 짓고 template 묶음을 World의 component에 준다(TypeId가 같은 영구 값이라 Registry가 달라도 맞다). Ai 시험 의존에 ScriptRuntime·ScriptWorld·SparksCompiler·SparksTestHost·ReflectionTestFixtures를 더한다(FoundationTests 규칙 — 시험 전용).

**비동기 시험(개정 71).** 재정의 본문은 동기 진입이라 `Launch(Later())`(ScriptRuntime 50장 37절)로 기다리는 실행을 건다. `Ai/Tests/BtScriptAsyncTests.cpp`(`BtScriptAsync_` 6개): 기다린 뒤 `FinishExecute`, 중단·그 자리 끝·강제 파괴가 기다림을 끊는 것, 기다린 뒤 `FinishAbort`, service가 꺼질 때 통지보다 먼저 끊는 것, `ReceiveExecute` 안에서 트리가 멈춰도 객체가 그 호출 동안 사는 것.

**리뷰 반영(개정 66).** 시험을 처음 돌리기 전 읽기 리뷰에서 나온 것을 고쳤다.

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| AID98 | 구현 없음 판정 | 가상 호출 + 빈 본문 표지 대신 생성 호출 helper `RocksScriptCall_F`의 `called`·`reason`(14.5절) | 스크립트가 `base.F(...)`를 부르면 C++ 본문이 돌아 "대리가 C++로 돌아옴"과 구분되지 않았다 — `FinishExecute(true)`를 적어도 Failed와 잘못된 Warning이 됐다 |
| AID99 | 객체 접근 | 처리기는 `World::With<BtScriptTask>`로 호출 동안 Borrow를 쥔다(raw pointer를 Borrow 밖으로 내지 않는다) | Borrow 계약(ObjectRefs.h — 종료 뒤 포인터 사용 금지) |
| AID100 | UE와 다른 것 줄이기 | `IsTaskAborting` = `bIsAborting`, tick `Reset`은 호출 뒤, `SetFinishOnMessageWithId`의 id는 int32·메시지 이름은 `StringView`(Sparks `string` — 메타 RMC2601: Name은 노출할 수 없다), `customDescription`은 EditorOnly(14.3절·14.4절·14.6절) | UE 그대로 |

시험(`BtScript_` 11개): 트리는 [스크립트 task, Next] 꼴이고 Next는 늘 실행 중으로 남아 트리 완료(SingleRun의 `StopTree` — 객체 파괴)와 판정 frame을 떼어 놓는다. TreeEnv는 World보다 먼저 선언한다(World 정리가 template 묶음의 시험 노드를 지우며 TreeEnv 기록을 쓴다). World마다 `WorldDesc::context` 뒤 칸을 늘린다(살아 있는 World끼리 겹치지 않는다). 메시지 이름을 intern하므로 World에 `NamePool`을 준다(`WorldDesc::objects.names` — 없으면 `SetFinishOnMessage`가 NotReady Error). 메시지 이름을 intern하므로 World에 `NamePool`을 준다(`WorldDesc::objects.names` — 없으면 `SetFinishOnMessage`가 NotReady Error). 더한 시험: 실행 안 `FinishAbort`(Aborted — UE `RequestExecution(LastResult)`가 Aborted·InProgress를 걸러 다음 실행을 요청하지 않으므로 Looped여도 다시 시작하지 않고 Next도 돌지 않으며 트리가 멈춘 채 객체가 남는다), `ReceiveAbort` 안 `IsTaskAborting` 참, AI 버전 tick·중단, tick 지난 시간 값(첫 tick `interval + dt`, 이후 3 frame), 메시지 끝내기(요청 id 거름·아무 요청), latent 중단의 `FinishAbort` 뒤 기다리던 정지는 다음 tick이 마친다(객체 파괴), 중단 중 강제 정지(Warning 뒤 파괴), `base.` 호출, 하위 트리 보관·되살림(같은 객체·필드 유지·자기 instance `IsTaskExecuting`·정지가 한 번만 파괴 — AID96).

아직 없는 시험: 목록 확보 실패 주입(재귀 하위 트리는 `BtScriptObserve_NestedInstances`가 덮는다). 덧붙여 기존 결함 하나를 적어 둔다: `TryPushInstance`가 persistent memory를 할당한 뒤 실패하면, 다음 push가 0으로 채운 memory로 `RestoreSubtree`를 해 스크립트 노드가 객체 없이 Failed가 된다(Error 없음 — 6장 push 경로 몫, 이 단계 범위 밖).

### 14.13 AI7b 구현 세부(개정 69)

구현일 2026-12-23. decorator·service 기반과 노드를 더하고, AI7a task 노드의 수명·호출 코드를 셋이 함께 쓰게 뗐다.

**파일.** 스크립트 기반 `Public/Ai/BehaviorTree/Script/{BtScriptNode,BtScriptDecorator,BtScriptService}.h`, 에셋 노드 `Public/Ai/BehaviorTree/Decorators/BtDecoratorScriptNode.h`·`Services/BtServiceScriptNode.h`. 공통 몫 `Private/BehaviorTree/Script/`: `BtScriptBinding`(클래스·함수 ID 확인, 노드 객체 수명, 구현 판정과 호출), `BtScriptBase`(기반 서술 — 이름·타입·함수 이름 표), `BtScriptPick`, `BtScriptNodeMemory`, `BtScriptOwner.h`(스크립트가 부르는 함수가 자기 component와 실행 노드에 닿는 길). 실행 노드 `Private/BehaviorTree/Decorators/BtRuntimeScriptDecorator.h`·`BtScriptDecorators.cpp`, `Services/BtRuntimeScriptService.h`·`BtScriptServices.cpp`.

**결정.**

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| AID103 | 공통 기반 | `BtScriptNode`가 호출 상태와 `OwnerActor`·`OwnerController`를 갖는다(`BtScriptTask`의 두 함수는 이 기반으로 옮겨 함수 ID가 새것이다). 실행 노드의 공통 몫은 `BtScriptBinding` 값 하나이고, 함수 번호는 일반 버전 바로 뒤가 AI 버전이다 | 셋이 같은 수명·호출 규칙을 쓴다. AI7c 함수 모음도 여기에 둔다(StateTree `StateTreeScriptNodeBase`와 같은 꼴) |
| AID104 | 조건 Error 표지 | 객체의 호출 상태 `ReportedConditionError`(memory가 아니다) | 탐색 되돌림이 memory byte를 되살리면 같은 실패를 다시 남긴다 |
| AID105 | 조건 tick | tick마다 구현을 묻는다(memory 비트 없음). 조건 구현이 없으면 판정하지 않는다 | 결과가 UE와 같고, R2로 조건이 생기거나 없어지면 다음 tick부터 맞는다 |
| AID106 | 부모 활성 | `BtRuntimeService::NotifyParentActivation`은 virtual이고, 본문은 tick·탐색 알림 여부를 받는 protected 함수다 | 공유 노드의 표지로는 instance마다의 구현을 가를 수 없다(AID86) |
| AID111 | 탐색 콜백의 멈춤 | 탐색이 decorator와 service를 부르는 동안 `StopTree`·`Cleanup`·다시 시작을 미룬다(`SearchCallbackScope` — 4.9절). 탐색이 끝나면 바로, Tick 밖이면 다음 Tick에 한다 | UE는 그 자리에서 멈춰 탐색이 쓰던 instance가 사라진다. 스크립트가 게임 함수를 거쳐 멈출 수 있다 |

**설명 글.** decorator는 task처럼 `customDescription`이 있으면 그것이고 없으면 기본(클래스 이름)이다. service는 UE `UBTService::GetStaticDescription`(`"{이름}: {설명}"`)처럼 기본 뒤에 붙인다.

**로그 문구.** Error "Behavior tree script decorator {Node} condition failed ({Error})"(다음 성공까지 한 번). 나머지는 14.12절과 같다.

**알아 둘 것.** `missingReported`는 node memory에 있어 탐색 되돌림이 되살리면 같은 Error가 한 번 더 남을 수 있다. 빌릴 객체가 없을 때 쓰는 표지라 객체로 옮길 수 없다. 재귀 하위 트리에서 `IsDecoratorExecutionActive`, 조건 tick, blackboard 관찰 판정(AI7c)은 stack의 첫 instance를 본다(UE와 같다). 그래서 안쪽 decorator의 조건이 거짓이 되면 바깥쪽 가지를 떠날 수 있다.

**시험.** 시험 장면을 `Ai/Tests/BtScriptTestSupport.h`로 뗐다(기반 셋의 schema, 이름표로 만드는 manifest, `ScriptBtWorld`, R2 `Reapply`). `BtScriptDecoratorTests.cpp`(`BtScriptDecorator_` 8개): template 검사, Self로 떠나기와 통지, LowerPriority로 들어가기(Self만이면 못 들어감), 중단 모드 None·조건 구현 없음(반전이 연다), 조건 실패 Error 한 번과 성공 뒤 다시, AI 버전, 살아 있는 노드의 조건 재정의 추가·삭제(R2), 만들기 실패. `BehaviorTreeExecutionTests.cpp`의 `BehaviorTreeRun_SearchCallbackStopDeferred`가 AID111을 본다(조건·탐색 시작에서 `StopTree`·`Cleanup`). `BtScriptServiceTests.cpp`(`BtScriptService_` 5개): template·만들기 실패, 가지가 도는 동안의 통지와 tick 간격, `callTickOnSearchStart`, 구현 없는 service가 난수를 쓰지 않음, AI 버전. 아직 없는 시험: `ReceiveDeactivation` 앞 비동기 취소, `restartTimerOnEachActivation` 조합(기반 service 시험이 덮는다).

### 14.14 AI7c 구현 세부(개정 70)

구현일 2026-12-23. 규칙은 14.9절이고, 여기에는 자리와 순서만 적는다.

**파일.** 값 옮기기는 모듈 `Engine/Source/Runtime/PropertyBinding`(14.9절). key 타입 `Public/Ai/Blackboard/BlackboardScriptKey.h`, key 필드를 풀고 모으는 `Private/BehaviorTree/Script/BtScriptKeys`, 이름 함수 `Private/Blackboard/BlackboardComponentScript.cpp`, 노드 함수 `Private/BehaviorTree/Script/BtScriptNode.cpp`.

**만드는 순서.** `BtScriptBinding`의 `prepare`가 호출 상태를 채우고, `scriptValues`를 쓰고, key 필드를 푼다. 셋 모두 Awake 전이다. 객체마다 값이 따로라 `BtScriptBinding`은 묶음의 사본을 쥔 옮기기 전용 값이다.

**관찰.** `BtRuntimeScriptDecorator`가 `ReceiveObserverActivated` 뒤에 key를 모아 걸고 `ReceiveObserverDeactivated` 앞에 푼다. 그래서 그 두 통지 안에서 바꾼 key는 판정을 부르지 않는다. 통지는 노드 객체 handle을 잡고, 객체를 빌린 뒤에만 실행 노드의 멤버를 본다(객체가 template보다 먼저 사라진다). 객체가 없으면 관찰을 푼다. 관찰을 걸지 못하면 Error "Behavior tree ({Asset}) script decorator ({Node}) could not observe its blackboard keys: {Error}"다. key 필드를 풀지 못하면(읽기·쓰기 실패) Error "Behavior tree script node {Node} could not resolve the blackboard key {Member} ({Error})" 뒤 그 필드만 건너뛴다.

**시험.** `BtScriptValueTests.cpp`(`BtScriptValues_` 4개): 첫 호출이 값을 봄(기반 클래스 필드, 두 component, template의 사본), 맞지 않는 멤버 Error 뒤 계속, 되살린 하위 트리의 값 유지, decorator와 service. `BtScriptKeyTests.cpp`(`BtScriptKeys_` 6개): 이름 풀기, 노드별 값으로 준 key, blackboard 없는 트리, 노드 함수의 모든 종류, 쓰기 실패 Warning 한 번과 바꾼 이름, 이름 함수. `BtScriptObserveTests.cpp`(`BtScriptObserve_` 6개): Self·LowerPriority·None, tick 판정과의 조합과 `@edit` 아닌 필드, 노드가 스스로 바꾼 key, 제 자신을 하위 트리로 돌리는 두 instance(AID110).

### 14.15 EQS 스크립트 노드·smart link(AI7d)

설계일 2026-12-23. UE `UEnvQueryContext_BlueprintBase`·`UEnvQueryGenerator_BlueprintBase`(`AI/{Classes,Private}/EnvironmentQuery/{Contexts,Generators}/`)와 `ANavLinkProxy::ReceiveSmartLinkReached`를 Sparks에 연다. 객체를 만들고 부르는 기반은 BT 노드와 같다(S1 판정, S2 `World::CreateScriptObject`, 생성 호출 helper).

**스크립트 기반 클래스**(모듈 `Ai`, `Public/Ai/Eqs/Script/`). 공통 기반 `EnvQueryScriptObject`(`ScriptType, Abstract`인 `Object` 파생)가 호출 상태와 `Querier() → Object?`(UE `GetQuerier`)·`QuerierActor() → Actor?`를 갖는다. 둘은 질의가 부르는 동안에만 값이 있다.

| `EnvQueryScriptContext`의 재정의 함수 | UE | 결과 |
|---|---|---|
| `ProvideSingleActor(querier: Actor?) → Actor?` | 같음 | 비었으면 값 없음 |
| `ProvideSingleLocation(querier: Actor?) → Result<vec3>` | 같음(out 인자) | `Error.NotFound`면 값 없음. 다른 오류는 Error(다음 성공까지 한 번) 뒤 값 없음 |
| `ProvideActorsSet(querier: Actor?)` | 같음(out 배열) | 안에서 `AddActor(actor)`로 더한다. 빈 Actor는 버린다 |
| `ProvideLocationsSet(querier: Actor?)` | 같음(out 배열) | 안에서 `AddLocation(location)`으로 더한다. 무효 위치는 버린다 |

여럿을 재정의하면 표의 아래쪽이 이긴다(UE). 하나도 없으면 값이 없고 객체마다 한 번 Warning이다(UE는 조용하다). 질의 주인이 없으면 부르지 않는다(UE).

| `EnvQueryScriptGenerator`의 함수 | UE |
|---|---|
| 재정의 `DoItemGeneration()` | `DoItemGeneration(ContextLocations)`·`DoItemGenerationFromActors(ContextActors)` |
| 호출 `ContextLocations() → Array<vec3>`·`ContextActors() → Array<Actor>` | 위 두 함수의 인자. 부를 때 context를 준비한다 |
| 호출 `AddGeneratedVector(location)` | 같음. item 형식이 Actor면 Error 뒤 무시 |
| 호출 `AddGeneratedActor(actor)` | 같음. item 형식이 Point면 Error 뒤 Actor의 위치를 더한다 |

`DoItemGeneration`이 없으면 item이 없고 객체마다 한 번 Warning이다. 더하기 함수를 자기 호출 밖에서 부르면(비동기로 늦게 부른 것 포함) Warning 뒤 무시한다. 이 진단들은 객체·함수마다 한 번이다.

**context 고르기.** 노드의 context 필드(`Guid`)가 `EnvQueryScriptContext` 파생 Sparks 클래스의 id도 받는다(UE `TSubclassOf<UEnvQueryContext>` 하나로 고르는 것과 같다). template 만들기의 형식 검사(11.7절)는 이렇게 바뀐다:
- 등록된 struct면 지금 규칙 그대로다.
- 등록된 클래스면 `EnvQueryScriptContext` 파생이어야 하고 기반 자신은 안 된다. 어긋나면 Error 뒤 InvalidArgument다.
- 등록되지 않은 id는 통과한다. Sparks 클래스는 World의 script session이 묶을 때 등록되므로 template 때는 모를 수 있다(AID90). 끝내 없으면 질의가 값을 준비할 때 `can't use context … NotFound` Error다.

`EnvQueryManager::LocalContext`는 전역 표에 없는 id면 World 타입에서 클래스를 풀어 객체를 만들고, 다른 실행 context처럼 manager가 갖는다(형식마다 하나 — UE `PrepareLocalContext`). 만들지 못하면 갖지 않으므로 다음 질의가 다시 해 본다.

**생성기 노드** `EnvQueryGeneratorScript : EnvQueryGenerator`: `scriptClass`(`ClassRef<EnvQueryScriptGenerator>`), `scriptValues`(14.9절과 같은 노드별 값), `context`(기본 Querier), `generatedItemType`(`EnvQueryScriptItemType` — `Actor`(기본)·`Point`). template 규칙은 BT 노드와 같다(클래스 null·기반 자신 거부, 해석은 객체를 만들 때).
- 객체는 manager마다, template의 생성기마다 하나다(UE: manager가 template을 복제하고 질의들이 나눈다). 그래서 스크립트 필드는 질의 사이에 이어진다.
- 열쇠는 생성기 주소와 template의 `WeakPtr`다. template이 사라진 객체는 다음에 새 객체를 만들 때나 `ClearTemplateCache`에서 파괴한다.
- 만들지 못하면 Error `Query [{Query}] could not create script generator [{Node}] ({Error})` 뒤 item이 없다.

**객체 수명.** outer는 없다(manager는 `Object`가 아니다). GC 수명은 manager가 쥔 `RootRef`다. manager `Deinitialize`가 `DestroyScriptObject`로 끝낸다.

**smart link.** `NavLinkProxy`를 `ScriptExtensible`로 하고 다음을 연다.

| 함수·이벤트 | 종류 |
|---|---|
| `ReceiveSmartLinkReached(agent: Actor?, destination: vec3)` | 재정의. `onSmartLinkReached` 앞에 부른다(UE 순서). C++ 파생도 재정의할 수 있다 |
| `SmartLinkReached` | 이벤트(`onSmartLinkReached` — `ScriptAssignable`) |
| `ResumePathFollowing(agent: Actor?)`·`IsSmartLinkEnabled()`·`SetSmartLinkEnabled(enabled)`·`HasMovingAgents()` | 호출 |

**결정.**

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| AID113 | 스크립트 context의 id | 표지 struct와 같은 필드에 Sparks 클래스 id를 둔다 | 노드마다 필드를 둘로 나누지 않는다. UE도 클래스 하나로 고른다 |
| AID114 | 모르는 context id | template은 통과시키고 질의가 Error를 남긴다 | AID90과 같은 등록 순서 문제다. 대신 틀린 id가 template 때 드러나지 않는다 |
| AID115 | 여러 값 주고받기 | 배열 인자·결과 대신 더하기 함수와 `Context…()` 읽기 함수 | Sparks 재정의는 컨테이너 인자·결과를 받지 못한다(EI10d d-D4 (d)). 읽는 쪽이 필요한 것만 준비하므로 UE의 두 재정의가 하나로 준다 |
| AID116 | 위치 하나의 "없음" | `Result<vec3>`의 `NotFound` | UE는 out 인자의 무효 위치다. Sparks에 무효 위치 값을 보이지 않는다 |
| AID117 | 생성기 객체의 열쇠 | (template `WeakPtr`, 생성기 주소) | 실행 생성기는 불변이고 나눠 쓴다. manager가 template의 수명을 늘리지 않는다 |

**들이지 않는 것.** `GeneratorsActionDescription`(편집기 노드 설명 — Strata EQS 편집기 때), `bCreateNodeInstance` 대응(생성기에는 없다), `UEnvQueryInstanceBlueprintWrapper`·`RunEQSQuery`(스크립트가 질의를 돌리는 길 — 따로 연다).

**UE와 다른 점.** fault가 되풀이되어 격리된 스크립트 객체는 다시 부르지 않는다. EQS 객체는 질의들이 오래 나눠 쓰므로, 격리된 context는 World가 끝날 때까지, 생성기는 template이 바뀌거나 `ClearTemplateCache`를 부를 때까지 값이 없다(Warning 한 번). UE는 오류가 나도 다음 질의 때 다시 부른다.

**시험.** `Ai/Tests/EqsScriptTests.cpp`(`EqsScript_`): 재정의 넷의 값과 우선순위, 값 없음·무효 값, 재정의 없음 Warning, 등록 안 된 id·기반 자신·다른 클래스의 거부, 같은 context 객체를 질의들이 나눔, 생성기의 두 읽기 함수와 두 더하기 함수, 형식이 어긋난 더하기, 호출 밖 더하기, 노드별 값, 질의 사이의 필드 유지와 template 교체 뒤 새 객체, World 정리. smart link: 스크립트 재정의가 이벤트보다 먼저 불리고 `ResumePathFollowing`이 이동을 잇는다.

### 14.16 AI7d 구현 세부(개정 71)

구현일 2026-12-23. 규칙은 14.15절이고, 여기에는 자리와 순서만 적는다.

**파일.** 스크립트 기반 `Public/Ai/Eqs/Script/`(`EnvQueryScriptObject`·`EnvQueryScriptContext`·`EnvQueryScriptGenerator`, 호출 상태 `EnvQueryScriptCall`·`EnvQueryScriptCallState`), 에셋 노드 `Public/Ai/Eqs/Generators/EnvQueryGeneratorScript.h`, 실행 `Private/Eqs/Script/`. BT 노드와 함께 쓰는 재정의 함수 찾기는 ObjectRuntime의 `<Object/ScriptOverridable.h>`, 노드별 값 쓰기는 `Private/ScriptNodeValues.h`로 뗐다.

**객체.** `EnvQueryScriptInstance`가 객체 하나를 `RootRef`로 쥔다. 만들 때 `prepare`가 노드별 값을 쓰고(Awake 전), 없어질 때 호출 상태를 비운 뒤 `DestroyScriptObject`로 끝낸다. 부를 때는 객체의 호출 상태에 질의·context·담을 배열을 채우고, 끝나면 앞의 상태로 되돌린다. 그래서 생성기가 같은 질의의 context를 준비하는 겹친 호출에도 맞다.

**순서.** manager `Deinitialize`는 질의를 먼저 비우고, 생성기 객체와 template 캐시, context 객체 순서로 없앤다. World의 script session은 EndPlay 때 먼저 끝나며 그때 모든 스크립트 객체의 끝 hook을 부른다. 그래서 여기서는 객체의 파괴만 남는다(시작하지 않은 World는 반대 순서이고, 둘 다 맞다). 객체를 없앨 때는 목록에서 뺀 뒤에 없앤다. 끝내기가 스크립트를 불러 목록이 바뀔 수 있어서다.

**시험.** `EqsScriptTests.cpp`(`EqsScript_` 6개). 질의 에셋은 Sparks 클래스를 모르는 다른 Registry에 두어 AID114의 "등록되지 않은 id" 길을 늘 지난다. 스크립트 시험 World(`BtScriptTestSupport.h`)는 schema 묶음과 더할 subsystem을 받는다.
