# AI 런타임 — 7. gameplay task와 AI task(AI3)

[목차](README.ko.md)

## 7. gameplay task와 AI task(AI3)

UE 원본:
- `GT/Public/GameplayTaskTypes.h`(`FGameplayTasks::DefaultPriority`·`ScriptedPriority`), `GT/Classes/GameplayTaskResource.h`·`GT/Private/GameplayTaskResource.cpp`(`FGameplayResourceSet`·자원 id), `GT/Classes/GameplayTaskOwnerInterface.h`·`GT/Private/GameplayTaskOwnerInterface.cpp`.
- `GT/Classes/GameplayTask.h`·`GT/Private/GameplayTask.cpp`(상태·`InitTask`·`ReadyForActivation`·`EndTask`·`TaskOwnerEnded`·`OnDestroy`·`PerformActivation`·`Pause`·`Resume`·`ActivateInTaskQueue`·`PauseInTaskQueue`).
- `GT/Classes/GameplayTasksComponent.h`·`GT/Private/GameplayTasksComponent.cpp`(`FEventLock`·`OnGameplayTaskActivated`·`OnGameplayTaskDeactivated`·`TickComponent`·`AddTaskReadyForActivation`·`ProcessTaskEvents`·`AddTaskToPriorityQueue`·`UpdateTaskActivations`·`SetCurrentlyClaimedResources`·`RunGameplayTask`), `GT/Classes/Tasks/GameplayTask_ClaimResource.h`·`.cpp`.
- `AI/Classes/Tasks/AITask.h`·`AI/Private/Tasks/AITask.cpp`, `AI/Classes/Tasks/AITask_MoveTo.h`·`AI/Private/Tasks/AITask_MoveTo.cpp`, `AI/Classes/AIResources.h`.
- `AI/Private/AIController.cpp`(`OnPossess`·`OnUnPossess`의 task 몫, `ClaimTaskResource`·`UnclaimTaskResource`, `OnGameplayTaskResourcesClaimed`), `AI/Private/Navigation/PathFollowingComponent.cpp`(`LockResource`·`ClearResourceLock`·`ForceUnlockResource`), `AI/Private/AISystem.cpp`(이동 기본값).

### 7.1 범위와 나눔

AI3은 둘로 나눈다(AID31).

| 단계 | 내용 | 절 |
|---|---|---|
| AI3a | `GameplayTasks` 모듈(형식·자원 집합·owner interface·`GameplayTask`·`GameplayTasksComponent`·`GameplayTaskClaimResource`), Gameplay 연결(AI 자원 id·`AiTaskPriority`, AiController owner·Possess 때 task component·주장 자원 → brain 잠금·`ClaimTaskResource`, 경로 추종 자원 잠금) | 7.2–7.6 |
| AI3b | Ai `AiTask`·`AiTaskMoveTo`·`AiOptionFlag` | 7.7–7.8 |

- **들이지 않는 것**: 복제 task(UE `SimulatedTasks`·`bSimulatedTask` — 네트워크 단계, 전용 서버와 함께), task가 owner인 task(UE `ChildTask` — owner는 World 객체다, AID33. 부모와 함께 끝나는 자식은 `AddChildTask`로 맡는다. CR45의 [능력 task](../Abilities/07-TasksTargeting.ko.md) 7.1절), `GameplayTask_WaitDelay`·`SpawnActor`·`TimeLimitedExecution`(Blueprint·능력용 — CR45), `HasActiveTasks(UClass)`(task가 리플렉션 클래스가 아니다 — 쓰는 곳이 생길 때), `AITask_LockLogic`(UE 본체가 빈 클래스라 잠그지 않는다 — `AiTask::RequestAiLogicLocking`이 같은 일을 한다), 시각 로그·debugger 설명(AI9).
- **AI4로 넘기는 것**: behavior tree가 task owner가 되는 몫(UE `UBTTaskNode`의 owner interface — Rocks는 `BehaviorTreeComponent`가 owner이고 task id로 노드에 보낸다, 7.4절 task id), AI 설정 값의 Config 경로(UE `[/Script/AIModule.AISystem]` — `BtTaskMoveTo`와 함께, 7.8절).

### 7.2 모듈과 형식(AI3a)

- **모듈 `GameplayTasks`**: `Engine/Source/Runtime/GameplayTasks/`, public 의존 `ObjectRuntime`·`World`, 로그 범주 `LogGameplayTasks`, 생성 헤더 `<GameplayTasks/**/*.generated.h>`, 등록 `RegisterGameplayTasksTypes`(Ai와 같은 모양). **Gameplay가 public으로 의존한다**(AID35). `Ai`는 Gameplay를 거쳐 본다.
- **`GameplayTaskPriority`**(UE `FGameplayTasks`): 상수 `Default = 127`, `Scripted = 192`. 우선순위는 `uint8`이고 클수록 앞이다.
- **`GameplayTaskState`**(UE `EGameplayTaskState`, 일반 `enum class : uint8`): `Uninitialized`·`AwaitingActivation`·`Paused`·`Active`·`Finished`. `GameplayTaskStateName(state) → StringView`(로그).
- **`TaskResourceOverlapPolicy`**(UE `ETaskResourceOverlapPolicy`): `StartOnTop`(기본)·`StartAtEnd`·`RequestCancelAndStartOnTop`·`RequestCancelAndStartAtEnd`.
- **`GameplayTaskRunResult`**(UE `EGameplayTaskRunResult`): `Error`·`Failed`·`SuccessPaused`·`SuccessActive`·`SuccessFinished`.
- **자원 id `GameplayTaskResourceId`**(UE `UGameplayTaskResource` 클래스의 자동·수동 id — AID34): `uint8` 값 하나를 담은 struct. `MaxResources = 16`. 선언한 모듈이 이름 있는 상수로 둔다. 엔진 예약은 0–7, 게임은 8–15다. 엔진 표(이 장이 정본):

  | id | 상수 | 모듈 | UE |
  |---|---|---|---|
  | 0 | `AiResourceMovement` | Gameplay(`Gameplay/Ai/AiResources.h`) | `UAIResource_Movement` |
  | 1 | `AiResourceLogic` | Gameplay(같은 곳) | `UAIResource_Logic` |

- **`GameplayResourceSet`**(UE `FGameplayResourceSet`, ROCKS_STRUCT — 주장 변경 Event 인자라서): `ROCKS_PROPERTY() uint16 flags`. `AddId`·`RemoveId`·`HasId`·`AddSet`·`RemoveSet`·`Clear`·`Overlap`·`Union`·`Difference`·`HasAllIds`·`HasAnyId`·`IsEmpty`·`==`. 범위 밖 id(16 이상)는 계약 위반 Error `Gameplay task resource id {Id} is out of range (max {Max})` 뒤 무시한다. `DescribeTo(String&)`는 켜진 id를 `0,1`처럼 쉼표로 잇고 비면 `-`다(UE 비 debug 빌드는 bit 문자열 — 이름 표가 없어 id 숫자로 한다).

### 7.3 owner interface(AI3a)

`IGameplayTaskOwner`(UE `IGameplayTaskOwnerInterface`, `ROCKS_INTERFACE(NativeOnly)` — AID33). World 객체(Actor·Component)가 구현한다. task는 owner를 `ObjectHandle`로 쥐고 부를 때 `Resolve<Object>` → `ObjectCast<IGameplayTaskOwner>`로 찾는다(UE `TWeakInterfacePtr`). 함수(UE 이름 대응):

| 함수 | UE | 기본 |
|---|---|---|
| `GameplayTasksComponentFor(const GameplayTask&) const → ObjectHandle` | `GetGameplayTasksComponent` | 순수 가상 |
| `GameplayTaskOwnerActor(const GameplayTask*) const → ObjectHandle` | `GetGameplayTaskOwner` | 순수 가상 |
| `GameplayTaskAvatarActor(const GameplayTask*) const → ObjectHandle` | `GetGameplayTaskAvatar` | owner Actor |
| `GameplayTaskDefaultPriority() const → uint8` | `GetGameplayTaskDefaultPriority` | `Default`(127) |
| `OnGameplayTaskInitialized(GameplayTask&)`·`OnGameplayTaskActivated`·`OnGameplayTaskDeactivated` | 같은 이름 | 빈 본문 |

- owner hook은 task component가 빌린 동안 owner를 다시 빌려 부른다(Borrow는 겹쳐도 된다). owner가 사라졌으면 부르지 않는다(UE weak 포인터가 비면 부르지 않는 것과 같다).
- `GameplayTask::ConvertToTaskOwner(World&, ObjectHandle object) → ObjectHandle`(UE): 객체가 interface를 구현하면 그 객체, Actor면 그 `GameplayTasksComponent`, 아니면 null.

### 7.4 `GameplayTask`(AI3a)

C++ 객체이고 `SharedPtr<GameplayTask>`로 산다(AID32 — `EnableSharedFromThis`). 리플렉션 클래스가 아니다. component의 목록(우선순위 대기열·알려진 task·Tick task)과 만든 쪽이 `SharedPtr`를 쥐고, 마지막이 놓으면 소멸한다(UE GC).

- **만들기**: `template <class T, class... Args> static Result<SharedPtr<T>> GameplayTask::Create(Allocator&, Args&&...)`. 상태는 `Uninitialized`다. 할당 실패는 그 오류다.
- **설정(파생 생성자·InitTask 전)**: `SetTickingTask`·`SetPausable`(UE `bIsPausable` — 표지로만 둔다, UE도 대기열이 보지 않는다)·`SetCaresAboutPriority`·`SetClaimRequiredResources`(기본 참)·`SetResourceOverlapPolicy`, `AddRequiredResource(id)`·`AddClaimedResource(id)`·`AddRequiredResourceSet`·`AddClaimedResourceSet`, `SetInstanceName(Name)`.
- **`InitTask(World&, ObjectHandle owner, uint8 priority) → Result<void>`**(UE `InitTask`): owner가 interface를 구현하지 않으면 InvalidArgument(그대로). 차례(UE): 우선순위·owner·`AwaitingActivation` → `claimRequiredResources`면 주장에 필요 자원을 더함 → owner `OnGameplayTaskInitialized` → owner `GameplayTasksComponentFor`로 component handle → `ownedByTasksComponent = (owner == component)` → component에 알림(component의 `OnGameplayTaskInitialized` — 기본 빈 본문). 여기서 task id(`GameplayTaskId`, component마다 1부터 올리는 `uint32` — 0은 없음)를 받는다(component가 없으면 0). World 포인터를 기억한다(7.5절 수명 규칙).
- **`ReadyForActivation()`**(UE): component가 없거나 사라졌으면 `EndTask`. 우선순위·자원 관리가 필요 없으면(`RequiresPriorityOrResourceManagement` 거짓 — UE: `caresAboutPriority`·필요·주장 자원이 모두 없음) 바로 `PerformActivation`, 아니면 component `AddTaskReadyForActivation`.
- **끝내기**: `EndTask()`(Finished가 아니면 `OnDestroy(false)`), `TaskOwnerEnded()`(Finished가 아니면 `ownerFinished = true` 뒤 `OnDestroy(true)`), `ExternalConfirm(bool endTask)`(참이면 `EndTask`), `ExternalCancel()`(`EndTask`). 각각 Info 로그 `{Task} {Call} called, current State: {State}`(UE VLOG 문구).
- **hook(파생 재정의, protected virtual)**: `Activate()`(기본 Info만), `TickTask(float deltaSeconds)`(기본 빈), `OnDestroy(bool ownerFinished)` — 기반 본문: 이미 Finished면 계약 위반 Error 뒤 반환, 아니면 `Finished` → component `OnGameplayTaskDeactivated`. 재정의는 기반을 먼저 부른다(UE와 같다). `Pause()`(기반: `Paused` → component 비활성 알림), `Resume()`(기반: `Active` → component 활성 알림, component가 없으면 Error `{Task} Resume called while TasksComponent is no longer valid`).
- **component가 부르는 것(friend)**: `PerformActivation()`(이미 Active면 Warning 뒤 반환 → `Active` → `Activate` → Finished가 아니면 component 활성 알림), `ActivateInTaskQueue()`(UE 표: Uninitialized Error, AwaitingActivation·Finished → `PerformActivation`, Paused → `Resume`, Active 그대로), `PauseInTaskQueue()`(Active → `Pause`, Finished는 Warning, 나머지 그대로).
- **조회**: `State`·`IsActive`·`IsPaused`·`IsFinished`·`Priority`·`InstanceName`·`Id`·`IsTickingTask`·`IsPausable`·`RequiredResources`·`ClaimedResources`·`ResourceOverlapPolicy`·`RequiresPriorityOrResourceManagement`·`Owner()`·`TasksComponent()`·`IsOwnedByTasksComponent`·`HasOwnerFinished`, `OwnerActor()`·`AvatarActor()`(UE: owner가 있으면 owner hook, 없으면 component의 것), `GetWorld()`(World가 붙은 동안만 — 아니면 Fatal, `HasWorld`로 확인), `virtual DebugName() const → StringView`(UE `GetName` — 기본 `GameplayTask`), `DescribeTo(String&)`(UE `GenerateDebugDescription`: 관리가 필요하면 `{Name}:{Instance 또는 -} Pri:{P} Owner:{Owner} Res:{Required}`, 아니면 이름).

### 7.5 `GameplayTasksComponent`(AI3a)

ROCKS_CLASS(WorldOnly), `Component` + `IGameplayTaskOwner`(owner 함수: component는 자신, owner·avatar Actor는 소유 Actor — UE). Tick 단계 `PrePhysics`(UE `TG_DuringPhysics` — Rocks OnTick은 Physics 단계를 받지 않는다, 7.13절), 처음에는 Tick을 끈다(UE `bStartWithTickEnabled = false`).

- **목록**(`ROCKS_NATIVE`): `priorityQueue_`·`tickingTasks_`·`knownTasks_`(`Array<SharedPtr<GameplayTask>>`), `taskEvents_`(`{Add|Remove, SharedPtr}`), `eventLockCounter_`, `inEventProcessing_`, `currentlyClaimedResources_`, `nextTaskId_`. 할당은 component allocator다. 넣기 실패(OutOfMemory)는 Error `Gameplay tasks ({Owner}) could not {What} ({Task}): {Error}` 뒤 그 task를 `EndTask`한다(조용히 빠뜨리지 않는다).
- **event lock**(UE `FEventLock`): 범위 객체가 계수를 올리고, 풀 때 0이고 처리 중이 아니고 event가 있으면 `ProcessTaskEvents`. `CanProcessEvents = !inEventProcessing_ && lock 0`.
- **`OnGameplayTaskActivated(task)`**(lock): 알려진 목록에 넣고, Tick task면 Tick 목록에 넣어 첫 항목이면 `UpdateShouldTick`. component 소유가 아니면 owner `OnGameplayTaskActivated`.
- **`OnGameplayTaskDeactivated(task)`**(lock): Tick 목록에서 뺀다. Finished면 알려진 목록에서 모두 뺀다(UE `RemoveSwap` — 다시 시작 때 두 번 들어갈 수 있다). 관리 task이고 Finished면 `RemoveResourceConsumingTask`. component 소유가 아니고 owner가 끝나지 않았으면 owner `OnGameplayTaskDeactivated`. 끝에 `UpdateShouldTick`.
- **Tick**(UE `TickComponent`): Tick 목록 사본을 돌며 Finished가 아닌 task의 `TickTask(dt)`. 하나도 돌지 않았으면 목록을 비우고 `UpdateShouldTick`. `UpdateShouldTick`은 Tick 목록이 비지 않았는지로 `SetTickEnabled`(UE `SetActive`). 사본은 component의 재사용 배열이다(Tick 중 할당 없이 — 크기가 모자라면 늘린다, 실패는 Error 뒤 이번 Tick을 건너뛴다).
- **`AddTaskReadyForActivation(task)`**·**`RemoveResourceConsumingTask(task)`**(UE): event를 넣고, 그것이 첫 event이고 처리할 수 있으면 `ProcessTaskEvents`. 관리가 필요 없는 task를 넣으면 계약 위반 Error다.
- **`ProcessTaskEvents`**(UE): 반복 상한 `MaxTaskEventIterations = 16`(넘으면 Error `Gameplay tasks ({Owner}) exceeded {Max} task event iterations; the remaining events are dropped` — UE는 VLOG Error 뒤 버림). 한 바퀴: event를 차례로 — Add는 Finished가 아니면 `AddTaskToPriorityQueue`(Finished면 Info 무시), Remove는 `RemoveTaskFromPriorityQueue` — 뒤 event를 비우고 `UpdateTaskActivations`.
- **`AddTaskToPriorityQueue(task)`**(UE): 정책이 `RequestCancel…`이면 우선순위가 같거나 낮고 주장 자원이 겹치는 task를 모아 `ExternalCancel`(모은 뒤 부른다). 삽입: `…OnTop`이면 우선순위가 같거나 낮은 첫 자리, 아니면 낮은 첫 자리, 없으면 끝.
- **`UpdateTaskActivations`**(UE): 대기열 앞부터 필요 자원이 막힌 자원과 겹치지 않으면 활성 목록에 넣고 주장 자원을 더하고, 겹치면 `PauseInTaskQueue`. 어느 쪽이든 주장 자원을 막힌 자원에 더한다. 다음에 활성 목록을 돌며 Finished가 아닌 것만 `ActivateInTaskQueue`(앞 활성화가 뒤를 끝낼 수 있다). 끝에 `SetCurrentlyClaimedResources`. 활성 목록은 재사용 배열이다.
- **`SetCurrentlyClaimedResources(set)`**: 달라졌으면 새로 주장·풀린 집합을 셈해 바꾸고 `claimedResourcesChanged` 발행.
- **Event** `ROCKS_PROPERTY(Category="AI", Params="newlyClaimed,freshlyReleased") Event<GameplayResourceSet, GameplayResourceSet> claimedResourcesChanged`(UE `OnClaimedResourcesChange`).
- **찾기**: `EndAllResourceConsumingTasksOwnedBy(ObjectHandle owner)`(lock 안에서 대기열의 그 owner task마다 `TaskOwnerEnded`), `FindAllResourceConsumingTasksOwnedBy(owner, Array<SharedPtr<GameplayTask>>& out) → Result<bool>`, `FindResourceConsumingTaskByName(Name) → SharedPtr`, `FindTask(GameplayTaskId) → SharedPtr`(알려진 목록과 대기열 — AI4 node memory가 id를 쥔다), `PriorityQueue()`·`KnownTasks()`·`TickingTasks()`(읽기 Span), `CurrentlyClaimedResources()`.
- **`static RunGameplayTask(World&, ObjectHandle owner, const SharedPtr<GameplayTask>& task, uint8 priority, GameplayResourceSet additionalRequired, GameplayResourceSet additionalClaimed) → GameplayTaskRunResult`**(UE): null task는 `Error`. Paused·Active면 같은 owner일 때 `SuccessPaused`·`SuccessActive`, 다른 owner면 `Error`. Uninitialized면 `InitTask`(실패는 `Failed`). 자원을 더하고 `ReadyForActivation`. 상태로 결과: AwaitingActivation·Paused → `SuccessPaused`, Active → `SuccessActive`, Finished → `SuccessActive`(UE 그대로 — UE `Success_Finished`를 돌려주지 않는다).
- **수명(AID32)**: `OnUnregister`는 lock 안에서 알려진 task와 대기열 task를 모두 `TaskOwnerEnded`하고(UE에 없음 — 아래), 목록을 비우고, 각 task의 World·component 연결을 끊는다. 끊긴 task의 `ReadyForActivation`은 `EndTask`로 가고, `EndTask`·`TaskOwnerEnded`는 상태만 `Finished`로 한다(UE `IsValid` 거짓 갈래). 그래서 Finished가 아닌 task는 늘 살아 있는 component와 World를 가진다.

### 7.6 Gameplay 연결(AI3a)

- **`AiResources.h`**: `AiResourceMovement`(0)·`AiResourceLogic`(1). **`AiTaskPriority.h`**(UE `EAITaskPriority`, 상수 struct): `Lowest 0`·`Low 64`·`AutonomousAi 127`·`High 192`·`Ultimate 254`. AiController가 `High`를 써서 Gameplay에 둔다.
- **`GameplayTaskClaimResource`**(GameplayTasks, UE `UGameplayTask_ClaimResource`): `ClaimResource(World&, owner, id, priority, instanceName)`·`ClaimResources(…, GameplayResourceSet, …)` → `Result<SharedPtr<…>>`. `InitTask` 뒤 주장 자원을 더한다. 빈 집합은 InvalidArgument(UE null).
- **AiController**(UE `AAIController` — `IGameplayTaskOwner` 구현): `GameplayTasksComponentFor` → 캐시 component, owner Actor → 자신, avatar → Pawn, 기본 우선순위 `Default − 1`(126).
  - `OnPossess`: 경로 추종 초기화·Playing 뒤, 캐시가 없으면 Pawn의 `GameplayTasksComponent`를 찾고 없으면 `AddComponent`(실패는 Error `AI controller ({Name}) could not add a GameplayTasksComponent to {Pawn}: {Error}` 뒤 task 없이 이어감). `claimedResourcesChanged`를 아직 구독하지 않았으면 구독한다. 그 뒤 blackboard·brain(지금 차례).
  - `OnUnPossess`: 캐시 component의 소유 Actor가 지금 Pawn이면 기반 앞에서 `EndAllResourceConsumingTasksOwnedBy(this)`, brain 정리 뒤 구독을 풀고 캐시를 비운다(UE 차례 — 소유 Actor가 Pawn이 아니면 남긴다).
  - `virtual OnGameplayTaskResourcesClaimed(newlyClaimed, freshlyReleased)`: brain이 있으면 새로 `Logic`을 주장했을 때 `LockResource(AiRequestPriority::Logic)`, 아니고 풀렸으면 `ClearResourceLock(Logic)`.
  - `ClaimTaskResource(id)`·`UnclaimTaskResource(id)`(UE): 캐시 component가 있을 때. 주장: 스크립트 주장 집합에 없으면 더하고 Info `ClaimTaskResource {Id}`, `GameplayTaskClaimResource`(우선순위 `High`)를 만들어 `AddTaskReadyForActivation`, 만들지 못하면 Warning `ClaimTaskResource failed to create GameplayTaskClaimResource instance`. 해제: 집합에 있으면 빼고 Info `UnclaimTaskResource {Id}`, 그 자원의 주장 task를 `ExternalCancel`, 없으면 Warning `UnclaimTaskResource failed to find GameplayTaskClaimResource instance`. 주장 task는 자원 id마다 칸(`WeakPtr`, 16칸)에 둔다(UE는 클래스 이름 instance로 대기열을 찾는다 — AID34로 이름이 없다).
  - `GameplayTasksComponent() → ObjectHandle`(캐시).
- **경로 추종 자원 잠금**(UE `UPathFollowingComponent`의 `IAIResourceInterface`): `PathFollowingComponent`에 `AiResourceLock resourceLock_`, `LockResource(p)`(전에 안 잠겼으면 Info `Locking Move by source {Names}` 뒤 지금 요청 `PauseMove(Current, Reset)`), `ClearResourceLock(p)`(다 풀리면 Info `Unlocking Move` 뒤 `ResumeMove()`), `ForceUnlockResource()`(잠겼었으면 Info `Unlocking Move - forced` 뒤 `ResumeMove()`), `IsResourceLocked()`. `BrainComponent`와 같은 이름이다(virtual이 아니다 — 6.5절).

### 7.7 `AiTask`(AI3b)

Ai `Ai/Tasks/AiTask.h`(UE `UAITask`, abstract). 기본 우선순위 `AutonomousAi`.

- `GameplayTask::AsAiTask()`(기본 nullptr)를 재정의해 자신을 준다. UE `Cast<UAITask>` 자리다. task가 리플렉션 형식이 아니어서 둔다. StateTree 컴포넌트가 owner로 답할 때 쓴다(StateTree 12.6절).
- `ownerController_`(`ObjectHandle`). `AiController()`(UE `GetAIController`).
- `static AiControllerForActor(World&, ObjectHandle actor) → ObjectHandle`(UE: AiController면 그것, Pawn이면 그 Controller가 AiController일 때 그것).
- `InitAiTask(World&, ObjectHandle aiController, ObjectHandle taskOwner, uint8 priority) → Result<void>`(UE): controller를 두고 `InitTask`, 성공했고 우선순위가 `AutonomousAi`면 필요 자원에 `AiResourceLogic`(주장이 아니다 — `InitTask` 뒤라 주장에 들어가지 않는다, UE 그대로). 우선순위 없는 판은 owner의 `GameplayTaskDefaultPriority`.
- `RequestAiLogicLocking()`(UE): 주장 자원에 `AiResourceLogic`.
- `Activate()`: 기반 뒤 controller가 비면 `OwnerActor`에서 찾는다. 못 찾으면 Error `{Task} has no AI controller`(UE `// ERROR!` 자리).
- **만들기**(UE `NewAITask`): `template <class T> static Result<SharedPtr<T>> NewAiTask(World&, ObjectHandle aiController, ObjectHandle taskOwner, Optional<uint8> priority, Name instanceName)`. owner를 비우면 controller다. controller가 AiController가 아니면 InvalidArgument.

### 7.8 `AiTaskMoveTo`(AI3b)

UE `UAITask_MoveTo`. `Ai/Tasks/AiTaskMoveTo.h`.

- **생성**: pausable, 이동 요청 기본(UE `UAISystem` 기본 — 상수 `AiMoveDefaults::AcceptanceRadius = 5.0` cm, `FinishMoveOnGoalOverlap = true`, `AcceptPartialPaths = true`, 경로 찾기 켬. 이 상수는 Ai `AiSystem.h`에 두고 Config 경로는 AI4), 필요·주장 자원 `AiResourceMovement`, 결과 `Invalid`, 연속 추적 끔.
- **`AiOptionFlag`**(UE `EAIOptionFlag`, Ai `Ai/AiOptionFlag.h`): `Default`·`Enable`·`Disable`, `PickAiOption(flag, defaultValue) → bool`.
- **`AiMoveTo(World&, controller, Vec3d goalLocation, ObjectHandle goalActor, double acceptanceRadius = −1, AiOptionFlag stopOnOverlap = Default, AiOptionFlag acceptPartialPath = Default, bool usePathfinding = true, bool lockAiLogic = true, bool useContinuousGoalTracking = false, AiOptionFlag projectGoalOnNavigation = Default, AiOptionFlag requireNavigableEndLocation = Default) → Result<SharedPtr<AiTaskMoveTo>>`**(UE `AIMoveTo`): 우선순위 `High`로 만들고, goal Actor가 있으면 Actor 요청, 아니면 위치 요청. 반경·옵션을 고르고 controller의 기본 filter와 `allowStrafe`를 넣고 `SetUp`·`SetContinuousGoalTracking`, `lockAiLogic`이면 `RequestAiLogicLocking`. 실행은 부른 쪽이 `ReadyForActivation`한다(UE 그대로).
- **filter 사본**: `AiMoveRequest::filter`는 빌린 포인터라 task가 `NavQueryFilter` 사본을 두고 이동마다 요청에 꽂는다.
- **`Activate`**: 기반 → 연속 추적이면 Info `Continuous goal tracking requested, moving to: {actor => looping successful moves! | location => will NOT loop}` → 요청 id 비움 → `PerformMove`(UE `ConditionalPerformMove`의 미루기는 없다 — 7.9절 2).
- **`PerformMove`**(UE): 경로 추종이 없으면 `FinishMoveTask(Invalid)`. 관찰·대기를 지우고 `AiController::MoveTo`. `Failed` → `FinishMoveTask(Invalid)`, `AlreadyAtGoal` → id를 두고 `OnRequestFinished(id, Success|AlreadyAtGoal)`, `RequestSuccessful` → id를 두고 경로 추종 `requestFinished` 구독(task `WeakPtr`를 잡는다), 이미 Finished면 Error `{Task}> re-Activating Finished task!`.
- **`Pause`**: id가 있으면 controller `PauseMove(id)`, 대기 이동을 지우고 기반. **`Resume`**: 기반 뒤 id가 없거나 `ResumeMove(id)`가 거짓이면(id가 있었으면 Info `{Task}> Resume move failed, starting new one.`) `PerformMove`.
- **`OnRequestFinished(id, result)`**: 지금 id면 — `UserAbort`·`NewRequest`가 있고 `ForcedScript`가 없으면 Info `{Task}> ignoring OnRequestFinished, move was aborted by new request`, 아니면 id를 비우고, 연속 추적·Actor 요청·성공이면 Info `{Task}> received OnRequestFinished and goal tracking is active! Moving again in next tick` 뒤 다음 Tick에 `PerformMove`, 아니면 `FinishMoveTask(result.code)`. 다른 id이고 Active면 Warning `{Task}> received OnRequestFinished with not matching RequestID!`.
- **다음 Tick 이동**(UE `SetTimerForNextTick`): 연속 추적을 켜면 Tick task가 되고(`SetContinuousGoalTracking`이 `InitTask` 전에 정한다), `TickTask`가 대기 표지를 보고 `PerformMove`한다(7.9절 3).
- **`FinishMoveTask(code)`**(UE): id가 있고 경로 추종이 Idle이 아니면 관찰을 풀고 `AbortMove(controller, OwnerFinished, id)` → 결과를 두고 `EndTask` → `Invalid`면 `requestFailed` 발행, 아니면 `moveFinished(code, controller)` → `moveTaskFinished(code, controller)`(native `Event` — task가 리플렉션 객체가 아니다).
- **`OnDestroy(ownerFinished)`**: 기반 → 관찰·대기 지움 → id가 있고 경로 추종이 Idle이 아니면 `AbortMove(controller, OwnerFinished, id)`.
- **경로 사건**(UE `OnPathEvent`·`ConditionalUpdatePath`): task가 보지 않는다. Rocks 경로 추종이 다시 찾기·실패를 맡고 끝을 `requestFinished`로 알린다(39장, 7.9절 1).
- **AiController `MoveTo` 연결**: AiController의 `MoveToActor`·`MoveToLocation`은 지금처럼 직접 경로 추종을 부른다(UE도 같다 — task는 `AIMoveTo`를 부른 쪽만 쓴다). 표준 노드 `BtTaskMoveTo`의 task 경로(UE `bUseGameplayTasks`)는 AI4다.

### 7.9 UE와 다른 점

1. 경로 관찰: UE task는 경로 자동 다시 찾기를 끄고 `ShouldPostponePathUpdates`로 미루며 스스로 다시 찾는다. Rocks 경로 추종은 다시 찾기·link 구간 미루기·실패 끝을 스스로 한다(39장). 부분 경로 금지는 다시 찾기 질의가 이어받는다. 그래서 task가 받는 끝 code는 UE `Aborted` 자리에서 경로 추종의 code다.
2. `ShouldPostponePathUpdates`(0.2초 재시도 timer)는 없다. Rocks에는 그 질의가 없고 경로 추종이 link 구간을 미룬다.
3. 연속 추적의 "다음 Tick 이동"은 World timer가 아니라 task Tick이다(Tick task가 된다 — 연속 추적일 때만).
4. 자원 id는 이름 있는 상수다(AID34). 클래스 자동 id·`ResourceDescriptions` 이름 표가 없어 설명은 id 숫자다.
5. task owner는 World 객체만이다(AID33). 자식 task는 주인을 그대로 두고 `GameplayTask::AddChildTask`로 부모에 맡긴다. 부모가 끝나면 함께 끝난다.
6. component 해제 때 남은 task를 끝낸다(7.5절 수명). UE는 GC가 component를 지우면 task가 owner 없이 남는다.
7. `UnclaimTaskResource`는 자원 칸으로 주장 task를 찾는다(UE 클래스 이름 instance).
8. `AbortMove`의 instigator는 controller다(UE task 객체 — Rocks task는 World 객체가 아니다).

### 7.10 시험

GameplayTasks(`GameplayTasks/Tests/`, 시험 task는 시험 안 C++ 파생):
- 자원 집합 연산 전부와 범위 밖 id Error, 설명 문자열.
- `InitTask`: owner interface 없음 InvalidArgument, Actor owner를 `ConvertToTaskOwner`로 component에, 필요 자원 주장 복사(`claimRequiredResources` 끔 포함), owner `OnGameplayTaskInitialized`, id 증가.
- 관리 없는 task는 바로 Active, owner 활성·비활성 hook, `EndTask` 두 번(두 번째는 무시), `TaskOwnerEnded`는 owner 비활성 hook을 부르지 않음.
- 우선순위 대기열: 높은 우선순위가 같은 자원 낮은 task를 Pause하고 끝나면 Resume, `StartOnTop`·`StartAtEnd` 삽입 자리, `RequestCancel…`이 겹치는 같거나 낮은 task를 취소, 겹치지 않는 자원은 함께 Active, Activate 안에서 바로 끝나는 task, event lock 중 넣은 task는 lock을 풀 때 처리, event 반복 상한 Error.
- 주장 자원 Event(새로·풀림), Tick task가 있을 때만 Tick 켜짐, Tick 중 다른 task 끝내기.
- `RunGameplayTask` 결과 표 전부, `FindResourceConsumingTaskByName`·`FindTask`·`EndAllResourceConsumingTasksOwnedBy`.
- component 해제 때 남은 task가 끝나고, 끊긴 task의 `ReadyForActivation`·`EndTask`.
- 할당 실패(`FailingAllocator` — 대기열 넣기 실패가 Error 뒤 `EndTask`).

Gameplay(`Gameplay/Tests/`):
- Possess가 Pawn에 component를 붙이고(있으면 그것), UnPossess가 controller 소유 task를 끝냄, 다른 Actor 소유 component는 남김.
- `ClaimTaskResource(Logic)` → brain 잠금·`UnclaimTaskResource` → 풀림, 두 번 주장은 하나, 없는 해제 Warning.
- 경로 추종 `LockResource`가 이동을 멈추고 `ClearResourceLock`·`ForceUnlockResource`가 잇는다.

Ai(`Ai/Tests/`, navmesh 시험 환경 — 39장 시험과 같은 것):
- `AiMoveTo`: 위치 도착 Success와 `moveFinished`, 이미 도착 `AlreadyAtGoal`, 경로 없음 `requestFailed`, `lockAiLogic`이 brain을 잠그고 끝나면 풂, 우선순위 `High`·자원 Movement.
- 더 높은 Movement task가 Pause(`PauseMove`)하고 끝나면 Resume으로 잇기, Resume 실패 뒤 새 이동.
- 연속 추적: Actor 목표 도착 뒤 다음 Tick에 다시 이동, 위치 목표는 끝남.
- 외부 새 이동(`MoveToLocation` — ForcedScript)이 task를 끝냄, 비 ForcedScript 새 요청은 무시 Info, 다른 id Warning.
- task 취소(`ExternalCancel`)가 이동을 `OwnerFinished`로 끝냄, `TaskOwnerEnded`(UnPossess).
- `AutonomousAi` 우선순위 `AiTask`가 Logic을 필요 자원으로만 가짐.

### 7.11 AI3a 구현 세부

구현에서 정한 것이다(개정 15).

- **task 할당기**: `GameplayTask::Create<T>(args...)`는 할당기 인자를 받지 않는다. 모듈 기본(`CurrentGameplayTaskAllocator()` — 시스템 할당기)을 쓰고, 시험은 `ScopedGameplayTaskAllocatorOverride`로 스레드 범위에서 바꾼다. T의 생성자는 `(Allocator&, args...)`다.
- **component 수명**: component는 `InitTask`로 붙은 task를 약한 참조 목록(`attachedTasks_`)에 둔다. 목록이 찰 때 소멸한 항목을 거둔다. `OnUnregister`는 event lock 안에서 끝나지 않은 붙은 task를 모두 `TaskOwnerEnded`로 끝낸 뒤 모든 붙은 task를 끊는다(World·component를 비운다). 그래서 끝나지 않은 task는 늘 살아 있는 component와 World를 가진다. 끊긴 task의 `ReadyForActivation`·`EndTask`는 상태만 바꾼다.
- **component 없는 owner**: owner가 component를 주지 않으면 `InitTask`는 성공하고 World를 기억하지 않는다. component에 닿지 못하면(빌림 실패) Warning 뒤 같다. `AttachTask` 실패(목록 늘리기)는 Error 뒤 되돌리고 그 오류다.
- **Tick 단계**: component OnTick은 `PrePhysics`다. UE `TG_DuringPhysics`에 맞는 Rocks OnTick 단계가 없다.
- **설명**: `DescribeTo(String&, NamePool* names = nullptr)` — instance 이름은 그 이름을 발급한 pool이 있을 때만 글자로 쓴다(없으면 `?`). owner는 handle `slot/generation`이다.
- **자원 집합**: `GameplayResourceSet::All()`·`Of(id)`를 더했다.
- **interface 표**: 리플렉션 클래스의 native 파생(`RegisterNativeClass`)이 조상 interface 구현 표를 싣지 않아 등록이 TypeMismatch였다. `NativeClass.h`가 표를 복사한다(InterfaceReflection 개정 13). AiController native 파생이 이것에 기댄다.
- **AiController 이름**: component getter는 `TasksComponent()`다(`GameplayTasksComponent()`는 클래스 이름을 가린다). component를 붙이지 못한 Error는 `AI controller could not add a GameplayTasksComponent to its pawn: {Error}`, 구독 실패는 `AI controller could not subscribe to the claimed gameplay task resources: {Error}`다. 해제는 UE처럼 주장 task를 `EndTask`한다(이미 끝난 task는 못 찾은 것으로 Warning). 스크립트 주장 집합은 UnPossess가 비우지 않는다(UE와 같다).
- **경로 추종 잠금 로그**: UE는 `Locking Move by source`에 이동 상태를 이름 enum으로 넘긴다(잘못). Rocks는 잠긴 우선순위 이름이다.
- **시험**: owner hook이 event lock 안에서 실행 요청한 task는 lock을 풀 때 처리된다. 대기열 event 넣기 실패는 빈 component의 첫 할당 실패로 만든다.

### 7.12 AI3b 구현 세부

구현에서 정한 것이다(개정 16).

- **controller getter**: `AiTask::OwnerController()`다(`AiController()`는 클래스 이름을 가린다). `SetOwnerController`는 파생(`SetUp`)이 쓴다.
- **기본 이동 값**: `AiMoveDefaults`는 클래스당 파일 규칙으로 `Ai/AiMoveDefaults.h`에 둔다(`AiSystem.h`가 아니다).
- **`AiOptionFlag`**: `ROCKS_ENUM`이다(AI4 노드 속성이 쓴다). `PickAiOption`은 같은 헤더의 constexpr 함수다.
- **controller 없음**: `AiTask::Activate`는 owner Actor가 있어도 controller를 못 찾으면 Error다(UE는 owner Actor가 없을 때만 `// ERROR!` — 조용히 넘기지 않는다).
- **우선순위**: `AiTaskPriority::AutonomousAi`와 `GameplayTaskPriority::Default`가 같다는 것을 `static_assert`로 지킨다(UE 생성자의 우선순위 대입이 필요 없다).
- **끝 알림 구독 실패**: `PerformMove`가 경로 추종 `requestFinished`를 구독하지 못하면 Error `{Task}> could not observe the move request: {Error}` 뒤 `FinishMoveTask(Invalid)`다(그 이동은 OwnerFinished로 끝난다 — 알림 없이 남는 task가 없다).
- **알림**: `requestFailed`·`moveFinished`·`moveTaskFinished`는 Core `MulticastDelegate`다. `FinishMoveTask`는 알림 동안 task를 붙잡는다.
- **연속 추적**: `SetContinuousGoalTracking`이 Tick task 표지도 바꾸므로 활성화 전에 부른다(7.8절의 "InitTask 전"을 바로잡음 — Tick 목록은 활성화 때 정한다).
- **시험**: Ai 시험 묶음이 Navigation을 쓴다(`TestGroupModules["Ai"]`). `BrainComponent`가 Abstract라 시험은 native 파생 brain을 붙인다. 멈춘 동안 다른 새 요청은 agent 반경보다 먼 곳으로 보낸다(가까우면 이미 도착이다).

### 7.13 리뷰 반영(2026-12-14)

밀린 단계 리뷰(AI3)에서 고친 것과 차이다(개정 31).

- **활성 중 연속 추적**: `AiTaskMoveTo::SetContinuousGoalTracking`은 task가 활성이면 Error `AI move task continuous goal tracking can't change while the task is active` 뒤 무시한다(Tick 목록은 활성화 때 정한다 — 켜면 다음 이동이 영영 일어나지 않고, 끄면 Tick 목록에 남는다). UE는 World timer라 언제 바꿔도 된다.
- **Deactivated의 Tick 목록**: `OnGameplayTaskDeactivated`는 Tick 표지와 상관없이 Tick 목록에서 task를 찾아 뺀다(UE는 표지를 본다).
- **Tick 단계**: 7.5절의 `Physics`를 코드대로 `PrePhysics`로 바로잡았다.
- **`ProcessTaskEvents` 차이**: 한 바퀴는 그 순간의 event 수만 처리하고 `UpdateTaskActivations`를 부른다. 처리 중 생긴 event는 다음 바퀴다. UE는 같은 바퀴에서 `TaskEvents.Num()`을 다시 읽는다. 그래서 `RequestCancel…` 정책에서 cancel된 task의 Remove가 한 바퀴 늦고 중간 `claimedResourcesChanged`가 한 번 더 날 수 있다(AwaitingActivation task는 Pause 영향을 받지 않아 최종 결과는 같다).
- **시험**: `AiTaskMoveTo_ContinuousGoalTracking`에 활성 중 끄기 거절(Error 한 번, 표지 그대로)을 더했다.
