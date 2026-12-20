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
| AI7b | decorator·service(14.7·14.8절) | AI7a |
| AI7c | 노드별 값(`PropertyBag`)·blackboard key selector 필드 해석·decorator 관찰 key, BT 함수 모음(UE `UBTFunctionLibrary`)(14.9절) | AI7b |
| AI7d | 같은 기반을 쓰는 나머지 스크립트 진입: EQS `EnvQueryGenerator_BlueprintBase`·`EnvQueryContext_BlueprintBase`(11장 "기다리는 것"), smart link `ReceiveSmartLinkReached`(10장). 설계는 착수 때 이 장에 더한다 | AI7c |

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

모듈 `Ai`, `Public/Ai/BehaviorTree/Script/`. 셋 모두 `ROCKS_CLASS(ScriptType, ScriptExtensible, Abstract)`인 `Object` 파생이다(transient World 객체 — 저장·복제하지 않음). 재정의 가능 함수는 `ROCKS_FUNCTION(ScriptOverridable)` 가상 함수이고 C++ 본문은 "빈 본문 표지"(14.5절)만 세운다. 매개변수는 함수 리플렉션 규칙대로 포인터 대신 `WeakObjectRef<T>`이고(null 가능), 기본 인자를 두지 않는다(FunctionReflection — 포인터·기본 인자 거부).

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

**`BtScriptDecorator`**(UE `UBTDecorator_BlueprintBase`): 재정의 가능 `PerformConditionCheck(owner) → Result<bool>`·`PerformConditionCheckAi(controller, pawn) → Result<bool>`, `ReceiveExecutionStart(owner)`·`…Ai`, `ReceiveExecutionFinish(owner, BtNodeResult result)`·`…Ai`, `ReceiveObserverActivated(owner)`·`…Ai`, `ReceiveObserverDeactivated(owner)`·`…Ai`, `ReceiveTick(owner, dt)`·`…Ai`. 호출 가능 `IsDecoratorExecutionActive()`(UE `IsExecutingBranch`)·`IsDecoratorObserverActive()`(UE `IsAuxNodeActive`), `OwnerActor()`·`OwnerController()`.

**`BtScriptService`**(UE `UBTService_BlueprintBase`): 재정의 가능 `ReceiveTick`·`ReceiveSearchStart`·`ReceiveActivation`·`ReceiveDeactivation`과 각 `…Ai`. 호출 가능 `IsServiceActive()`, `OwnerActor()`·`OwnerController()`.

**호출 상태(객체 native 칸 — UE도 노드 객체에 둔다):** 소유 `BehaviorTreeComponent` handle, 실행 노드 포인터, 트리 instance id(`BtInstanceId` — `knownInstances` id. 부를 때 stack 번호로 찾는다, push마다 memory 블록이 바뀌고 탐색 되돌림이 블록을 복사하므로 memory 주소는 쥐지 않는다), `storeFinishResult`·`isAborting`·`currentCallResult`, 빈 본문 표지. 호출 가능 함수는 component를 handle로 Resolve해 부른다(파괴 대기면 Warning 뒤 무시).

### 14.4 에셋 노드·실행 노드·노드 instance 수명

**에셋 노드**(BehaviorTree 에셋의 하위 객체 — 3장 꼴): `BtTaskScriptNode : BtTaskNode`, `BtDecoratorScriptNode : BtDecorator`, `BtServiceScriptNode : BtService`.
- 공통 필드: `scriptClass`(`ClassRef<BtScriptTask>` 등 — Sparks `Class<T>`), `customDescription`(String — UE `CustomDescription`. UE처럼 편집기 데이터다: `#if ROCKS_WITH_EDITOR_DATA` 안 EditorOnly 필드이고, 쿠킹 실행 노드의 설명은 기본값이다 — 개정 66. 편집기 표시는 Strata 때).
- task: `tickInterval`(float, 기본 −1 — UE `FIntervalCountdown` 기본 `Interval = -1`, 0 이하면 매 tick, `BTTask_BlueprintBase.h:55`·`AITypes.h:600`). decorator: `checkConditionOnlyBlackboardChanges`(UE `bCheckConditionOnlyBlackBoardChanges`, 기본 거짓), 중단 모드·반전은 기반 decorator 필드. service: 간격·`callTickOnSearchStart`·`restartTimerOnEachActivation`은 기반 service 필드.

**template 만들기(`CreateRuntimeNode`):**
- `scriptClass`가 null이면 InvalidArgument "Behavior tree script node {Node} has no script class". 기반 자신(`BtScriptTask` 등)이면 InvalidArgument "… must use a Sparks class derived from {Base}"(UE 기반은 Abstract·이벤트는 BlueprintImplementableEvent — C++ 재정의가 없다).
- 클래스는 persistent TypeId만 쥔다(lease 없음). template은 World 밖에서 만들어 공유하고(AID79), Sparks 클래스는 World의 script session이 묶을 때 등록되므로 그 순서를 가정하지 않는다. 해석은 instance 만들기 때다(AID90).
- 함수 ID: C++ 기반 클래스(늘 등록)에서 `context.Types().FindFunctionByName(TypeIdOf<BtScriptTask>(), "ReceiveExecute")`(`BtBuildContext`의 TypeRegistry 멤버 — 대소문자 무시·interface까지 찾으므로) 결과가 `ScriptOverridable`이고 그 기반에 선언된 함수인지 확인한다. 아니면 InvalidArgument "Behavior tree script node {Node} cannot find the overridable function {Function} on {Base}". ID 표는 실행 노드가 쥔다.

**실행 노드**(`BtRuntimeScriptTask` 등 — 공유, 3.2절):
- 알림 표지는 공유 노드 생성자가 정하므로 instance마다 다를 수 없다. 그래서 스크립트 실행 노드는 알림 표지(task tick·task finished, 보조 노드 relevant·cease·tick, service search)를 모두 켜고, 처리기가 호출 때의 구현 판정(14.5절)과 memory 비트로 거른다(AID86). UE와 다른 점: tick을 구현하지 않은 스크립트 노드도 component tick을 깨운다(성능 차이 — 14.10절).
- node memory(task): `{ObjectHandle instance; float tickTimeLeft; bool missingReported}` — `missingReported`는 있어야 할 객체를 빌리지 못한 Error를 남겼는지다(memory마다 한 번 — 14.12절). 경고 표지(NotReady·AI 전용)와 호출 상태는 객체에 있다(14.3절·AID93). decorator 표지(조건 tick 활성·조건 Error 기록함)는 AI7b가 그 memory에 둔다.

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

- `CalculateRawConditionValue`(`:244–263`): 조건 구현이 있으면 AI·일반 순서로 부른다. `Result` 실패는 Error "Behavior tree script decorator {Node} condition failed ({Error})" 뒤 거짓이다(AID83). 관찰 tick이 매 프레임 부르므로 Error는 instance마다 다음 성공까지 한 번만 남긴다(memory 표지). 구현이 없으면 거짓이다(UE `CurrentCallResult = false` — 조건 없는 decorator는 통지용이고 반전으로 참을 만든다).
- 통지(`:21–28`·`:59–63`): 실행 시작·끝(`OnNodeActivation`·`OnNodeDeactivation`), 관찰 활성·비활성(`OnBecomeRelevant`·`OnCeaseRelevant`), tick은 구현 판정으로 거른다. 관찰 활성·비활성 처리(조건 tick 켜기·blackboard 관찰 등록)는 늘 한다(UE: 조건 구현이 있거나 `bIsObservingBB`면 늘 켠다).
- `isObservingBlackboard`(UE `bIsObservingBB` — `:44`): 클래스에 blackboard key selector 필드가 있는지다(AI7c — 그 전에는 거짓). 관찰 key 이름은 중단 모드가 None이 아닐 때만 모은다(UE `PostLoad` `:70–76`).
- 조건 tick(`:105–110`·`:143–147`·`:186–222`): "조건 tick 필요" = 조건 구현이 있고 (`isObservingBlackboard`가 거짓이거나 `checkConditionOnlyBlackboardChanges`가 거짓)(UE `GetNeedsTickForConditionChecking` — 헤더 `:224`). 관찰 활성 때 필요하면 memory의 조건 tick 비트를 켜고, 관찰 비활성 때 끈다. tick마다(tick 재정의를 부른 뒤) 비트가 켜졌으면 중단 종류를 다시 판정해 요청한다(UE `EvaluateAbortType`·`RequestAbort`): 중단 모드 None이면 할 일 없음, 실행 중인 가지(`IsExecutingBranch`)이고 모드가 Self·Both이며 조건이 반전값과 같으면 `RequestBranchDeactivation`, 실행 중이 아닌 가지이고 모드가 LowerPriority·Both이며 조건이 반전값과 다르면 `RequestBranchActivation`. 조건이 그대로여도 tick마다 판정한다(UE 그대로).

### 14.8 service 실행(AI7b — UE `BTService_BlueprintBase.cpp`)

- `OnBecomeRelevant`·`OnCeaseRelevant` → `ReceiveActivation(Ai)`·`ReceiveDeactivation(Ai)`(비활성은 대기 중 비동기 취소 뒤 — UE `:72`), `OnSearchStart` → `ReceiveSearchStart(Ai)`, `TickNode` → `ReceiveTick(Ai)`(간격은 기반 service).
- 부모 활성(`NotifyParentActivation` — `BTService.cpp:36–64`): UE는 template의 `bNotifyTick`·`bNotifyOnSearch`가 모두 거짓이면(BP는 구현 비트로 정한다 — `BTService_BlueprintBase.cpp:19–22`) 간격 재설정·검색 시작·`callTickOnSearchStart` tick을 통째로 건너뛴다. Rocks 공유 노드는 표지를 켜 두므로, 처리기가 "tick도 검색 시작도 구현 없음"이면 같은 효과를 건너뛴다.

### 14.9 노드별 값·blackboard key·함수 모음(AI7c)

- 에셋 노드 `scriptValues`(`PropertyBag` — SR0 Core): Sparks 클래스 필드 이름 → 값. instance 만들기 때 클래스 스키마와 대조하고(없는 필드·형식 다름은 Error 뒤 그 값만 건너뛴다 — template 때는 클래스가 없을 수 있다) S2 `prepare`(Awake 전)에서 쓴다(UE는 복제본이 이미 값을 가진다).
- `BlackboardKeySelector` 형식 필드는 tree의 blackboard로 해석하고(UE `ResolveBlackboardSelectors`), decorator는 중단 모드가 None이 아니면 그 key를 관찰 key로 둔다(14.7절).
- 함수 모음(UE `UBTFunctionLibrary` — `BTFunctionLibrary.h:35–117`): `GetOwnerComponent`·`GetOwnersBlackboard`, key selector로 blackboard 값 읽기·쓰기·지우기(`Get/SetBlackboardValueAs*`·`ClearBlackboardValue*`), `StartUsingExternalEvent`·`StopUsingExternalEvent`. 세 기반의 `ScriptCallable` 함수로 둔다.
- 세부(PropertyBag 형식 대조·경로 쓰기·key selector 해석 순서·함수 목록)는 AI7c 착수 때 이 절을 채운다.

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

UE와 다른 점(정리): (1) tick을 구현하지 않은 스크립트 노드도 component tick을 깨운다(AID86 — 비용만 다르고 결과는 같다). (2) 노드 instance는 Destroy 정리 때 파괴한다(AID87). (3) 재정의 추가·삭제(R2)가 살아 있는 노드에 다음 호출부터 반영된다(UE BP 재컴파일은 instance를 다시 만든다). (4) 실수 진단 Warning(AID84·AID92·호출 실패).

### 14.11 시험

`Ai/Tests/BtScriptNodeTests.cpp`(`BtScript_` 접두). Sparks 모듈을 컴파일해 World에 붙이는 ScriptRuntime 시험 장면(EI10d `ScriptOverrideTests`의 장면 도우미)을 쓴다.
- 기반(S1–S3은 Sparks 세션 시험이 덮고, 여기서는 쓰는 쪽): 수명 hook 없이 만든 객체가 없음(Awake 뒤 재정의가 돈다), Tick hook 클래스 거부, 파괴가 비동기를 취소함.
- template: 클래스 null·기반 자신 거부, 함수 찾기(ScriptOverridable·기반 선언 확인), 등록 전 클래스로 template 만들기(성공 — 해석은 instance 때).
- 수명: 만들기·component 목록·보관/되살림 같은 객체와 필드 값 유지·보관 중 GC 생존·되살림 뒤 문맥 다시 채움·파괴, 재귀 하위 트리(같은 트리가 stack에 둘 — 객체가 각각이고 `IsTaskExecuting`·`IsServiceActive`가 자기 instance), 목록 확보 실패 주입, 만들기 실패 Error·Failed, script session 없는 World, `Receive*` 안 `StopLogic`이 호출 중 객체를 파괴하지 않음, 강제 정지가 latent 중단 중일 때.
- 호출 규칙: 살아 있는 instance의 R2 재정의 추가(다음 호출부터 실행)·삭제(멈추지 않고 구현 없음 결과), 격리 뒤 호출(helper `called` 거짓 → 구현 없음·Warning 한 번), `base.` 호출이 결과를 바꾸지 않음, AI 버전만 + 비 AiController(Warning 한 번·InProgress).
- task: 실행 구현만·tick만·둘 다 없음(Failed)·AI 우선, 동기 `FinishExecute`(결과 칸)·나중 `FinishExecute`(latent), `ReceiveAbort` 안 동기 `FinishExecute` → Succeeded, `ReceiveExecute` 안 동기 `FinishAbort` → Aborted, 실행 중 아님 Warning, 중단(구현 있음 InProgress → `FinishAbort`, 없음 Aborted), 중단 뒤 늦은 비동기 `FinishExecute`가 다음 실행을 끝내지 않음, tick 간격(기본 −1 매 tick, 첫 tick dt = interval + dt, 간격 dt 식), 메시지 끝내기(`AiRequestId::Invalid()` 포함)·등록 실패 Error.
- decorator(AI7b): 조건 참·거짓·Error case(Error 한 번·성공 뒤 다시)·구현 없음 거짓(반전이면 참), 관찰 tick 매 tick 판정과 Self·LowerPriority 중단, 중단 모드 None + key selector 있음(AI7c 뒤), 활성·실행 통지 순서.
- service(AI7b): 활성·검색 시작·tick·비활성(비동기 취소), tick·검색 시작 모두 없음이면 부모 활성 효과를 건너뜀, `callTickOnSearchStart`·`restartTimerOnEachActivation`과 구현 조합.
- AI7c: 노드별 값(Awake 전에 보임)·형식 다름 Error, key selector 해석과 관찰 key 변경 시 다시 확인, 함수 모음.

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

**미룬 시험.** 14.11절 "중단 뒤 늦은 비동기 `FinishExecute`가 다음 실행을 끝내지 않음"과 "파괴가 비동기를 취소함"은 재정의 본문(동기 진입)에서 비동기 실행을 시작하는 Sparks 형태가 있어야 시험할 수 있다. 지금 언어에는 그 길이 없다(async 호출은 `await`로만 — Unawaited 오류, `override fn`은 CallSync라 동기, 일반 Object 파생엔 handler가 없다). Sparks가 형태를 정했다(ScriptRuntime 50장 37절, Sparks 설계 중 — `Launch(Later())`, 인자는 `this`의 void async 메서드 호출 하나, 그 session의 가장 바깥 진입이 끝날 때 같은 frame에 시작, 시작 instance가 `this`라 `CancelPendingCalls(object)`·Disable·파괴가 시작 전 요청까지 끊는다, bytecode 형식 24). 구현 push 뒤 두 시험을 더한다. 그때까지 latent 실행은 tick 재정의에서 `FinishExecute`를 부르는 형태이고, 취소 호출 자리(대기 실행이 없으면 할 일 없음)는 리뷰로 본다.

**리뷰 반영(개정 66).** 시험을 처음 돌리기 전 읽기 리뷰에서 나온 것을 고쳤다.

| ID | 항목 | 결정 | 근거 |
|---|---|---|---|
| AID98 | 구현 없음 판정 | 가상 호출 + 빈 본문 표지 대신 생성 호출 helper `RocksScriptCall_F`의 `called`·`reason`(14.5절) | 스크립트가 `base.F(...)`를 부르면 C++ 본문이 돌아 "대리가 C++로 돌아옴"과 구분되지 않았다 — `FinishExecute(true)`를 적어도 Failed와 잘못된 Warning이 됐다 |
| AID99 | 객체 접근 | 처리기는 `World::With<BtScriptTask>`로 호출 동안 Borrow를 쥔다(raw pointer를 Borrow 밖으로 내지 않는다) | Borrow 계약(ObjectRefs.h — 종료 뒤 포인터 사용 금지) |
| AID100 | UE와 다른 것 줄이기 | `IsTaskAborting` = `bIsAborting`, tick `Reset`은 호출 뒤, `SetFinishOnMessageWithId`의 id는 int32·메시지 이름은 `StringView`(Sparks `string` — 메타 RMC2601: Name은 노출할 수 없다), `customDescription`은 EditorOnly(14.3절·14.4절·14.6절) | UE 그대로 |

시험(`BtScript_` 11개): 트리는 [스크립트 task, Next] 꼴이고 Next는 늘 실행 중으로 남아 트리 완료(SingleRun의 `StopTree` — 객체 파괴)와 판정 frame을 떼어 놓는다. TreeEnv는 World보다 먼저 선언한다(World 정리가 template 묶음의 시험 노드를 지우며 TreeEnv 기록을 쓴다). World마다 `WorldDesc::context` 뒤 칸을 늘린다(살아 있는 World끼리 겹치지 않는다). 메시지 이름을 intern하므로 World에 `NamePool`을 준다(`WorldDesc::objects.names` — 없으면 `SetFinishOnMessage`가 NotReady Error). 메시지 이름을 intern하므로 World에 `NamePool`을 준다(`WorldDesc::objects.names` — 없으면 `SetFinishOnMessage`가 NotReady Error). 더한 시험: 실행 안 `FinishAbort`(Aborted — UE `RequestExecution(LastResult)`가 Aborted·InProgress를 걸러 다음 실행을 요청하지 않으므로 Looped여도 다시 시작하지 않고 Next도 돌지 않으며 트리가 멈춘 채 객체가 남는다), `ReceiveAbort` 안 `IsTaskAborting` 참, AI 버전 tick·중단, tick 지난 시간 값(첫 tick `interval + dt`, 이후 3 frame), 메시지 끝내기(요청 id 거름·아무 요청), latent 중단의 `FinishAbort` 뒤 기다리던 정지는 다음 tick이 마친다(객체 파괴), 중단 중 강제 정지(Warning 뒤 파괴), `base.` 호출, 하위 트리 보관·되살림(같은 객체·필드 유지·자기 instance `IsTaskExecuting`·정지가 한 번만 파괴 — AID96).

아직 없는 시험: 재귀 하위 트리(같은 template이 stack에 둘), `Receive*` 안 `StopLogic`, R2 재정의 추가·삭제, 목록 확보 실패 주입, 비동기 취소(위 "미룬 시험"). 덧붙여 기존 결함 하나를 적어 둔다: `TryPushInstance`가 persistent memory를 할당한 뒤 실패하면, 다음 push가 0으로 채운 memory로 `RestoreSubtree`를 해 스크립트 노드가 객체 없이 Failed가 된다(Error 없음 — 6장 push 경로 몫, 이 단계 범위 밖).
